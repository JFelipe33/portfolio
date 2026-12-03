# Informe técnico — Decisiones y evidencia de tiempo de la Consola DSP

Sigue la plantilla RET del curso de Sistemas de Tiempo Real, adaptada a un proyecto único. Regla de la casa: cada afirmación de tiempo cita su origen: un archivo de salida de las herramientas (`tests/salidas/`), una prueba que corre `scripts/verificar_todo.py`, un datasheet, o una prueba con la placa conectada (§6.1, contadores del firmware y tiempos vistos desde el PC).

- **Placa:** ESP32-S3 DevKitC-1 N16R8 con módulo DAC PCM5102A (cableado en `hardware.md`).

## 1. Sistema y versión

| Elemento | Valor | Origen |
| --- | --- | --- |
| Código | este repositorio (`git log` da la versión exacta) | — |
| Zephyr | `bf226c622b16` (2026-08-26), arranca como `v4.4.0-13197-gbf226c622b16`. No es la revisión del `west.yml` del curso (`2f0bc11264a8`): el usuario decidió trabajar con la del workspace (ADR-37) | `historial.md`, entorno |
| SDK y compilador | Zephyr SDK 1.0.1, `xtensa-espressif_esp32s3_zephyr-elf` gcc 14.3.0 | `historial.md`, entorno |
| PC | .NET 8 (SDK 8.0.428), gcc 15.2.0, Python 3.14.4 con numpy 2.5.2 y scipy 1.18.1 | `historial.md`, entorno |
| Placa | ESP32-S3 DevKitC-1 N16R8 (16 MB de flash, 8 MB de PSRAM sin usar), puente USB-UART CH343, DAC PCM5102A | `diseno.md` §2 |

**Configuraciones de firmware.** Todas se compilan con `--sysbuild` (dos imágenes) en cada ejecución de `verificar_todo.py`, sin advertencias:

| Carpeta de compilación | Opciones extra | Para qué |
| --- | --- | --- |
| `firmware` | ninguna (ruta dura en IRAM por omisión) | la imagen que se graba |
| `firmware_generador` | `generador.conf` (APPCPU) | tono interno de 1 kHz para probar el DAC sin el PC |
| `firmware_float` | `float.conf` (sysbuild) | procesamiento en float con la FPU, en vez de Q31 |

## 2. Requisitos

Formato EARS: *cuando/mientras `<condición>`, el sistema deberá `<respuesta>` en `<plazo>`*. El tipo dice qué pasa si se incumple una vez: **duro**, el producto falla (un corte audible o un estado inseguro); **firme**, el resultado tardío no sirve pero el sistema sigue; **blando**, el resultado tardío pierde calidad.

| ID | Requisito (EARS) | Tipo | Por qué ese tipo |
| --- | --- | --- | --- |
| REQ-01 | Mientras el audio esté activo, el APPCPU deberá procesar cada bloque de 441 muestras y entregarlo al I2S antes de que el DMA termine el anterior (plazo = periodo = 10 ms). | Duro | Un bloque tarde deja al DAC sin datos y se oye un corte que no se puede corregir después |
| REQ-02 | Cuando llegue un cambio de ecualizador o volumen, el sistema deberá hacerlo audible en la salida del DAC en ≤ 30 ms desde el fin de la trama. | Firme | Un cambio tardío no daña el audio; solo se nota la respuesta lenta. El cambio siguiente lo reemplaza |
| REQ-03 | Mientras se cambian coeficientes, el APPCPU no deberá procesar ningún bloque con una mezcla de coeficientes viejos y nuevos. | Firme | Un bloque mezclado produce un chasquido puntual; el siguiente bloque ya es correcto |
| REQ-04 | Cuando llegue la orden SILENCIO, el sistema deberá bajar el pin XSMT en ≤ 5 ms. | Duro | Es la orden de seguridad del usuario: si no se cumple, la salida sigue sonando cuando se pidió silencio |
| REQ-05 | Si el audio deja de alimentar el watchdog durante 30 ms, el hardware deberá llevar la salida al silencio sin depender del software. | Duro | Es el estado seguro ante un software colgado; no puede depender del software que falló |
| REQ-06 | Mientras llegue audio por la UART, el PROCPU deberá vaciar el búfer circular de recepción de 8192 B antes de que se llene, de modo que nunca se desborde (≤ 20 ms a la velocidad máxima de la línea). | Firme | Si no se cumple se pierden bytes; el CRC descarta la trama y los créditos la recuperan, pero ese bloque falta |
| REQ-07 | Mientras se reproduce con el PC en uso normal, el búfer de audio no deberá vaciarse (0 vacíos en 10 min). | Blando | Un vacío baja la salida a silencio con rampa: se oye un hueco, pero el sistema sigue cumpliendo REQ-01 |
| REQ-08 | Cuando el audio deje de llegar (cable desconectado o aplicación cerrada), la salida deberá bajar a silencio en un bloque, sin ruido. | Firme | Lo que importa es que no haya ruido; unos milisegundos más no dañan nada |
| REQ-09 | Cuando el usuario mueva un control, la aplicación deberá recibir la confirmación en ≤ 100 ms. | Blando | Interacción con una persona; además el tramo del PC (Windows) no es de tiempo real |

El plazo de 20 ms de REQ-06 sale de llenar los 8192 B del búfer circular que llena la ISR de la UART (ADR-38) a la velocidad de la línea (8 bits de datos más arranque y parada):

$$t_{lleno} = \frac{8192 \times 10\ \text{bit}}{4 \times 10^{6}\ \text{bit/s}} = 20{,}5\ \text{ms}$$

La ISR, a su vez, debe vaciar la FIFO de 128 B de la UART antes de que se llene: salta con 64 B (umbral) y le quedan otros 64 B, $64 \times 10 / (3 \times 10^6) = 0{,}213$ ms.

## 3. Conjunto de tareas

Prioridad en Zephyr: número menor = más prioridad; "isr" está por encima de todos los hilos. **Todos los $C_i$ son estimados** por conteo de operaciones en `tools/tareas.yaml` (a 240 MHz, con margen: biquad Q31 80 ciclos, operación double emulada 200 ciclos, función trascendente 10 000 ciclos, byte del enlace 60 ciclos). Los contadores del firmware (`c_max` del audio y `us` de `coef`, en la consola) los confirman con holgura (§6.1). $B_i$ es la sección no expropiable más larga de las tareas de menor prioridad.

| Tarea | Núcleo | Prio. | $T$ (ms) | $D$ (ms) | $C$ (ms) | $B$ (ms) | Origen de $C$ |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `isr_uart` | PROCPU | isr | 0,160 | 0,160 | 0,021 | 0,005 | estimado: 64 B × 30 ciclos (FIFO por APB) + 3000 ciclos (ISR, `ring_buf_put`, `k_sem_give`) |
| `isr_temporizador` | PROCPU | isr | 1,000 | 10,000 | 0,005 | 0,005 | estimado |
| `isr_ipm` | PROCPU | isr | 10,000 | 10,000 | 0,005 | 0,003 | estimado |
| `enlace_rx` | PROCPU | 2 | 20,480 | 20,000 | 2,255 | 0,003 | estimado: 8192 B × 60 ciclos + 32 lotes de 256 B × 300 + 8 tramas × 5000 ciclos (búfer lleno, el peor caso) |
| `coef` | PROCPU | 4 | 3,333 | 8,000 | 1,962 | 0,003 | estimado: `eq_banco_construir` (cookbook en double emulado, preamplificación en float) |
| `enlace_tx` | PROCPU | 5 | 10,000 | 10,000 | 0,320 | 0,003 | estimado: 185 B × 60 ciclos + 57 B de espera en `uart_poll_out` × 800 + 20 000 ciclos |
| `supervisor` | PROCPU | 6 | 50,000 | 50,000 | 0,020 | 0,003 | estimado |
| `presets_wq` | PROCPU | 7 | 100,000 | 100,000 | 0,020 | 0,003 | estimado (con audio solo responde OCUPADO) |
| `consola` | PROCPU | 9 | 5,000 | 100,000 | 0,050 | 0 | estimado |
| `isr_ipm` | APPCPU | isr | 5,000 | 5,000 | 0,005 | 0,010 | estimado |
| `isr_i2s` | APPCPU | isr | 10,000 | 10,000 | 0,010 | 0,005 | estimado |
| `isr_temporizador` | APPCPU | isr | 10,000 | 10,000 | 0,005 | 0,003 | estimado |
| `audio` | APPCPU | 2 | 10,000 | 10,000 | 1,700 | 0,003 | estimado: 4410 biquads × 80 ciclos + 882 muestras × 40 + 20 000 ciclos |
| `avisos` | APPCPU | 5 | 10,000 | 10,000 | 0,010 | 0 | estimado |

`coef` no es periódica: $T = 3{,}33$ ms modela el peor caso de 6 controles (5 bandas y volumen) a 50 cambios/s cada uno, el límite que impone la aplicación. $D = 8$ ms es lo que deja REQ-02 tras la recepción, el bloque siguiente, la cola del I2S y el filtro del DAC ($30 - 0{,}8 - 20 - 0{,}5$, redondeado hacia abajo). La tarea `carga` (prioridad 10) solo existe en los experimentos y no entra en el análisis.

## 4. Planificabilidad

**APPCPU.** Una tarea periódica y tres interrupciones. Basta con que el cómputo de un bloque más el de las interrupciones quepa en el periodo:

$$C_{audio} + C_{ISR} = 1{,}700 + 0{,}025 = 1{,}725\ \text{ms} \le T = 10\ \text{ms}$$

$$U_{APPCPU} = \sum_i \frac{C_i}{T_i} = 0{,}173 \le 0{,}5\ \text{(meta del diseño)}$$

**PROCPU.** Prioridades por plazo y análisis de tiempo de respuesta, iterado hasta que no cambie:

$$R_i^{(k+1)} = C_i + B_i + \sum_{h \in hp(i)} \left\lceil \frac{R_i^{(k)} + J_h}{T_h} \right\rceil C_h \qquad R_i \le D_i$$

con $U_{PROCPU} = 0{,}816$. La columna $C_{máx}$ es el mayor $C_i$ con el que todo el núcleo sigue planificable: dice cuánto puede equivocarse la estimación antes de romper un plazo.

| Tarea | Núcleo | $R$ (ms) | $D$ (ms) | Holgura (ms) | $C_{máx}$ (ms) | Cumple |
| --- | --- | --- | --- | --- | --- | --- |
| `isr_uart` | PROCPU | 0,025 | 0,160 | 0,135 | 0,023 | sí |
| `enlace_rx` | PROCPU | 2,524 | 27,000 | 24,476 | 2,770 | sí |
| `coef` | PROCPU | 4,722 | 8,000 | 3,278 | 2,133 | sí |
| `enlace_tx` | PROCPU | 9,442 | 10,000 | 0,558 | 0,834 | sí |
| `supervisor` | PROCPU | 9,462 | 50,000 | 40,538 | 9,322 | sí |
| `presets_wq` | PROCPU | 9,482 | 100,000 | 90,518 | 18,624 | sí |
| `consola` | PROCPU | 9,529 | 100,000 | 90,471 | 18,655 | sí |
| `audio` | APPCPU | 1,723 | 10,000 | 8,277 | 9,964 | sí |
| `avisos` | APPCPU | 1,730 | 10,000 | 8,270 | 8,274 | sí |

Origen: `tests/salidas/rta.md` (generado por `tools/rta.py`; `tools/prueba_rta.py` lo valida con 6 casos). Las demás interrupciones también cumplen (holgura ≥ 4,98 ms); su detalle está en `rta.md`. La ISR de la UART tiene poco margen de cómputo: su $C_{máx}$ (0,030 ms) está un 43 % por encima del estimado.

**Lectura.** El punto débil es `coef`: con la ISR de la UART saltando cada 0,160 ms (4 Mbaud) y `enlace_rx` procesando hasta 8192 B por lote, su $C_{máx}$ (2,133 ms) está solo un 9 % por encima del estimado (1,962 ms), y si se pasara, la primera en caer sería `enlace_tx` (los créditos, holgura 0,56 ms). En la placa, `coef` midió 0,59–1,31 ms (§6.1), por debajo del estimado. `enlace_tx` transmite ahora por sondeo (`uart_poll_out`) y espera a la línea por lo que no cabe en la FIFO de TX; su modelo cuenta las respuestas que pueden salir en 10 ms (3 ACK, un ESTADO y el CREDITO, 185 B): con las 16 que caben en su cola (505 B), $R = 12{,}9$ ms > 10 ms. El máximo medido entre CREDITO fue 12,9 ms (§6.1).

**Presupuestos de extremo a extremo** (`rta.md`, sección de presupuestos):

$$t_{REQ\text{-}02} = t_{inact} + R_{enlace\_rx} + R_{coef} + T_{bloque} + T_{cola\ I2S} + t_{DAC} = 0{,}2 + 2{,}524 + 4{,}722 + 10 + 10 + 0{,}5 = 27{,}94\ \text{ms} \le 30\ \text{ms}$$

$$t_{REQ\text{-}04} = t_{inact} + R_{enlace\_rx} + R_{isr\_ipm} = 0{,}2 + 2{,}524 + 0{,}015 = 2{,}74\ \text{ms} \le 5\ \text{ms}$$

$t_{inact} = 0{,}2$ ms es la inactividad de la UART que cierra una orden corta (`tareas.yaml`); $t_{DAC} = 22/f_s = 0{,}5$ ms es el retardo de grupo del filtro digital del PCM5102A en latencia normal (datasheet SLAS859). $R_{enlace\_rx}$ supone un lote de 8192 B, así que ambos presupuestos son pesimistas: una orden corta espera, como mucho, el lote que ya estaba en curso. Para REQ-09 el lado de la placa suma $0{,}2 + 2{,}524 + 9{,}442 \approx 12{,}2$ ms (medido: ACK en ≤ 5,5 ms, §6.1); el resto del presupuesto de 100 ms es el PC, que no se puede acotar con RTA (Windows no es de tiempo real).

**Caso excluido.** Un borrado de sector de la flash bloquearía `enlace_rx` hasta 402,5 ms ($t_{SE}$ máx. ≈ 400 ms en una NOR SPI de 128 Mbit típica). Por eso guardar un preset solo se permite sin audio (ADR-31).

## 5. Decisiones de diseño (ADR)

Formato: contexto → decisión → alternativa descartada → consecuencias → número. ADR-01 a ADR-10 son las de `diseno.md` §3; las demás salen de `historial.md` (decisiones con fecha). Estado: vigente salvo que se indique.

### ADR-01 — Audio solo en el APPCPU (AMP con dos imágenes)
- **Contexto:** el bloque tiene plazo duro de 10 ms y el enlace, los coeficientes y la consola compiten por CPU.
- **Decisión:** el APPCPU ejecuta solo el audio; todo lo demás va en el PROCPU.
- **Alternativa:** todo en un núcleo con prioridades.
- **Consecuencias:** dos imágenes con sysbuild, memoria compartida y IPM; el análisis del APPCPU se reduce a $C_{audio} + C_{ISR} \le T$.
- **Número:** un lazo periódico compartiendo núcleo con carga llegó a 10,5 µs de jitter máximo; solo en el APPCPU y en IRAM, a 0,25 µs (`diseno.md` §3, medición previa con la misma placa).

### ADR-02 — Ruta dura en IRAM y datos en SRAM interna
- **Contexto:** los dos núcleos comparten la caché de la flash.
- **Decisión:** código del audio en IRAM (hoy por omisión, ADR-40), búfer y bancos en SRAM interna.
- **Alternativa:** ejecutar desde flash o usar la PSRAM.
- **Consecuencias:** hay que comprobar en cada compilación que nada de la ruta dura quede en flash (`scripts/comprobar_iram.py`, ADR-28).
- **Número:** con carga en el otro núcleo, el lazo desde flash subió a 12–21 µs de jitter (`diseno.md` §3). Desde 2026-12-02 la ruta dura en IRAM es la configuración por omisión (ADR-40).

### ADR-03 — DSP en punto fijo Q31
- **Contexto:** la ESP32-S3 tiene FPU solo de simple precisión; los graves con Q alta exigen precisión en los coeficientes.
- **Decisión:** muestras en Q31, coeficientes en Q2.30, acumulador de 64 bits. El float queda como opción (`conf/float.conf`).
- **Alternativa:** float32.
- **Consecuencias:** hace falta escalar los numeradores (ADR-16) y saturar.
- **Número:** SNR mínima 96,1 dB en Q31 frente a 55,8 dB en float, peor caso graves a 20 Hz y +12 dB (`tests/salidas/resumen_dsp.json`).

### ADR-04 — Audio por la UART a 3 Mbaud (hoy 4 Mbaud, ADR-42)
- **Contexto:** el audio estéreo de 16 bits a 44,1 kHz pide 176,4 kB/s.
- **Decisión:** UART0 por el puente USB-serie a 3 Mbaud (la placa trae un CH343, no el CP2102N previsto), con DMA en la recepción; reemplazado por interrupciones en ADR-38.
- **Alternativa:** el USB nativo del S3 (USB Serial/JTAG).
- **Consecuencias:** la consola de depuración pasa al USB; DTR y RTS no se tocan porque reinician la placa.
- **Número:** USB Serial/JTAG de Zephyr ≈ 60 KiB/s (repositorio del curso); UART a 3 Mbaud ≈ 300 kB/s, el audio ocupa ≈ 59 % (`diseno.md` §5; 3 Mbaud es el máximo del CP2102N según su datasheet).

### ADR-05 — Ecualizador y volumen en la placa
- **Contexto:** el búfer guarda 250 ms.
- **Decisión:** el PC solo decodifica y envía; la ESP32-S3 filtra y aplica el volumen.
- **Alternativa:** procesar en el PC.
- **Consecuencias:** el cambio se oye a la salida del búfer, no a la entrada.
- **Número:** ≤ 30 ms (REQ-02, estimado 27,94 ms en §4) frente a ≈ 250 ms si procesara el PC.

### ADR-06 — Lógica en una biblioteca C portable
- **Contexto:** sin placa, la lógica solo se puede probar en el PC.
- **Decisión:** DSP, coeficientes, protocolo, búfer y decisiones por bloque en `firmware/lib/` (C11, sin Zephyr).
- **Alternativa:** la lógica dentro de los hilos de Zephyr.
- **Consecuencias:** el firmware queda como adaptadores delgados; la misma lógica corre con gcc, ASan, UBSan, TSan y ztest.
- **Número:** 9/9 baterías de CTest y 112/112 casos de ztest en `native_sim` (`build/verificar/logs/gcc.log`, `twister.log`).

### ADR-07 — Búfer circular sin candados (un escritor, un lector)
- **Contexto:** el búfer lo comparten dos núcleos con prioridades distintas.
- **Decisión:** búfer SPSC con índices atómicos y barreras.
- **Alternativa:** cola con candado entre núcleos.
- **Consecuencias:** no hay inversión de prioridad ni esperas; hay que razonar el orden de memoria (`memw` en Xtensa, comprobado con `objdump` en S4).
- **Número:** 10⁶ bloques entre dos hilos sin pérdida ni duplicado, también con ThreadSanitizer (`ringbuf.dos_hilos_un_millon_de_bloques`).

### ADR-08 — Control de flujo por créditos que emite la placa
- **Contexto:** el reloj del I2S de la placa y el del PC no son el mismo.
- **Decisión:** la placa informa cada 10 ms un límite acumulado (ADR-20) y el PC nunca lo pasa.
- **Alternativa:** que el PC envíe a su ritmo.
- **Consecuencias:** el PC no se adelanta ni se atrasa; el búfer no desborda.
- **Número:** 0 desbordes en todas las corridas de `tests/salidas/sim_creditos.md`; control negativo sin créditos: 5148 desbordes (`historial.md`, S3).

### ADR-09 — IPM solo para avisos
- **Contexto:** IPM del ESP32 tiene un solo espacio por sentido y un mensaje nuevo pisa al anterior.
- **Decisión:** los datos viven en la memoria compartida; IPM solo despierta. La ISR del APPCPU lee `silencio` ante cualquier aviso.
- **Alternativa:** mandar datos por IPM.
- **Consecuencias:** un aviso perdido no pierde información.
- **Número:** 1 espacio por sentido (driver IPM del ESP32 en Zephyr; `diseno.md` §3).

### ADR-10 — Silencio por hardware con XSMT y resistencia a tierra
- **Contexto:** el estado seguro debe alcanzarse aunque el software esté colgado.
- **Decisión:** 10 kΩ a tierra en XSMT; el APPCPU lo sube solo tras 3 bloques sanos.
- **Alternativa:** silencio solo por software.
- **Consecuencias:** en un reinicio el GPIO queda en alta impedancia y la resistencia silencia; hay que liberar el puente de XSMT en muchos módulos.
- **Número:** XSMT en bajo silencia (datasheet PCM510xA SLAS859); `CONSOLA_XSMT_BLOQUES_SANOS` = 3.

### ADR-11 — Arranque con 13 bloques
- **Contexto:** la mitad del búfer (125 ms) no es un número entero de bloques.
- **Decisión:** redondear hacia arriba: 13 bloques (130 ms).
- **Alternativa:** 12 bloques.
- **Consecuencias:** 130 ms entre Reproducir y el sonido.
- **Número:** nivel mínimo con arranque = 12 bloques en `sim_creditos.md`, sin vacíos.

### ADR-12 — Búfer circular por bloques, no por bytes
- **Contexto:** cada trama AUDIO trae exactamente un bloque.
- **Decisión:** ranuras de un bloque; el APPCPU procesa en la ranura, sin copia.
- **Alternativa:** búfer de bytes.
- **Consecuencias:** el crédito se expresa como límite acumulado (consumidos + capacidad), no como bloques libres.
- **Número:** 25 ranuras de 1764 B = 44,1 kB (`consola_config.h`).

### ADR-13 — Sin emulación de la placa (decisión del usuario)
- **Contexto:** se había planeado un simulador de la placa para pruebas de sistema.
- **Decisión:** se quitaron el simulador, su transporte TCP y las pruebas de punta a punta contra él; esas pruebas se hacen con la placa (`ConsolaDsp.Prueba`, `prueba_placa.py`).
- **Alternativa:** mantener el simulador.
- **Consecuencias:** las fases se renumeraron; la integración real queda toda pendiente de placa (§7, §10).
- **Número:** 0 pruebas de sistema sin placa; 6 pruebas funcionales con placa preparadas.

### ADR-14 — Preamplificación por el máximo de la respuesta de toda la cadena
- **Contexto:** restar la mayor ganancia positiva no basta: bandas vecinas reforzadas suben la curva por encima de cualquier banda sola.
- **Decisión:** buscar el máximo de $|H|$ de la cadena en una rejilla logarítmica hasta Nyquist más la $f_0$ de cada banda, refinar los 5 mayores máximos con sección áurea y restar 0,5 dB de margen.
- **Alternativa:** solo rejilla, o la mayor ganancia de banda.
- **Consecuencias:** cálculo más caro en `coef` (ADR-30).
- **Número:** la primera versión se quedaba corta hasta 3,9 dB; la final subestima ≤ 5,9·10⁻⁵ dB en 365 casos frente a 10⁵ puntos de scipy (`resumen_dsp.json`); 0 saturaciones en 2400 tonos a escala completa (`historial.md`, S2).

### ADR-15 — Banda a 0 dB = identidad exacta
- **Contexto:** con la fórmula RBJ y $b = a$, el float amplificaba el redondeo y añadía un transitorio al cambiar de banco.
- **Decisión:** una banda plana usa (1, 0, 0, 0, 0).
- **Alternativa:** la fórmula general.
- **Consecuencias:** el preset Plano es transparente.
- **Número:** SNR del preset Plano 180,6 dB en Q31 (`resumen_dsp.json`).

### ADR-16 — Numeradores en Q2.30 divididos por hasta 4
- **Contexto:** un shelf alto de +12 dB en 2 kHz da $b_1 \approx -5{,}9$, fuera del rango de Q2.30.
- **Decisión:** escalar los numeradores con un desplazamiento de hasta 2 bits; el acumulador de 64 bits deja 3 bits de guarda.
- **Alternativa:** Q4.28 para todos los coeficientes.
- **Consecuencias:** se conserva la resolución de los denominadores.
- **Número:** 0 LSB de diferencia frente a la referencia en 31 850 combinaciones (`resumen_dsp.json`).

### ADR-17 — Valores que el diseño no fijaba
- **Contexto:** el diseño daba rangos pero no valores iniciales ni pasos de todas las bandas.
- **Decisión:** Q por defecto 1,0 en los picos; paso de 0,5 dB en las cinco bandas; volumen 0 % = silencio exacto, 1–100 % lineal en dB de −60 a 0 dB, 50 % por omisión; la rampa de 104 muestras también al volver del silencio.
- **Alternativa:** dejarlo a cada implementación (firmware y aplicación).
- **Consecuencias:** firmware y aplicación comparten los mismos límites (`consola_config.h` y `Config.cs`).
- **Número:** 104 muestras = 2,36 ms a 44,1 kHz.

### ADR-18 — Trama y enlace
- **Contexto:** hace falta delimitar tramas en un flujo de bytes con errores.
- **Decisión:** `tipo u8 | seq u16 | longitud u16 | carga | crc u16`, little endian, en `COBS(trama) 00`; CRC-16/CCITT-FALSE; longitud de carga fija por tipo.
- **Alternativa:** delimitar por tiempo de inactividad o con SLIP.
- **Consecuencias:** se resincroniza en el siguiente 0x00 tras cualquier error.
- **Número:** máximo en la línea 1779 B: la trama máxima cabe en el búfer circular de recepción de 8192 B (ADR-38); "123456789" → 0x29B1; fuzz de 10⁵ tramas sin salirse de límites con ASan/UBSan (`historial.md`, S3).

### ADR-19 — CONECTAR con sesión y ACK con resultado
- **Contexto:** el PC no podía saber si la placa se había reiniciado ni por qué rechazaba una orden.
- **Decisión:** mensaje CONECTAR(sesión) que abre una sesión de créditos y pide ESTADO; ACK con OK, RANGO, LONGITUD, DESCONOCIDO, OCUPADO o FALLA; lo fuera de rango se rechaza, no se redondea.
- **Alternativa:** protocolo sin sesión.
- **Consecuencias:** cambia el protocolo de `diseno.md` §5 (ya actualizado).
- **Número:** 183 mensajes, 14 flujos y 6 escenarios de créditos en los vectores dorados, reproducidos por C, C# y un decodificador escrito solo con `protocolo.md`.

### ADR-20 — Crédito acumulado
- **Contexto:** un crédito de "bytes libres" sumado cada 10 ms ignora los bytes en tránsito y desborda el búfer.
- **Decisión:** CREDITO = (sesión, límite = consumidos + capacidad, recibidos, última seq procesada); el PC guarda 128 pares seq → bytes y resta módulo $2^{32}$.
- **Alternativa:** créditos incrementales.
- **Consecuencias:** tolera créditos o tramas perdidas, vuelta de contadores y reinicios (`protocolo.md` §7).
- **Número:** 0 desbordes en el modelo y en la simulación; 5148 en el control negativo.

### ADR-21 — Región compartida de 48 KiB en `0x3fcb9000` (hoy 80 KiB en `0x3fcb1000`, ADR-42)
- **Contexto:** el nodo `shm0` de 16 KiB no alcanza para 25 bloques y tres bancos.
- **Decisión:** reservar 48 KiB justo debajo de la memoria del APPCPU, con `BUILD_ASSERT` y `ASSERT` del enlazador en las dos imágenes; el PROCPU la inicia en PRE_KERNEL_1.
- **Alternativa:** PSRAM o `shm0`.
- **Consecuencias:** las dos imágenes deben coincidir en la dirección (comprobado en los mapas).
- **Número:** 48 KiB; dirección igual en ambas imágenes y sin solapes (`historial.md`, S4).

### ADR-22 — Sin arena de malloc en el PROCPU
- **Contexto:** la arena por omisión iba desde `_end` hasta el final de la DRAM y cubría la región compartida y la memoria del APPCPU.
- **Decisión:** `CONFIG_COMMON_LIBC_MALLOC_ARENA_SIZE=0`.
- **Alternativa:** limitarla con el enlazador.
- **Consecuencias:** el PROCPU no usa `malloc`.
- **Número:** 0 bytes de arena.

### ADR-23 — Presets con settings + NVS en una workqueue propia; consola por USB
- **Contexto:** escribir la flash puede tardar y no debe bloquear al enlace; la UART0 es del enlace.
- **Decisión:** presets en `storage_partition` desde una workqueue de prioridad 7; consola por USB Serial/JTAG; UART0 asíncrona con GDMA canales 0 y 1 (la recepción pasó a interrupciones, ADR-38).
- **Alternativa:** guardar desde `enlace_rx`; consola en la UART0.
- **Consecuencias:** el float se fija en las dos imágenes a la vez (`SB_CONFIG_CONSOLA_DSP_FLOAT`) porque cambia la forma del banco compartido.
- **Número:** `presets_wq` R = 2,834 ms de 100 ms (`rta.md`).

### ADR-24 — El I2S lo maneja el APPCPU (no hizo falta el plan B)
- **Contexto:** riesgo de que el driver I2S no funcionara desde la imagen del APPCPU.
- **Decisión:** I2S0 en GPIO 12/13/14 con el canal 1 del GDMA desde el APPCPU; cada imagen desvía las interrupciones del canal ajeno en `SYS_INIT(PRE_KERNEL_1, 41)`; `enlace_rx` espera a que arranque el APPCPU.
- **Alternativa:** plan B, el PROCPU maneja el I2S.
- **Consecuencias:** la ruta dura no cruza núcleos por bloque.
- **Número:** compila sin advertencias en las 5 variantes; funciona en placa (§6.1).

### ADR-25 — Float con FPU por hardware en el APPCPU
- **Contexto:** se suponía float emulado; el compilador del S3 genera instrucciones de FPU de simple precisión.
- **Decisión:** `float.conf` enciende la FPU en el APPCPU.
- **Alternativa:** comparar con float emulado.
- **Consecuencias:** el float por hardware es una alternativa real al Q31; el Q31 sigue por omisión por su mejor SNR en graves.
- **Número:** SNR float 55,8 dB (no cumple los 90 dB; umbral de regresión 53 dB).

### ADR-26 — Watchdog MWDT de TIMG0 con dos etapas (15 y 30 ms)
- **Contexto:** REQ-05 exige silencio a los 30 ms sin software.
- **Decisión:** el audio alimenta el MWDT por registro solo tras un bloque sano; primera etapa a 15 ms (ISR que baja XSMT, ayuda), segunda a 30 ms (reinicio del chip; la resistencia baja XSMT).
- **Alternativa:** temporizador de software o alimentar desde el PROCPU.
- **Consecuencias:** `CONSOLA_WDT_MS` limitado a 24–30 (la primera etapa, la mitad, debe superar $T + R_{audio}$).
- **Número:** 30 ms = 3 bloques; ticks de 0,5 ms (APB 80 MHz / 40 000). En placa, `colgar` provoca el reinicio `TG0WDT_SYS_RST` (§6.1).

### ADR-27 — Tras un vacío del búfer, esperar otra vez 13 bloques
- **Contexto:** reanudar con el primer bloque que llega suena a tirones.
- **Decisión:** el audio vuelve al estado de espera hasta tener 13 bloques.
- **Alternativa:** reanudar en cuanto haya un bloque.
- **Consecuencias:** un vacío se oye como un hueco de al menos 130 ms en vez de varios cortes.
- **Número:** 13 bloques (ADR-11); prueba `dsp.bufer_vacio_baja_en_104_muestras_y_vuelve`.

### ADR-28 — Ruta dura entera en IRAM y aviso de vacío desde un hilo
- **Contexto:** con `iram.conf`, algunas funciones del driver y el envío de IPM seguían en flash.
- **Decisión:** `i2s_esp32_write` se lleva a IRAM renombrando su sección; el aviso de vacío lo envía el hilo `avisos` (prioridad 5); funciones pequeñas en línea; `comprobar_iram.py` revisa también las llamadas largas (`l32r` + `callx`).
- **Alternativa:** aceptar funciones en flash dentro del bloque.
- **Consecuencias:** solo quedan en flash las funciones de iniciación y de rearranque tras error, listadas y justificadas.
- **Número:** 20 funciones de la ruta dura en IRAM con `carga_iram` y 21 con `generador_iram` (`build/verificar/logs/firmware.log`).

### ADR-29 — `coef` acelerado
- **Contexto:** con double emulado, `eq_banco_construir` costaba ≈ 22 ms estimados (plazo de entonces 9 ms) y dejaba sin CPU a `enlace_tx`.
- **Decisión:** evaluar la preamplificación en $\varphi = \sin^2(\omega/2)$ sobre una rejilla precalculada, en float con la FPU del PROCPU (`CONFIG_FPU=y`); los coeficientes RBJ siguen en double.
- **Alternativa:** reducir la rejilla o calcular en el PC.
- **Consecuencias:** las pruebas de S2 pasan sin cambios.
- **Número:** de ≈ 22 ms a 1,962 ms estimados; R = 2,584 ms de 8 ms entonces (`rta.md`; hoy 4,722 ms con la ISR de la UART, ADR-38).

### ADR-30 — Cola del I2S de 2 bloques
- **Contexto:** con 3 bloques en cola REQ-02 daba 40 ms en el peor caso.
- **Decisión:** 2 bloques.
- **Alternativa:** 3 bloques (más tolerancia a retrasos del hilo de audio).
- **Consecuencias:** el hilo de audio tiene un bloque de margen ante un retraso, no dos.
- **Número:** REQ-02 = 23,87 ms con tres bancos (§4).

### ADR-31 — Guardar presets solo con el audio detenido
- **Contexto:** borrar un sector de NVS apaga la caché compartida y bloquearía `enlace_rx` hasta ≈ 400 ms.
- **Decisión:** con audio sonando, guardar responde ACK OCUPADO y la aplicación pide pausar.
- **Alternativa:** guardar siempre y aceptar el riesgo de vacíos.
- **Consecuencias:** queda una ventana pequeña: si el audio empieza durante una escritura ya iniciada pueden perderse tramas al arrancar.
- **Número:** 400,6 ms de bloqueo frente a 6,8 ms de plazo (`rta.md`; con la recepción por interrupciones, 402,6 ms frente a 20 ms, ADR-38 y ADR-42).

### ADR-32 — Búfer de 250 ms con poco margen
- **Contexto:** la simulación de créditos muestra cuánto búfer hace falta según las pausas del PC.
- **Decisión:** mantener 250 ms y vigilarlo con el contador de vacíos; si hay vacíos, 500 ms (88 kB) todavía cabe en SRAM.
- **Alternativa:** subir ya a 500 ms (más retraso al arrancar).
- **Consecuencias:** con pausas de 200 ms el margen es de 3 bloques.
- **Número:** 0 vacíos en 600 s en todos los escenarios; con pausas de 200 ms hacen falta 22 de 25 bloques (`sim_creditos.md`).

### ADR-33 — Tres bancos de coeficientes con orden total
- **Contexto:** en S4 se usaban dos bancos y `coef` esperaba a que el APPCPU confirmara (`banco_visto`); contando REQ-02 desde el fin de la trama, esa espera lo llevaba a ≈ 30,8 ms. Esa solución (S4, "cambio de banco con confirmación") queda **reemplazada**.
- **Decisión:** tres bancos: `coef` escribe uno que no es ni el activo ni el visto, sin esperar. El APPCPU lee el activo, lo publica en `banco_visto` y relee; las cuatro operaciones son `seq_cst` (patrón de Dekker encontrado por el revisor: con solo release, C11 permitía reescribir el banco en uso).
- **Alternativa:** dos bancos con espera.
- **Consecuencias:** un banco más en la región compartida; `coef` deja de tener jitter de activación.
- **Número:** REQ-02 de ≈ 30,8 a 23,87 ms; `bancos.dos_hilos_sin_mezcla` pasa con TSan.

### ADR-34 — Comportamiento de la aplicación
- **Contexto:** el diseño no fijaba qué hace la aplicación ante pérdidas y errores.
- **Decisión:** 500 ms sin CREDITO → reconecta con sesión nueva; PING cada 1 s; al conectar envía volumen y preset recordados; OCUPADO al guardar no se reintenta ("Pausa la reproducción para guardar"), en otras órdenes se reintenta hasta 5 veces; la curva dibujada es la suma de las 5 bandas; mezcla multicanal con el centro a −3 dB y sin LFE; "Ecualizador apagado" solo en modo avanzado; presets en lista.
- **Alternativa:** desplegable de presets, reintentos sin límite.
- **Consecuencias:** comportamiento comprobado con transporte en memoria; con la placa, con `ConsolaDsp.Prueba` y la aplicación.
- **Número:** 31/31 pruebas xUnit (`build/verificar/logs/dotnet.log`).

### ADR-35 — .NET en modo de globalización invariante en WSL
- **Contexto:** en WSL falta libicu y `dotnet` aborta; instalarla pide `sudo`.
- **Decisión:** `DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1` en `verificar_todo.py`; el código C# usa siempre `CultureInfo.InvariantCulture`.
- **Alternativa:** `sudo apt install libicu78`.
- **Consecuencias:** los resultados no dependen del idioma del sistema; se compila con `-p:SatelliteResourceLanguages=en` para evitar NETSDK1188.
- **Número:** 65 advertencias NETSDK1188 evitadas en un proyecto xUnit vacío (`historial.md`, S0).

### ADR-36 — Rangos de Kconfig y endurecimiento (S8)
- **Contexto:** varias opciones admitían valores que rompen supuestos del análisis.
- **Decisión:** `CONSOLA_WDT_MS` 24–30, `CONSOLA_XSMT_BLOQUES_SANOS` 1–10, `CONSOLA_MUESTRAS_POR_BLOQUE` 44–441; resta de la rampa de volumen en 64 bits; la secuencia de banco salta de su máximo a 1 (0 = no iniciado); `bandas N` con `strtol` estricto.
- **Alternativa:** comprobaciones en tiempo de ejecución.
- **Consecuencias:** un valor fuera de rango no compila.
- **Número:** 24 ms = el mínimo con el que la primera etapa (12 ms) supera $T + R_{audio} = 11{,}7$ ms.

### ADR-37 — Zephyr `bf226c6` en vez de la revisión del curso (decisión del usuario)
- **Contexto:** el workspace estaba en `bf226c622b16` y el curso fija `2f0bc11264a8` (6 días después).
- **Decisión:** trabajar con la revisión del workspace sin cambiarla.
- **Alternativa:** mover el workspace a la revisión del curso.
- **Consecuencias:** el informe cita `bf226c6`; el ejemplo `amp_node` del curso compila sin cambios en ella.
- **Número:** `amp_node` compila con 0 advertencias (`historial.md`, S0).

### ADR-38 — Recepción de la UART por interrupciones en vez de DMA
- **Contexto:** con la placa, la API asíncrona del driver de ESP32 (DMA, dos buffers de 2048 B) entregaba bytes sobrescritos con la línea llena; agrandar los buffers lo empeoró.
- **Decisión:** la ISR `uart_isr` (`enlace.c`) vacía la FIFO al llegar a 64 B (`CONFIG_UART_ESP32_RX_FIFO_THRESH=0x40`) en un búfer circular de 8192 B y da un semáforo; `enlace_rx` lo procesa por lotes de hasta 256 B. La transmisión de `enlace_tx` pasa a sondeo (tramas de la placa ≤ 70 B).
- **Alternativa:** seguir con el DMA y buffers más grandes, o corregir el driver asíncrono de Zephyr.
- **Consecuencias:** una interrupción cada 0,213 ms con la línea llena ($U$ ≈ 0,10 en el PROCPU); REQ-06 pasa a 8192 B y 27 ms; `enlace_tx` espera a la línea por lo que no cabe en la FIFO de TX.
- **Número:** ráfaga de 20 bloques: con DMA, 99 errores de COBS y 6 de CRC; con interrupciones, 20/20 sin errores. 60 s a 100,2 bloques/s con 0 vacíos y 0 errores de trama (`historial.md`, pruebas con la placa).

### ADR-39 — Margen fijo de 3 dB y preamplificación que baja junto con los coeficientes
- **Contexto:** con la aplicación se oía saturación con el volumen al máximo y pequeños cortes al mover las perillas. Causas: la identidad (ecualizador plano) pasaba sin margen y la música real llega a 0 dBFS; al realzar una banda los coeficientes nuevos entraban al empezar el bloque, pero la preamplificación bajaba con una rampa de 10 ms; y al pasar de plano a no plano el nivel saltaba 0,5 dB.
- **Decisión:** margen de 3 dB que se aplica siempre (`CONSOLA_PREAMP_MARGEN_CDB` = 300, también con plano o bypass); cuando la preamplificación baja, cambia en la misma muestra que los coeficientes (`CONSOLA_RAMPA_BAJADA_MUESTRAS` = 1); cuando sube, rampa de un bloque. En el PC, limitador suave sobre −1 dBFS y *dither* TPDF al pasar a 16 bits.
- **Alternativa:** un limitador en la placa (más ciclos en la ruta dura), o cruzar dos bancos durante un bloque (el doble de biquads y rompe REQ-03).
- **Consecuencias:** al 100 % la salida queda en −3 dBFS (≈ 1,5 Vrms en vez de 2,1 Vrms); en 32 bits no se pierde resolución.
- **Número:** en placa, tono de 1 kHz a escala completa con la banda de Medios saltando entre −12 y +12 dB cada 50 ms: 6 saturaciones con una bajada de 32 muestras, 0 con el cambio en la misma muestra (§6.1).

### ADR-40 — Ruta dura en IRAM por omisión
- **Contexto:** el diseño pedía el código del audio en IRAM, pero la imagen que se grababa lo dejaba en la flash (IRAM era una opción, `iram.conf`). Escribir presets en la flash detiene la caché que comparten los dos núcleos.
- **Decisión:** `CONFIG_APP_HARD_PATH_IRAM=y` en `app_appcpu/prj.conf`; `comprobar_iram.py` revisa todas las variantes.
- **Alternativa:** seguir con la flash y detener el APPCPU durante cada escritura (se mantiene igual como segunda defensa).
- **Consecuencias:** 2,5 KB más de IRAM en el APPCPU.
- **Número:** `c_max` bajó de 3,13 ms a 2,84 ms en placa con el enlace y 470 cambios de banda en 15 s.

### ADR-41 — Biblioteca de canciones en la aplicación
- **Contexto:** la aplicación abría una sola canción por vez.
- **Decisión:** lista de canciones a la izquierda: una carpeta de música (con subcarpetas) y canciones agregadas a mano (selección múltiple); al elegir una suena, y al terminar sigue la siguiente. Se recuerdan en `%APPDATA%\ConsolaDsp\ajustes.json`.
- **Alternativa:** listas de reproducción con archivo propio (M3U): más trabajo, el usuario pidió carpetas.
- **Consecuencias:** la ventana crece a 1440 × 760 (mínimo 1240 × 640).
- **Número:** —

### ADR-42 — Audio de 24 bits a 4 Mbaud
- **Contexto:** el DAC recibía 32 bits, pero el enlace llevaba 16 bits (calidad CD) y estaba al 61 % de 3 Mbaud.
- **Decisión:** enlace a 4 Mbaud y AUDIO en PCM de 24 bits empaquetado (3 bytes por muestra, protocolo v2); 44,1 kHz se mantiene. El búfer compartido guarda el mismo formato del enlace (el PROCPU copia la trama sin convertir) y el APPCPU la desempaqueta a Q31 al procesar. Región compartida de 80 KiB (25 bloques de 2646 B). El búfer de recepción de la UART sigue en 8192 B (tres tramas; se llena en 20,5 ms).
- **Alternativa:** 24 bits a 48 kHz (cabe en 4 Mbaud, pero remuestrearía la música de 44,1 kHz) o 96 kHz (no cabe: haría falta más de 5 Mbaud).
- **Consecuencias:** REQ-06 pasa a ≤ 20 ms; el audio ocupa el 67 % de la línea; la aplicación convierte a 24 bits con *dither* de 24 bits; la versión 1 del protocolo queda incompatible (la aplicación rechaza la placa si `bytes_por_bloque` no coincide).
- **Número:** en placa, 5 y 6 Mbaud fallan del lado de Windows; a 4 Mbaud, 60 s de audio de 24 bits con 1874 cambios de banda sin errores ni vacíos (§6.1). RTA: $R_{enlace\_rx}$ = 2,63 ms de 20 ms; REQ-02 = 28,2 ms; REQ-04 = 2,84 ms (`rta.md`).

## 6. Evidencia sin placa

Todo esto corre en `python scripts/verificar_todo.py` (5 etapas: gcc, twister, firmware, tools, dotnet). La última ejecución completa desde una copia limpia tardó ≈ 8,8 min (`historial.md`, S8). Los registros están en `build/verificar/logs/`.

| Fase | Qué se comprobó | Resultado | Origen |
| --- | --- | --- | --- |
| S1–S3, S8 | Baterías de la biblioteca con gcc: normal, float, ASan+UBSan (Q31 y float), TSan, referencias Python | 9/9 | `logs/gcc.log` |
| S1–S3, S8 | Las mismas baterías como ztest en `native_sim` (`consola.lib`, `consola.lib.float`) | 112/112 casos | `logs/twister.log` |
| S2 | Coeficientes Q2.30 frente a la referencia | 0 LSB de diferencia en 31 850 combinaciones | `resumen_dsp.json` |
| S2 | Respuesta en frecuencia frente a la curva teórica (barrido) | Q31: 3,8·10⁻⁵ dB; float: 3,7·10⁻³ dB | `resumen_dsp.json` |
| S2 | SNR en el peor caso (graves a 20 Hz y +12 dB) | Q31: 96,1 dB; float: 55,8 dB | `resumen_dsp.json` |
| S2 | Cambio de banco a mitad del audio frente a DF-I en doble | Q31: 119,5 dB; float: 80,7 dB | `resumen_dsp.json` |
| S2 | Preamplificación frente al máximo verdadero (10⁵ puntos) | subestima ≤ 5,9·10⁻⁵ dB en 365 casos | `resumen_dsp.json` |
| S2 | Saturaciones con 2400 tonos a escala completa | 0 | `historial.md`, S2 |
| S3 | Fuzz del decodificador | 10⁵ tramas corruptas sin salirse de límites (ASan/UBSan) | `historial.md`, S3 |
| S3, S7 | Vectores dorados: C, C# y un decodificador independiente | 183 mensajes, 14 flujos, 6 escenarios de créditos | `tests/vectores/`, `historial.md` |
| S4, S5 | Firmware: todas las variantes con `--sysbuild` | 0 advertencias | `logs/firmware.log` |
| S5 | Ruta dura en IRAM | todas las funciones de la ruta dura en IRAM, sin llamadas a flash fuera de las permitidas, en cada variante | `logs/firmware.log` |
| S6 | RTA y presupuestos | todo cumple (§4) | `rta.md`, `prueba_rta.py` 6/6 |
| S6 | Simulación de créditos | 0 vacíos y 0 desbordes en 600 s, 5 escenarios | `sim_creditos.md` |
| S7 | Aplicación: protocolo, créditos, audio, curva | 31/31 pruebas; tonos a 44,1 kHz con error de 1,2·10⁻⁵ Hz; curva frente a scipy 5·10⁻⁷ dB | `logs/dotnet.log`, `historial.md` |

**Respuesta de los presets** (salida del ecualizador C frente a la referencia scipy):

![Respuesta de los presets: C frente a scipy](../tests/salidas/respuesta_presets.png)

**Mapas de memoria** (medidos en S8, antes de quitar la instrumentación; orden de magnitud, `logs/firmware.log` tiene los actuales):

| Imagen | Variante | FLASH | IRAM | DRAM |
| --- | --- | --- | --- | --- |
| PROCPU | base | 139 220 B (1,66 %) | 50 048 B de 415 492 B (12,05 %) | 81 512 B de 399 108 B (20,42 %) |
| APPCPU | base | 135 192 B (1,61 %) | 17 904 B de 128 KiB (13,66 %) | 42 248 B de 128 KiB (32,23 %) |

La DRAM del PROCPU no incluye la región compartida (48 KiB entonces, 80 KiB hoy), reservada fuera de las dos imágenes (ADR-21).

**Simulación de créditos** (`sim_creditos.md`): el PC se modela despertando cada 5 ms con retraso lognormal (mediana 1 ms, $\sigma = 1$) y pausas de Poisson cada 5 s. Con 0 vacíos en $n$ bloques, la cota superior al 95 % es

$$P_{vacío} < \frac{3}{n} = \frac{3}{60\,000} = 5{,}0 \times 10^{-5}$$

| Escenario | Vacíos (600 s) | Nivel mínimo (bloques) | Búfer mínimo sin vacíos |
| --- | --- | --- | --- |
| sin pausas | 0 | 12 | 7 (70 ms) |
| pausas de 50 ms | 0 | 12 | 9 (90 ms) |
| pausas de 100 ms | 0 | 12 | 12 (120 ms) |
| pausas de 200 ms | 0 | 2 | 22 (220 ms) |
| mezcla 50/100/200 | 0 | 3 | 22 (220 ms) |

### 6.1 Evidencia medida con la placa

Pruebas del 2026-12-01 y 2026-12-02 (`historial.md`; `scripts/prueba_placa.py` y `pc_app/ConsolaDsp.Prueba`). Son medidas **desde el PC** (tiempos del lado del puerto) **o con los contadores del firmware** (comando `estado` de la consola).

| Qué | Resultado | Cómo se midió | Req. |
| --- | --- | --- | --- |
| Ráfaga de 20 bloques, recepción por DMA | 99 errores de COBS y 6 de CRC | contadores del firmware | REQ-06 |
| Ráfaga de 20 bloques, recepción por interrupciones | 20/20 sin errores | contadores del firmware | REQ-06 |
| Audio sostenido, 60 s (`ConsolaDsp.Prueba`) | 100,2 bloques/s, 0 vacíos, 0 errores de trama, latencia 6–7 ms, búfer de la placa en 18/25 | PC y `estado` | REQ-06, REQ-07 |
| Capacidad del puerto a 3 Mbaud | 290 kB/s (teórico 300) | PC | — |
| Velocidad del enlace: 4 / 5 / 6 Mbaud | 4 Mbaud sin errores; a 5 y 6 Mbaud el driver del CH343 en Windows no escribe (la placa recibe 0 bytes) | PC y `estado` | — |
| Audio de 24 bits a 4 Mbaud, 60 s, perillas cada 30 ms (ADR-42) | 100,1 bloques/s, 1874 cambios, 0 vacíos, 0 saturaciones, 0 errores de trama en los dos sentidos, `sobrecargas=0 perdidos=0` | PC y `estado` | REQ-06, REQ-07 |
| ESTADO tras CONECTAR | 1,9–3,1 ms | PC | — |
| Intervalo entre CREDITO | 9,97 ms de media, máx. 12,9 ms (desde Windows, máx. 32 ms) | PC | — |
| PING ida y vuelta | máx. 4,3 ms (WSL) / 32 ms (Windows) | PC | — |
| ACK de 25 órdenes | máx. 5,5 ms (plazo 100 ms) | PC | REQ-09 |
| $C_{audio}$ (`c_max`), código en flash | 2,99–3,2 ms (meta ≤ 5 ms) | contador del firmware | REQ-01 |
| $C_{audio}$ (`c_max`), ruta dura en IRAM (ADR-40) | 2,83–2,84 ms | contador del firmware | REQ-01 |
| $C$ de `coef` | 0,59–1,31 ms (estimado 1,962 ms) | contador del firmware | REQ-02 |
| Guardar un preset con audio | responde OCUPADO, el audio sigue sin cortes; sin audio, 14–30 ms por guardado, 5 seguidos | PC | — |
| Watchdog (`colgar`) | reinicio `TG0WDT_SYS_RST` | consola | REQ-05 |
| Perillas moviéndose cada 30 ms durante 15–20 s, con la pila de la aplicación (`ConsolaDsp.Prueba ... perillas`) | 460–626 bancos nuevos, 0 vacíos, 0 saturaciones, 100,4–100,6 bloques/s, 0 órdenes fallidas | PC y `estado` | REQ-02, REQ-03, REQ-07 |
| Tono a escala completa (0,999), volumen 100 %, banda de −12 a +12 dB cada 50 ms (ADR-39) | antes: 6 saturaciones; después: 0 | `estado` | — |

## 7. Estado seguro

El estado seguro es el silencio. Cada falla tiene un camino que no depende del componente que falló:

| Falla | Cómo se llega al silencio | Tiempo esperado | Qué lo verifica |
| --- | --- | --- | --- |
| Software del APPCPU colgado | Deja de alimentar el MWDT: a 15 ms la ISR baja XSMT; a 30 ms el chip se reinicia, el GPIO 21 queda en alta impedancia y los 10 kΩ bajan XSMT | ≤ 15 ms (ayuda), ≤ 30 ms (garantía) | comando `colgar` en placa (reinicio por el watchdog); lógica de alimentación: `audio.ciclo_y_xsmt` |
| Bloque entregado tarde al I2S | El bloque no cuenta como sano: XSMT baja y no se alimenta el watchdog | en el mismo bloque | `audio.ciclo_y_xsmt` |
| Enlace cortado o aplicación cerrada | El búfer se vacía; el APPCPU entrega un bloque que baja en 104 muestras y sigue con silencio digital, cumpliendo REQ-01. XSMT sigue alto porque los bloques llegan a tiempo | ≤ 1 bloque (10 ms) | `dsp.bufer_vacio_baja_en_104_muestras_y_vuelve`; en placa, el vacío al cortar el flujo se cuenta en `estado` |
| Orden SILENCIO | `enlace_rx` marca `silencio` y avisa por IPM antes de cualquier otra cosa; la ISR del APPCPU baja XSMT; la ganancia digital va a cero | ≤ 2,74 ms estimado | `despacho.ordenes_y_respuestas`, `audio.ciclo_y_xsmt` |
| PROCPU colgado | El APPCPU sigue hasta vaciar el búfer (250 ms) y queda en silencio digital; el `supervisor` no corre | ≤ 250 ms + 1 bloque | sin prueba dedicada (ver §9) |
| Reinicio o falta de energía | GPIO en alta impedancia; la resistencia mantiene XSMT en bajo hasta 3 bloques sanos | inmediato | por diseño (resistencia de 10 kΩ) |
| Reloj del I2S detenido | El PCM5102A entra en ahorro de energía sin software (datasheet SLAS859) | según datasheet | datasheet |

## 8. Matriz de trazabilidad

| Req. | Implementado en | Prueba en el PC | Análisis | En placa |
| --- | --- | --- | --- | --- |
| REQ-01 | `app_appcpu/src/audio.c`, `lib/dsp/dsp.c` | `dsp.*`, `referencia_python`, `comprobar_iram.py` | $R_{audio}$ = 1,723 ms | `c_max` 2,84 ms |
| REQ-02 | `app_procpu/src/coef.c`, `lib/eq_coef/eq_coef.c`, rampas de `lib/dsp/dsp.c` | `dsp.rampa_de_volumen_sin_saltos`, `test_cambio_de_banco_a_mitad`, `EnlaceTests.Orden_Limite50CambiosPorSegundoYGanaElUltimo` | 27,94 ms | ACK ≤ 5,5 ms; 626 bancos en 20 s sin vacíos |
| REQ-03 | `lib/dsp/bancos.h` | `bancos.dos_hilos_sin_mezcla` (TSan), `bancos.libre_nunca_es_el_activo_ni_el_visto` | razonamiento de orden en `bancos.h` | sin saturaciones ni vacíos al cambiar de banco |
| REQ-04 | `app_procpu/src/enlace.c`, `app_appcpu/src/seguridad.c` | `despacho.ordenes_y_respuestas`, `audio.ciclo_y_xsmt` | 2,74 ms | — |
| REQ-05 | `app_appcpu/src/seguridad.c` | solo la lógica de alimentación (`audio.ciclo_y_xsmt`) | — | `colgar` → `TG0WDT_SYS_RST` |
| REQ-06 | `app_procpu/src/enlace.c` (ISR y `enlace_rx`) | `protocolo.*` (tramas en trozos, fuzz) | $R_{enlace\_rx}$ = 2,626 ms ≤ 20 ms | 0 errores de trama, `sobrecargas=0 perdidos=0` |
| REQ-07 | `lib/protocolo/creditos.c`, `lib/ringbuf`, `CreditosPc.cs` | `ringbuf.*`, `protocolo.creditos_*`, `EnlaceTests.Audio_*`, `Creditos_*` | `sim_creditos.md` | 0 vacíos en 60 s |
| REQ-08 | `lib/dsp/ciclo.c`, desvanecer de `lib/dsp/dsp.c` | `dsp.bufer_vacio_baja_en_104_muestras_y_vuelve` | — | — |
| REQ-09 | `lib/protocolo/despacho.c`, `SesionEnlace.cs` | `despacho.ordenes_y_respuestas`, `EnlaceTests.Orden_*` | lado placa ≈ 12,2 ms | ACK ≤ 5,5 ms |

## 9. Amenazas a la validez y limitaciones

- **Los $C_i$ del modelo son estimados.** El análisis de §4 usa conteo de operaciones con costos supuestos (80 ciclos por biquad, 200 por operación double); los contadores del firmware (§6.1) dan $C_{audio}$ y $C_{coef}$ por debajo del plazo, pero no se pasaron a `tareas.yaml`. Si `coef` costara más de 2,133 ms, el PROCPU dejaría de ser planificable (§4); en placa su máximo fue 1,52 ms.
- **Las pruebas del PC no corren en el Xtensa.** gcc y `native_sim` son x86; el orden de memoria del Xtensa (`memw`), las cachés compartidas y la latencia de las interrupciones solo se ven con la placa. TSan prueba el modelo C11, no el hardware.
- **Los tiempos de SILENCIO → XSMT (REQ-04), del corte del enlace (REQ-08) y del watchdog (REQ-05) no se cronometraron en la salida**; se apoyan en el análisis y en que el mecanismo funciona en placa.
- **El modelo del PC en `sim_creditos` es supuesto.** La distribución lognormal y las pausas de Poisson no se midieron en un Windows real; con pausas de 200 ms el margen es de 3 bloques (ADR-32).
- **El tramo del PC en REQ-09 no está acotado:** Windows no es de tiempo real.
- **Las mediciones de jitter del diseño (§3) son previas a este proyecto**, hechas en el curso con la misma placa.
- **El bloqueo de ≈ 400 ms al borrar flash** viene de valores típicos de una NOR SPI, no del datasheet de la flash concreta del módulo.
- **Una falla del PROCPU** (colgado sin que el APPCPU lo note) solo lleva al silencio cuando se vacía el búfer.
