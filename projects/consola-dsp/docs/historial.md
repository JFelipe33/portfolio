# Historial de construcción

Cómo se construyó el proyecto, fase por fase, con las decisiones tomadas en el camino y lo que se encontró al conectar la placa. Sirve para entender por qué el código es como es; el diseño vigente está en `diseno.md` y las decisiones resumidas, como ADR, en `informe_tecnico.md`.

El proyecto se construyó en fases (S0–S10), cada una implementada y revisada por separado hasta su aprobación.

| Fase | Estado | Ciclos de revisión | Evidencia | Commit |
| --- | --- | --- | --- | --- |
| S0 Entorno y esqueleto | aprobada | 2 | amp_node del profesor compila (sysbuild, 0 advertencias); hello_world corre en native_sim; verificar_todo.py rc=0 sin verdes falsos (casos reproducidos por el revisor) | ver git log |
| S1 Configuración y búfer circular | aprobada | 1 | ctest 3/3 (normal, ASan+UBSan, TSan; 16 casos, 10⁶ bloques entre dos hilos); twister 16/16 en native_sim; fallas inyectadas detectadas | ver git log |
| S2 DSP | aprobada | 2 | ctest 8/8 (Q31, float, ASan, TSan, referencia scipy); twister 56/56; coeficientes 0 LSB en 31 850 combinaciones; barrido 3,8·10⁻⁵ dB; SNR 95,5 dB (tras llevar la rejilla a Nyquist en S3); 0 saturaciones en 2400 tonos; `tests/salidas/respuesta_presets.png` | ver git log |
| S3 Protocolo | aprobada | 1 | ctest 9/9, twister 96/96; fuzz 10⁵ tramas sin salirse de límites (ASan/UBSan); vectores dorados de una referencia Python independiente (183 mensajes, 14 flujos, 6 escenarios de créditos); modelo de créditos 0 desbordes (control negativo 5148); el revisor implementó un decodificador solo con `protocolo.md` y reprodujo todos los vectores | ver git log |
| S4 Firmware PROCPU | aprobada | 2 | sysbuild de las dos imágenes sin advertencias (normal y carga.conf); región compartida en 0x3fcb9000 igual en ambas y sin solapes; `memw` en ringbuf; despacho portable con prueba; ctest 9/9 | ver git log |
| S5 Firmware APPCPU | aprobada | 3 + ajuste del script | 5 variantes de firmware sin advertencias (base, carga, carga+iram, generador+iram, float+traza); `comprobar_iram.py`: 20/21 funciones de la ruta dura en IRAM, sin llamadas a flash salvo iniciación; ctest y twister verdes | ver git log |
| S6 Análisis de tiempo y búfer | aprobada | 2 | RTA de los dos núcleos cumple con C estimados (coef R 2,58 de 8 ms; audio U 0,172); REQ-02 23,9 ms; REQ-04 0,80 ms; sim_creditos 0 vacíos (mínimo 22 bloques con pausas de 200 ms); tonos M-18; prueba_rta 6/6 | ver git log |
| S7 Aplicación de Windows | aprobada | 2 | dotnet build y test 31/31 sin advertencias; todos los vectores dorados (CRC, COBS, 183 mensajes, 14 flujos, 6 escenarios de créditos); tonos a 44,1 kHz con error de 1,2·10⁻⁵ Hz; curva frente a scipy 5·10⁻⁷ dB; ventana de la propuesta B (pendiente de abrir en Windows) | ver git log |
| S8 Integración y endurecimiento | aprobada | 1 | copia limpia: las 5 etapas de verificar_todo pasan desde cero (≈ 8,8 min); `docs/trazabilidad.md` sin huecos ocultos (28 pruebas nombradas existen); selección de banco extraída a `lib/dsp/bancos.h` con prueba de dos hilos y TSan | ver git log |
| S9 Documentos de entrega | aprobada | 2 | `informe_tecnico.md` (RET, 37 ADR, unas 30 cifras comprobadas contra su origen por el revisor) y (documento retirado) (SOP con M-01..M-21 y F-1..F-6); sin manual ni declaración de IA por decisión del usuario | ver git log |
| S10 Cierre | aprobada | 1 | README.md principal y resumen final en PROGRESO.md (revisados por el orquestador) | ver git log |

## Entorno detectado

Registrado en S0 (2026-11-30) en WSL2: Ubuntu 26.04.1 LTS, núcleo 6.18.33.2-microsoft-standard-WSL2, x86_64.

| Herramienta | Versión | Dónde |
| --- | --- | --- |
| Zephyr (workspace) | `bf226c622b16cfc2fdae854e42435e0fb2c08398` (2026-08-26), `VERSION` 4.4.99, arranca como `v4.4.0-13197-gbf226c622b16` | `~/zephyrproject/zephyr` |
| Zephyr fijado por el profesor | `2f0bc11264a8e72e214f3db0a3fa221eb022453a` (2026-09-01) | `4101137-real-time-systems-main/west.yml` |
| Zephyr SDK | 1.0.1, cadena `xtensa-espressif_esp32s3_zephyr-elf` (gcc 14.3.0) | `~/zephyr-sdk-1.0.1` |
| Blobs `hal_espressif` | presentes (`lib/esp32s3`), no hizo falta `west blobs fetch` | `~/zephyrproject/modules/hal/espressif/zephyr/blobs` |
| Python | 3.14.4 (entorno virtual del workspace) | `~/zephyrproject/.venv` |
| west | v1.5.0 (incluye `west twister`) | venv |
| numpy / scipy / matplotlib | 2.5.2 / 1.18.1 / 3.11.2 | venv |
| pytest / PyYAML / esptool | 9.1.1 / 6.0.3 / 5.3.1 | venv |
| CMake / Ninja | 4.2.3 / 1.13.2 | sistema |
| gcc / g++ del PC | 15.2.0 (Ubuntu 15.2.0-16ubuntu1), con `gcc-multilib` (32 bits para `native_sim`) | sistema |
| dtc | 1.7.2 | sistema |
| .NET SDK | 8.0.428 (runtimes Microsoft.NETCore.App y AspNetCore.App 8.0.34); requiere `DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1` porque falta libicu | `~/.dotnet` (instalado con `dotnet-install.sh --channel 8.0`, sin `sudo`) |

**Rutas de compilación:** todo se compila desde `Proyecto/` con la carpeta de salida en `Proyecto/build/<nombre>` (fuera del repo del profesor y fuera de `consola-dsp/`). `scripts/verificar_todo.py` compila en `consola-dsp/build/verificar/` (ignorada por git) y deja un registro por etapa en `consola-dsp/build/verificar/logs/`.

**Comprobación de las dos cadenas (S0):**

- `west build -p -b esp32s3_devkitc/esp32s3/procpu 4101137-real-time-systems-main/firmware/amp_node/app_procpu --sysbuild -d build/prueba_amp`: compila y enlaza las dos imágenes sin cambios y sin advertencias (0 líneas con `warning` en el registro).

  | Imagen | FLASH | IRAM | DRAM | irom | drom |
  | --- | --- | --- | --- | --- | --- |
  | `app_procpu` | 201 620 B (2,40 %) | 44 652 B de 415 492 B (10,75 %) | 59 032 B de 399 108 B (14,79 %) | 18 064 B | 136 084 B |
  | `app_appcpu` | 134 780 B (1,61 %) | 14 032 B de 128 KiB (10,71 %) | 27 104 B de 128 KiB (20,68 %) | 10 236 B | 69 372 B |

- `west build -p -b native_sim samples/hello_world -d build/hello_native` y `zephyr.exe`: compila sin advertencias (placa `native_sim/native`, 32 bits) y arranca (`*** Booting Zephyr OS build v4.4.0-13197-gbf226c622b16 ***`). El sample tiene cambios locales del usuario en el repo de Zephyr; no se tocaron.

## Decisiones tomadas durante la construcción

(Fecha, decisión, motivo. Las que cambian el diseño se reflejan también en `diseno.md` y como ADR en el informe. Las referencias a mediciones M-xx y a la instrumentación por GPIO son de la etapa en que se planeaba medir con un analizador lógico; esa parte se quitó el 2026-12-02.)

- **2026-11-30, S0. .NET en modo de globalización invariante.** En WSL no está instalada libicu (el paquete `libicu78` pide `sudo`) y sin ella `dotnet` aborta al arrancar. Se usa `DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1`, que `scripts/verificar_todo.py` pone en el entorno de sus etapas (junto con `DOTNET_CLI_TELEMETRY_OPTOUT=1`). Consecuencia: el código C# formatea y analiza números y fechas siempre con `CultureInfo.InvariantCulture`, de modo que el resultado no depende del idioma del sistema (en Windows la aplicación corre con ICU normal). Si el usuario prefiere ICU en WSL: `sudo apt install libicu78`. Efecto secundario: en modo invariante el SDK no reconoce los idiomas de los recursos satélite de los paquetes de prueba y emite NETSDK1188 (65 advertencias en un proyecto xUnit vacío); se evita compilando con `-p:SatelliteResourceLanguages=en` (lo pasa `verificar_todo.py`; en S7 conviene fijarlo también en `pc_app/Directory.Build.props`).
- **2026-11-30, S1. Arranque con 13 bloques (130 ms).** La mitad del búfer (125 ms) no es un número entero de bloques de 10 ms; se redondea hacia arriba. Corregido en `diseno.md` §5.
- **2026-11-30, S1. Q por defecto de los filtros de pico = 1,0.** El diseño fija el rango (0,5–4) pero no el valor inicial.
- **2026-11-30, S1. Paso de ganancia de 0,5 dB en las cinco bandas.** El diseño lo indica solo para Graves; se generaliza para que todas las perillas se comporten igual.
- **2026-11-30, S1. Búfer circular por bloques, no por bytes.** Cada trama AUDIO trae un bloque y el APPCPU consume bloques contiguos sin copia. El crédito que ve el PC es el límite acumulado de S3 (consumidos + capacidad), no los bloques libres.
- **2026-11-30, S1. Concurrencia verificada en el nivel gcc.** En `native_sim` los hilos no corren en paralelo; las fallas de orden de memoria las detecta la variante con ThreadSanitizer. El nivel ztest comprueba lógica e integración.

- **2026-11-30. Sin emulación de la placa.** El usuario pidió quitar toda prueba que emule la ESP32-S3: se elimina la fase "Simulador de la placa" (antes S6), la carpeta `sim/`, las pruebas de sistema contra el simulador, el transporte TCP de la aplicación y la prueba de punta a punta contra el simulador. Esas pruebas se harán con la placa conectada y quedan descritas en (documento retirado). Las fases siguientes se renumeran (S7→S6 … S11→S10). Se conservan las pruebas unitarias de la biblioteca portable (gcc y ztest en `native_sim`), que prueban la lógica en el PC y no emulan la placa.
- **2026-11-30, S2. Regla de preamplificación (cambia el diseño §6).** "Restar la mayor ganancia positiva" no basta: con bandas vecinas reforzadas la curva sube más que cualquier banda sola. Se usa el máximo de la respuesta acumulada de la cadena: rejilla logarítmica de 128 puntos más la f0 de cada banda no plana, y los 5 mayores máximos locales refinados con 20 pasos de sección áurea; margen de 0,5 dB. La primera versión (solo rejilla) se quedaba corta hasta 3,9 dB y saturaba con picos angostos; la regla final queda a ≤ 0,00012 dB del máximo verdadero (10⁵ puntos, scipy) y el revisor comprobó 0 saturaciones en 2400 tonos a escala completa. Costo: 9,7 µs en el PC; en el PROCPU queda por medir (S4).
- **2026-11-30, S2. Prueba de escala completa con tonos que entran en 10 ms.** Un tono encendido de golpe sobrepasa 0 dBFS incluso con el filtro ideal en doble precisión; ese caso lo cubre la saturación.
- **2026-11-30, S2. Banda a 0 dB = identidad exacta** (1, 0, 0, 0, 0) en vez de la fórmula RBJ con b = a, que en float amplificaba el redondeo y añadía un transitorio en el cambio de banco.
- **2026-11-30, S2. Numeradores en Q2.30 divididos por hasta 4** (desplazamiento ≤ 2): un shelf alto de +12 dB en 2 kHz tiene b1 ≈ −5,9. El acumulador de 64 bits usa 3 bits de guarda.
- **2026-11-30, S2. Volumen:** 0 % = silencio exacto; 1–100 % lineal en dB de −60 a 0 dB; 50 % por omisión. La rampa de silencio de 104 muestras se aplica también a la vuelta del audio.
- **2026-11-30, S2. Variante float:** no cumple los 90 dB de SNR del plan en graves (57,0 dB frente a 96,5 dB en Q31, graves a 20 Hz y +12 dB); sus umbrales son de regresión. Es evidencia para M-08. Que el float sea emulado depende de `CONFIG_FPU`: el compilador del ESP32-S3 genera instrucciones de FPU de simple precisión. Verificar en S5.
- **2026-11-30, S3. Trama y enlace.** `tipo u8 | seq u16 | longitud u16 | carga | crc u16`, little endian, enviada como `COBS(trama) 00`; carga máxima 1764 B, máximo en el enlace 1779 B (cabe en el DMA de 2048 B). CRC-16/CCITT-FALSE (0x1021, inicial 0xFFFF, sin reflejar; "123456789" → 0x29B1). COBS canónico. Códigos: PC→placa 0x01–0x07, placa→PC 0x81–0x85 (bit 7 = sentido); longitud de carga fija por tipo.
- **2026-11-30, S3. Mensajes nuevos (cambian el diseño §5).** CONECTAR(sesión) abre una sesión de créditos y pide ESTADO; con la sesión el PC detecta reinicios de la placa. ACK lleva resultado: OK, RANGO, LONGITUD, DESCONOCIDO, OCUPADO, FALLA. Validación estricta: lo fuera de rango se rechaza, no se redondea.
- **2026-11-30, S3. Crédito acumulado.** CREDITO = (sesión, límite = consumidos + capacidad, recibidos, última seq procesada). El PC guarda 128 pares seq → bytes enviados y calcula lo disponible con resta módulo $2^{32}$; cubre bytes en tránsito, créditos o AUDIO perdidos, vuelta de contadores y reinicios. Especificado y demostrado en `firmware/lib/protocolo/protocolo.md` §7.
- **2026-11-30, S3. Preamplificación hasta Nyquist.** La rejilla llega a 0,5·fs (un shelf alto sigue subiendo entre 0,49·fs y Nyquist). SNR Q31 en el peor caso: 95,5 dB; float 56,0 dB (umbral de regresión 53 dB).
- **2026-11-30, S4. Cambio de banco con confirmación del APPCPU (reemplaza "mín. 20 ms entre cambios").** `coef` reescribe el banco inactivo solo cuando el APPCPU publicó `banco_visto` igual al activo; con el audio sonando y sin confirmación, no escribe (REQ-03). Presupuesto de REQ-02 en el peor caso: $\le 10$ ms de espera $+ 1$ ms de sondeo $+ C_{coef} + \le 10$ ms hasta el bloque siguiente; cumple 30 ms si $C_{coef}$ es menor que unos 8 ms más la latencia del I2S. Pendiente de placa (M-10, M-12).
- **2026-11-30, S4. Región compartida en `0x3fcb9000`, 48 KiB**, justo debajo del APPCPU (el nodo `shm0` de 16 KiB no alcanza); protegida con `BUILD_ASSERT` y `ASSERT` del enlazador en las dos imágenes. El PROCPU la inicia en PRE_KERNEL_1, antes de arrancar al APPCPU, y escribe una firma al final.
- **2026-11-30, S4. `CONFIG_COMMON_LIBC_MALLOC_ARENA_SIZE=0` en el PROCPU.** La arena de malloc por omisión iba de `_end` hasta el final de la DRAM y cubría la región compartida y la memoria del APPCPU (riesgo que ya está en `amp_node` del curso).
- **2026-11-30, S4. IPM como timbre.** El dato vive en la memoria compartida; el id del IPM se puede pisar, así que la ISR del APPCPU lee `silencio` ante cualquier aviso.
- **2026-11-30, S4. Presets con settings + NVS** en `storage_partition`, desde una workqueue propia de prioridad 7 (no estaba en §7). Consola de depuración por USB Serial/JTAG; la UART0 queda solo para el enlace, con API asíncrona sobre GDMA (canales 0 y 1). El float se fija en las dos imágenes a la vez (`SB_CONFIG_CONSOLA_DSP_FLOAT`) porque cambia la forma del banco compartido.
- **2026-11-30, S5. El I2S se maneja desde el APPCPU** (no hizo falta el plan B). I2S0 en GPIO 12/13/14 con el canal 1 del GDMA; la UART del PROCPU usa el canal 0. Cada imagen desvía en `SYS_INIT(PRE_KERNEL_1, 41)`, justo después del DMA, las interrupciones del canal ajeno; `enlace_rx` espera a que el APPCPU arranque antes de activar la recepción. Pendiente de placa (M-15, M-21).
- **2026-11-30, S5. Float con FPU por hardware (cambia la premisa de M-08).** La ESP32-S3 tiene FPU de simple precisión; `float.conf` la enciende en el APPCPU. Diseño §3 y §11 actualizados.
- **2026-11-30, S5. Watchdog MWDT de TIMG0 alimentado por registro solo tras un bloque sano.** Reinicio del chip a 30 ms (cumple REQ-05 con la resistencia de XSMT); una ISR a 15 ms baja XSMT antes, como ayuda. Diseño §9 y M-03 actualizados.
- **2026-11-30, S5. Ruta dura entera en IRAM con `iram.conf`.** `i2s_esp32_write` se lleva a IRAM renombrando su sección en la biblioteca del driver (probado con Zephyr bf226c6); los aviso de vacío los envía un hilo `avisos` (prioridad 5) para que el audio no llame a IPM; funciones pequeñas forzadas en línea (`CONSOLA_EN_LINEA`). `scripts/comprobar_iram.py` lo comprueba en cada verificación, siguiendo también las llamadas largas (`l32r` + `callx`); solo se permiten en flash funciones de iniciación o de rearranque tras error, listadas y justificadas.
- **2026-11-30, S5. Variantes compiladas en cada verificación:** base, carga, carga+iram, generador+iram, float+traza (cubren M-01 a M-21; M-20 cambia el tamaño de bloque y el protocolo v1, se compila aparte al medir). Traza CTF del PROCPU por UART1 (GPIO 15/16) hacia un adaptador USB-UART aparte.
- **2026-11-30, S5. Tras un vacío del búfer el audio vuelve a esperar 13 bloques** antes de sonar, para no sonar a tirones.
- **2026-11-30, S5. Revisión.** Tras 3 ciclos el firmware quedó aprobado por el revisor; la última corrección fue solo del script de comprobación. El orquestador verificó el ajuste (las dos funciones de iniciación añadidas a la lista permitida se llaman una sola vez al arrancar el hilo de audio) sin un cuarto ciclo, con la autorización general del usuario.
- **2026-11-30, S6. El análisis RTA obligó a acelerar `coef`.** Con double emulado, `eq_banco_construir` costaba unos 22 ms estimados (plazo 9 ms) y dejaba sin CPU a `enlace_tx` (créditos). La preamplificación se evalúa ahora en $\varphi = \sin^2(\omega/2)$ sobre una rejilla precalculada, en float con la FPU del PROCPU (`CONFIG_FPU=y`); los coeficientes RBJ siguen en double. C estimado 1,07 ms, R 1,67 ms de 9 ms. Las pruebas de S2 pasan sin cambios.
- **2026-11-30, S6. Cola del I2S de 2 bloques** (antes 3). Con 3, REQ-02 daba 40 ms en el peor caso; con 2 da exactamente 30 ms (≤ 10 ms de espera a `banco_visto` + 1 bloque hasta el banco nuevo + 1 bloque en la cola). Cumple sin margen; se confirma con M-12.
- **2026-11-30, S6. Guardar presets solo con el audio detenido** (ACK OCUPADO si suena). El borrado de un sector de NVS bloquearía `enlace_rx` hasta unos 400 ms. Queda una ventana pequeña: si el audio empieza a sonar durante una escritura ya iniciada, pueden perderse tramas al arrancar.
- **2026-11-30, S6. Búfer de 250 ms con poco margen.** La simulación de créditos da 0 vacíos en todos los escenarios, pero con pausas de 200 ms del PC hacen falta 22 de los 25 bloques. Se mantiene 250 ms y se vigila en M-16 y M-21.

- **2026-12-01, S6. Tres bancos de coeficientes (reemplaza la espera a `banco_visto` de S4).** Contando REQ-02 desde el fin de la trama, como lo mide M-12, la espera de hasta un bloque lo llevaba a unos 30,8 ms. Con tres bancos `coef` siempre tiene uno libre que no es ni el activo ni el visto; el APPCPU publica el índice que usa y relee el activo (REQ-03). REQ-02 estimado: 23,9 ms (inactividad de la UART + R de `enlace_rx` + R de `coef` + 1 bloque + 1 bloque en la cola del I2S + filtro del DAC). `coef` modelado con T = 3,33 ms (6 controles a 50 cambios/s) y D = 8 ms; costos de double emulado a 200 ciclos por operación. Con FPU_SHARING en Xtensa no hace falta `K_FP_REGS`. El revisor encontró un patrón de Dekker entre la publicación de `banco_activo` (coef) y la pareja escribir `banco_visto` / releer activo (audio): con solo release, C11 permitía reescribir el banco en uso; la publicación pasó a `seq_cst` (las cuatro operaciones quedan con orden total). Corrección comprobada por el orquestador.
- **2026-12-01, S7. Aplicación (decisiones de comportamiento).** Si pasan 500 ms sin CREDITO, reconecta con una sesión nueva; PING cada 1 s para medir la latencia; al conectar envía el volumen y el preset recordados; guardar un preset con respuesta OCUPADO no se reintenta y muestra "Pausa la reproducción para guardar" (OCUPADO en otras órdenes se reintenta hasta 5 veces); la curva dibujada es la suma de las 5 bandas, sin preamplificación ni volumen; mezcla de más de dos canales en el orden WAVE con el centro a −3 dB y sin LFE; "Ecualizador apagado" (bypass) solo en el modo avanzado; tema claro según la propuesta B; presets en lista en vez de desplegable.
- **2026-12-01, S7. Pendiente de Windows:** abrir la ventana, la captura `docs/img/app.png` y el decodificador de Media Foundation (MP3, FLAC, AAC). Pendiente de placa: la prueba de punta a punta.
- **2026-12-01, S8. Endurecimiento.** Resta de la rampa de volumen en 64 bits; la secuencia de banco salta de su máximo a 1 (0 = no iniciado); `bandas N` con `strtol` estricto; rangos de Kconfig: `CONSOLA_WDT_MS` 24–30 (la primera etapa, la mitad, debe pasar de $T + R_{audio}$), `CONSOLA_XSMT_BLOQUES_SANOS` 1–10, `CONSOLA_MUESTRAS_POR_BLOQUE` 44–441 (solo 441 se compila y prueba).

- **2026-12-01, S9. Sin declaración de uso de IA ni manual de usuario** (decisión del usuario). Se quitan de (documento retirado).

- **2026-12-01. Modelo de tiempos tras la recepción por interrupciones.** ISR de la UART: T 0,213 ms (64 B de FIFO), C 0,021 ms. `enlace_rx`: T 27,3 ms, D 27 ms, R 2,52 ms. `enlace_tx` transmite por sondeo y espera a la línea por lo que no cabe en la FIFO de TX (128 B): se supone un tráfico de 185 B por ventana de 10 ms (3 ACK, un ESTADO y el CREDITO), con R 9,44 ms de 10 ms. Con ráfagas mayores (p. ej. 16 respuestas) no sería planificable: si las mediciones lo muestran, pasar la TX a interrupciones o subir su plazo. U del PROCPU 0,816; REQ-02 27,9 ms y REQ-04 2,74 ms (pesimistas: suponen un lote de 8192 B).

## Preguntas al usuario y respuestas

- **2026-11-30, S0. Revisión de Zephyr distinta a la del profesor.** El workspace está en `bf226c622b16` (2026-08-26) y el `west.yml` del curso fija `2f0bc11264a8` (2026-09-01). Pregunta: ¿cambiar el workspace a la revisión del profesor o trabajar con la actual? **Respuesta del usuario:** usar la revisión actual sin cambiar nada. Comprobado que el ejemplo `amp_node` del profesor compila sin cambios en esta revisión. Esta revisión es la que se cita en el informe.

## Pruebas con la placa (2026-12-01)

Placa conectada: ESP32-S3 (240 MHz, PSRAM 8 MB, flash de 16 MB) con puente **CH343** (no CP2102N) en la UART y el USB nativo para la consola. Grabado con `west flash` vía usbipd.

**Fallas encontradas y corregidas en placa:**
- El GDMA no arrancaba en el APPCPU: el driver reserva una interrupción por cada una de las 10 entradas del devicetree y el APPCPU se quedaba sin líneas. Se limitan a los canales 0 y 1 en `boards/esp32s3_devkitc_appcpu.overlay`.
- El I2S no quedaba listo: el driver crea su cola con `k_msgq_alloc_init` y el APPCPU no tenía heap. `CONFIG_HEAP_MEM_POOL_SIZE=1024` en `app_appcpu/prj.conf` (solo se usa al iniciar).
- El APPCPU se colgaba al arrancar: el PROCPU leía los presets de la flash (`settings_load`) con el APPCPU ya corriendo desde la flash, y las operaciones de flash cortan la caché compartida. Los presets se cargan ahora en `POST_KERNEL` 39, antes de arrancar al APPCPU (flash adelantada a prioridad 35), y al guardar se detiene el APPCPU (`esp_cpu_stall`) y se pausa el MWDT mientras dura la escritura.
- Diagnóstico nuevo en la memoria compartida (`appcpu_arranque`, `appcpu_error`, versión 4), visible con `estado`.

**Medido (pruebas funcionales por la UART, `scripts/prueba_placa.py`):** ESTADO a CONECTAR en 1,9–3,1 ms; CREDITO cada 9,97 ms de media (máx. 12,9 ms; desde Windows, máx. 32 ms por la latencia del puerto); PING ida y vuelta máx. 4,3 ms (WSL) / 32 ms (Windows); ACK de 25 órdenes máx. 5,5 ms (REQ-09 del lado de la placa, plazo 100 ms); rango inválido rechazado; 0 errores de trama a 3 Mbaud. C del audio medido por el firmware (`c_max`): 3,0–3,2 ms con código en flash (meta ≤ 5 ms). C de `coef`: 0,59–1,31 ms. El watchdog reinicia la placa cuando el audio no lo alimenta (visto como `TG0WDT_SYS_RST`, REQ-05 cualitativo).

**Segunda tanda (2026-12-01):**
- **La recepción por DMA perdía datos.** Con la API asíncrona del driver de ESP32 y la línea llena, los bytes llegaban sobrescritos (99 errores de COBS y 6 de CRC en una ráfaga de 20 bloques). Agrandar los buffers lo empeoró. Se pasó a recepción por interrupciones: la ISR vacía la FIFO (umbral 64 B) en un búfer circular de 8192 B y `enlace_rx` procesa por lotes; la transmisión de la placa pasa a sondeo (tramas ≤ 70 B). Ráfagas de 20 bloques: 20/20 sin errores. Cambia REQ-06 (búfer de 8192 B, ≤ 27 ms) y M-15 en el diseño.
- **El límite de ~50 bloques/s era del script de prueba en Python**, no del sistema: el puerto da 290 kB/s a 3 Mbaud (teórico 300) y el cliente de consola `pc_app/ConsolaDsp.Prueba` (mismo `ConsolaDsp.Core` que la aplicación) sostiene **100,2 bloques/s durante 60 s con 0 vacíos, 0 errores de trama, latencia de 6–7 ms y el búfer de la placa en 18/25**.
- **Presets:** guardar con el audio sonando responde OCUPADO y el audio sigue sin cortes; cinco guardados seguidos sin audio (14–30 ms cada uno) sin que la placa deje de responder.
- **Watchdog:** `colgar` provoca `TG0WDT_SYS_RST` (REQ-05).
- C del audio medido por el firmware: 2,99–3,08 ms (código en flash).

## Correcciones y reorganización (2026-12-02)

Problemas que se oían con la aplicación y su arreglo, comprobados en placa:

- **Saturación con el volumen al máximo.** La cadena plana pasaba sin margen y la música real llega a 0 dBFS; además, a escala completa el PCM5102A da 2,1 Vrms, demasiado para muchas entradas de amplificador. Ahora la preamplificación aplica siempre un margen fijo de 3 dB (también con el ecualizador plano o en bypass): al 100 % la salida queda en −3 dBFS. En el PC, los picos sobre −1 dBFS que dejan los decodificadores y el remuestreo se limitan con una curva suave en vez de recortarse, y el paso a 16 bits lleva *dither* TPDF.
- **Pequeños cortes al mover las perillas.** Dos causas: al pasar de plano a no plano el nivel saltaba 0,5 dB (la identidad no tenía margen y el resto sí), y al realzar una banda los coeficientes nuevos entraban de golpe mientras la preamplificación tardaba un bloque en bajar, así que la señal recortaba. Ahora el margen es el mismo siempre y la preamplificación baja en la misma muestra que cambian los coeficientes (sube con rampa). Prueba: tono a escala completa, banda de Medios saltando de −12 a +12 dB cada 50 ms: antes 6 saturaciones, después 0; con la pila de la aplicación moviendo una perilla cada 30 ms durante 20 s, 626 bancos nuevos, 0 vacíos, 0 saturaciones y 100,4 bloques/s.
- **Alta fidelidad.** Se revisó la cadena: el DAC recibe palabras de 32 bits (su máximo) y todo el procesamiento es en 32 bits; el límite está en el enlace, que lleva calidad CD (16 bits, 44,1 kHz). Detalle y cómo subirlo en `diseno.md` §11.
- **Ruta dura en IRAM por omisión** (antes era una opción): `c_max` bajó de 3,13 a 2,84 ms.
- **Biblioteca de canciones en la aplicación:** carpeta de música y canciones agregadas a mano, con paso automático a la siguiente.
- **Se quitó todo lo de mediciones con el Analog Discovery 2:** los pines de instrumentación (GPIO 4, 5, 6, 7, 17 y 18), la traza CTF por UART1 (GPIO 15/16), la carga sintética, (documento retirado), `trazabilidad.md` y los documentos de planeación. Quedan solo los pines funcionales (`hardware.md`).
- Una observación de método: el script de prueba en Python (`estres.py`, fuera del repositorio) mostraba vacíos al mover perillas, pero eran del propio script en Windows (su bucle se detenía hasta 280 ms); con el cliente en C# no hubo ninguno.

## Audio de 24 bits a 4 Mbaud (2026-12-03)

- **Velocidad del enlace, probada en placa** con el cliente C# (misma pila que la aplicación) y firmware compilado a cada velocidad: 4 Mbaud sin errores; a 5 Mbaud el driver del CH343 en Windows no escribe (tiempo vencido, la placa recibe 0 bytes) y a 6 Mbaud el proceso quedó colgado dentro del driver hasta desconectar el cable. Límite práctico: 4 Mbaud.
- **Formato elegido: 24 bits a 44,1 kHz** (protocolo v2, 2646 B por bloque, 67 % de la línea). Se descartó 48 kHz para no remuestrear la música de 44,1 kHz. El búfer compartido guarda el PCM de 24 bits tal como llega (región de 80 KiB); el APPCPU lo convierte a Q31 al procesar.
- **Resultado en placa:** 60 s de audio de 24 bits con una perilla moviéndose cada 30 ms: 100,1 bloques/s, 1874 cambios, 0 vacíos, 0 saturaciones, 0 errores de trama en los dos sentidos. Pruebas funcionales del protocolo (`prueba_placa.py`): ESTADO con versión 2 y 2646 B por bloque, 25 ACK correctos, rango rechazado, presets.
- Vectores dorados regenerados para la versión 2; modelo de tiempos a 4 Mbaud (todo planificable).

## Estado actual

Funciona en placa de punta a punta, con audio de 24 bits: la aplicación reproduce, el ecualizador y el volumen responden sin cortes ni saturación, los presets se guardan con el audio detenido y el watchdog reinicia la placa si el audio se cuelga. `python scripts/verificar_todo.py` pasa las 5 etapas.

Lo que queda abierto está en `README.md`, sección "Cómo continuar".
