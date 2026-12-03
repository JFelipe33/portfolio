# Consola DSP en tiempo real sobre ESP32-S3 — Diseño

Es la fuente de verdad del proyecto: qué hace el sistema, cómo está repartido y por qué. Las decisiones con su contexto están en `informe_tecnico.md` (ADR) y la historia de la construcción en `historial.md`.

## 1. Resumen

La consola reproduce música enviada desde una aplicación de Windows y la procesa en una ESP32-S3 con Zephyr: ecualizador de 5 bandas y volumen, con salida por un DAC PCM5102A. La aplicación solo envía el audio y las órdenes de control; todo el procesamiento ocurre en la ESP32-S3.

El reto de tiempo real: cada 10 ms el sistema debe entregar al DAC un bloque de 441 muestras estéreo (44,1 kHz). Si se atrasa una sola vez, el DAC se queda sin datos (un *underrun*) y se oye un corte. El diseño reparte el trabajo para que el audio cumpla su plazo aunque el enlace y el otro núcleo estén ocupados, y lo respalda con análisis de tiempo de respuesta y pruebas en la placa.

## 2. Arquitectura

Cada núcleo tiene una sola responsabilidad: el APPCPU hace el audio y nada más; el PROCPU hace todo lo que puede esperar. Los dos se comunican por una región de memoria compartida y avisos IPM.

```mermaid
flowchart TB
  PC["Computador · aplicación Windows (C#, WPF)<br/>decodifica el archivo; envía audio, ecualización, volumen y SILENCIO"]
  subgraph S3["ESP32-S3 · Zephyr AMP"]
    PRO["PROCPU (firme y blando)<br/>enlace UART por interrupciones con CRC · búfer circular<br/>coeficientes Q2.30 · presets · supervisor · consola"]
    APP["APPCPU (ruta dura)<br/>441 muestras cada 10 ms: búfer → 5 biquads → volumen → I2S<br/>código en IRAM, cálculo en Q31 · alimenta el watchdog · maneja XSMT"]
    SHM[("Memoria compartida en SRAM interna<br/>búfer de 250 ms · bancos de coeficientes · estado")]
  end
  DAC["DAC PCM5102A · XSMT con pull-down → jack 3,5 mm"]
  WDT["Watchdog de hardware · límite 30 ms"]
  PC <-->|"UART 4 Mbaud: audio de 24 bits y órdenes ↓ · créditos y confirmaciones ↑"| PRO
  PRO -->|escribe| SHM
  SHM -->|lee| APP
  PRO -->|IPM| APP
  APP -->|I2S| DAC
  APP -->|"kick tras bloque sano"| WDT
  WDT -.->|"mordida: reinicio → XSMT baja"| DAC
```

| Componente | Función |
| --- | --- |
| ESP32-S3 DevKitC-1 N16R8 | Todo el procesamiento. El conector UART (puente USB-UART; en la placa usada, un CH343) lleva el audio y el control; el conector USB queda para depuración |
| Módulo DAC PCM5102A | Salida estéreo por I2S hacia un jack de 3,5 mm |
| Resistencia de 10 kΩ | Mantiene XSMT en bajo por defecto (estado seguro) |
| Computador con Windows | Fuente del audio y única interfaz de control |
| Cable de audio y parlante amplificado | Escuchar la salida |

## 3. Decisiones de diseño

Cada decisión se apoya en un número o en un límite conocido del hardware o del software, de la misma placa (ESP32-S3 N16R8) con la revisión de Zephyr fijada.

| Decisión | Alternativa descartada | Por qué |
| --- | --- | --- |
| Audio solo en el APPCPU; lo demás en el PROCPU (dos imágenes Zephyr, AMP) | Todo en un núcleo | Con carga, un lazo periódico compartiendo núcleo llegó a 10,5 µs de jitter máximo; solo en el APPCPU y en IRAM, a 0,25 µs |
| Código del audio en IRAM y datos en SRAM interna | Ejecutar desde flash o usar PSRAM | Los dos núcleos comparten la caché de la flash; con carga en el otro núcleo, el lazo desde flash subió a 12–21 µs. La PSRAM pasa por la misma caché |
| DSP en punto fijo (Q31) | Float | La ESP32-S3 solo tiene FPU de simple precisión y Zephyr la deja apagada por omisión; Q31 da más precisión que float32 en graves (96,1 dB frente a 55,8 dB de SNR en el peor caso, `tests/salidas/resumen_dsp.json`) sin depender de la FPU. El float, con la FPU encendida, queda como experimento |
| Audio por la UART a 4 Mbaud | El USB nativo del S3 | El driver USB Serial/JTAG de Zephyr envía un byte por paquete: unos 60 KiB/s, una cuarta parte de lo que pide el audio de 24 bits. La UART a 4 Mbaud da unos 400 kB/s (5 Mbaud no funciona con el driver del CH343 en Windows) |
| Ecualizador y volumen en la ESP32-S3 | Procesar en el PC | El búfer guarda 250 ms; si procesara el PC, cada cambio se oiría con ese retraso. Aplicado a la salida, se oye en ≤ 30 ms |
| Lógica en una biblioteca C portable, sin Zephyr | Lógica dentro de los hilos de Zephyr | Se prueba en el PC y el firmware queda como adaptadores delgados |
| Búfer circular de un escritor y un lector, sin candados | Cola con candado entre núcleos | Sin candados entre núcleos no hay inversión de prioridad ni esperas |
| Control de flujo por créditos que envía la ESP32-S3 | Que el PC envíe a su ritmo | Manda el reloj del I2S de la placa; el PC nunca se adelanta ni se atrasa |
| IPM solo para avisos | IPM para datos | IPM tiene un solo espacio por sentido y un mensaje nuevo pisa al anterior |
| Silencio por hardware (XSMT con resistencia a tierra) | Silencio solo por software | El estado seguro se alcanza aunque el software esté colgado |

## 4. Requisitos de tiempo

Cada requisito tiene una condición, una respuesta y un plazo que una prueba puede fallar.

| ID | Requisito | Tipo | Dónde |
| --- | --- | --- | --- |
| REQ-01 | Mientras el audio esté activo, cada bloque de 441 muestras se procesa y se entrega al I2S antes de que el DMA termine el anterior (plazo = periodo = 10 ms). | Duro | APPCPU |
| REQ-02 | Cuando llega un cambio de ecualizador o volumen, el cambio sale por el DAC en ≤ 30 ms. | Firme | Ambos núcleos |
| REQ-03 | Ningún bloque se procesa con una mezcla de coeficientes viejos y nuevos. | Firme | Ambos núcleos |
| REQ-04 | Cuando llega la orden SILENCIO, el pin XSMT baja en ≤ 5 ms. | Duro | Ambos núcleos |
| REQ-05 | Si el audio deja de alimentar el watchdog durante 30 ms, el hardware lleva la salida al silencio sin depender del software. | Duro | APPCPU |
| REQ-06 | El búfer circular de recepción de la UART (8192 bytes) nunca se desborda: `enlace_rx` lo vacía antes de que se llene, ≤ 20 ms a la velocidad máxima de la línea. | Firme | PROCPU |
| REQ-07 | Mientras se reproduce con el PC en uso normal, el búfer de audio no se vacía (0 vacíos en 10 min). | Blando | PC + PROCPU |
| REQ-08 | Cuando el audio deja de llegar (cable desconectado o aplicación cerrada), la salida baja a silencio en un bloque, sin ruido. | Firme | APPCPU |
| REQ-09 | Cuando el usuario mueve un control, la aplicación recibe la confirmación en ≤ 100 ms. | Blando | PC + PROCPU |

El audio se clasifica como duro porque en este producto un solo corte es una falla audible que no se puede corregir después.

**Planificabilidad.** El APPCPU tiene una sola tarea periódica y una interrupción, así que basta con que el tiempo de cómputo de un bloque más el de la interrupción no pase del periodo:

$$C_{audio} + C_{ISR} \le T = 10\ \text{ms}$$

La meta es $C_{audio} \le 5\ \text{ms}$, es decir, $U_{APPCPU} \le 0{,}5$. En el PROCPU las prioridades siguen el orden de los plazos y cada hilo se verifica con el análisis de tiempo de respuesta, iterado hasta que no cambie, usando los $C_i$ medidos:

$$R_i = C_i + B_i + \sum_{h \in hp(i)} \left\lceil \frac{R_i}{T_h} \right\rceil C_h \qquad R_i \le D_i$$

## 5. Audio enviado desde la aplicación

El audio estéreo de 24 bits a 44,1 kHz necesita 264,6 kB/s (266,5 kB/s con las tramas). La línea a 4 Mbaud transporta unos 400 kB/s, así que el audio usa cerca del 67 % y queda espacio para las órdenes de control. El puente USB-UART de la placa es un CH343; en placa, 4 Mbaud funciona sin errores y 5 Mbaud no (el driver de Windows no escribe a esa velocidad).

**Cómo viaja el audio:**

1. La aplicación acepta cualquier archivo que Windows pueda decodificar (WAV, MP3, FLAC, AAC, entre otros), con cualquier frecuencia, número de canales y resolución. Siempre lo convierte al formato de la consola, PCM estéreo de 24 bits a 44,1 kHz: remuestrea (sinc con ventana de Kaiser), duplica el canal si es mono, mezcla a estéreo si trae más canales, limita suave los picos por encima de −1 dBFS que dejan los decodificadores y el remuestreo, y pasa a 24 bits con *dither* TPDF. Si Windows no puede abrir un formato, lo dice con un mensaje claro.
2. Envía el audio en tramas de un bloque (2646 bytes: 441 × 2 canales × 3 bytes). Cada trama lleva tipo, número de secuencia, longitud y CRC-16, delimitada con COBS. Las órdenes de control viajan por el mismo enlace, intercaladas.
3. En la ESP32-S3, el PROCPU recibe por interrupciones: la ISR vacía la FIFO de la UART en un búfer circular de 8192 bytes y el hilo `enlace_rx` verifica cada trama y copia el audio, tal cual llega, a un búfer circular de 250 ms (25 bloques, 66,2 kB) en SRAM interna.
4. El APPCPU lee un bloque cada 10 ms, lo procesa y lo envía al DAC.

**Control de flujo por créditos:** cada 10 ms la ESP32-S3 informa un límite acumulado: los bytes de audio consumidos más la capacidad del búfer, junto con los bytes que ya aceptó hasta la última trama procesada. La aplicación descuenta lo que envió después de esa trama (los bytes en tránsito) y nunca pasa el límite, aunque se pierda un crédito o una trama (detalle en `protocolo.md` §7; corregido en S3: un crédito de "bytes libres" sumado cada 10 ms desbordaría el búfer). La reproducción arranca con el búfer a la mitad, redondeada hacia arriba a bloques enteros: 13 bloques (130 ms), que es el retraso entre pulsar Reproducir y oír el sonido.

**Si el búfer se vacía**, el APPCPU sigue cumpliendo su plazo: entrega un bloque que baja suavemente a silencio, cuenta el evento y sigue. Es un vacío del búfer (REQ-07), no un incumplimiento de REQ-01.

**Detalle práctico:** en esta placa, DTR y RTS del puerto UART reinician el chip; la aplicación abre el puerto sin moverlas.

**Protocolo:**

| Mensaje | Sentido | Contenido | Respuesta |
| --- | --- | --- | --- |
| AUDIO | PC → S3 | Un bloque de 441 muestras estéreo de 24 bits | Ninguna; lo regulan los créditos |
| SET_BANDA | PC → S3 | Banda, tipo, f0 (Hz), ganancia (0,01 dB), Q (× 1000) | ACK con número de secuencia |
| SET_VOLUMEN | PC → S3 | Volumen 0–100 %, bypass | ACK |
| SILENCIO | PC → S3 | Activar o desactivar | ACK |
| PRESET | PC → S3 | Guardar o cargar, número (guardar solo con el audio detenido; si suena, ACK OCUPADO) | ACK + ESTADO |
| PING | PC → S3 | Marca de tiempo | PONG |
| CONECTAR | PC → S3 | Número de sesión (agregado en S3) | ESTADO |
| PONG | S3 → PC | La marca de tiempo recibida | — |
| ACK | S3 → PC | Número de secuencia y tipo confirmados, resultado (OK o motivo del rechazo) | — |
| CREDITO | S3 → PC | Sesión, límite acumulado, bytes aceptados, última trama procesada | Cada 10 ms |
| ESTADO | S3 → PC | Parámetros vigentes | Al conectar (respuesta a CONECTAR) y tras PRESET |
| ALARMA | S3 → PC | Vacío del búfer o audio detenido | Inmediata |

La especificación exacta de bytes vive en `firmware/lib/protocolo/protocolo.md` y la implementan, por separado, el firmware (C) y la aplicación (C#). Los vectores dorados de `tests/vectores/` comprueban que los dos lados coinciden.

## 6. Programa de ecualización y volumen

El APPCPU aplica a cada bloque una cadena fija de cinco filtros y el volumen. El PROCPU calcula los coeficientes, que usan funciones costosas (seno, coseno, potencias), y se los entrega listos. La preamplificación se busca en float con la FPU del PROCPU y sin funciones trascendentes por punto; los coeficientes se calculan en doble precisión. Costo estimado de `coef`: 1,96 ms, con tiempo de respuesta de 2,58 ms (`tests/salidas/rta.md`).

**Cadena por bloque (APPCPU):**

1. Toma 441 muestras estéreo del búfer circular, o silencio si está vacío.
2. Convierte de 24 bits a Q31.
3. Aplica la preamplificación automática: atenúa la entrada en el máximo de la respuesta de toda la cadena de filtros, más un margen fijo de 3 dB que se aplica siempre (también con el ecualizador plano), para que subir una o varias bandas no sature y para que el nivel no salte al pasar de plano a no plano. El PROCPU calcula ese máximo con los coeficientes. Cuando la preamplificación baja (se realzó una banda) cambia en la misma muestra que los coeficientes; cuando sube, con una rampa de un bloque.
4. Pasa por 5 filtros biquad en serie, con estados independientes por canal.
5. Aplica el volumen con una rampa dentro del bloque, para que un cambio no produzca saltos.
6. Satura, convierte a 32 bits y entrega el bloque al I2S: palabras de 32 bits, la máxima resolución que acepta el PCM5102A.

**Bandas.** Un filtro *shelf* sube o baja todo lo que está por debajo (graves) o por encima (agudos) de su frecuencia; un filtro de pico actúa solo alrededor de su frecuencia, y la Q define qué tan angosto es ese pico.

| Banda | Tipo | Frecuencia por defecto | Rango de frecuencia | Ganancia | Q |
| --- | --- | --- | --- | --- | --- |
| Graves | Shelf | 80 Hz | 20–500 Hz | ±12 dB en pasos de 0,5 dB | 0,707 fija |
| Medios-graves | Pico | 250 Hz | 50 Hz–2 kHz | ±12 dB | 0,5–4 |
| Medios | Pico | 1 kHz | 200 Hz–8 kHz | ±12 dB | 0,5–4 |
| Medios-agudos | Pico | 4 kHz | 1–16 kHz | ±12 dB | 0,5–4 |
| Agudos | Shelf | 10 kHz | 2–20 kHz | ±12 dB | 0,707 fija |

**El filtro.** Cada banda es un biquad IIR en forma directa I:

$$y[n] = b_0\,x[n] + b_1\,x[n-1] + b_2\,x[n-2] - a_1\,y[n-1] - a_2\,y[n-2]$$

con coeficientes normalizados ($a_0 = 1$) calculados con las fórmulas del *Audio EQ Cookbook* de Robert Bristow-Johnson. Las muestras van en Q31 y los coeficientes en Q2.30, porque algunos valen hasta 2; las sumas usan un acumulador de 64 bits. Un bloque son 4410 evaluaciones de filtro (5 bandas × 2 canales × 441 muestras).

**Volumen.** De 0 a 100 % en la aplicación, convertido a una escala de −60 dB a 0 dB, más SILENCIO. Con el margen de 3 dB de la preamplificación, el 100 % sale a −3 dBFS (≈ 1,5 Vrms del PCM5102A en vez de 2,1 Vrms), lo que ya no satura la entrada de los amplificadores comunes. SILENCIO baja el pin XSMT del DAC y pone la ganancia digital en cero.

**Cómo llega un cambio al audio:**

1. La aplicación envía la banda y su ganancia (o el volumen) en un mensaje de control.
2. El PROCPU calcula los coeficientes y los escribe en un banco que no es ni el activo ni el último que el APPCPU dijo estar usando (`banco_visto`). Con tres bancos siempre hay uno libre, así que no espera.
3. Cambia el índice del banco activo en una sola escritura atómica y avisa al APPCPU por IPM. El APPCPU, al empezar cada bloque, lee el activo, lo publica en `banco_visto` y relee el activo; si cambió entre las dos lecturas, repite.
4. El APPCPU lee el índice solo al empezar cada bloque: ningún bloque mezcla coeficientes (REQ-03) y el cambio se oye en el bloque siguiente.

Los estados de los filtros no se reinician al cambiar coeficientes. La aplicación limita los cambios a 50 por segundo por control. Los presets (Plano, Voz, Graves+, Brillante y 4 del usuario) se guardan en la flash con el subsistema *settings* de Zephyr, solo con el audio detenido: borrar un sector de la flash detiene la caché compartida cientos de milisegundos, lo que dejaría sin recibir al enlace y podría cortar el audio (análisis de S6).

## 7. Estructura del código

El proyecto se desarrolla en WSL2 (Ubuntu), dentro del workspace de Zephyr que ya existe (`~/zephyrproject`), en `zephyr/samples/rts/Proyecto/consola-dsp`. El firmware es un proyecto Zephyr con *sysbuild*: una compilación produce dos imágenes, una por núcleo, y un solo `west flash` graba las dos. El PROCPU arranca al APPCPU solo si IPM está habilitado en su imagen. Cada núcleo ejecuta su propio Zephyr.

```text
consola-dsp/
├── firmware/
│   ├── lib/                  # C11 portable, sin Zephyr: lo prueba el PC
│   │   ├── config/           # consola_config.h: bandas, bloque, fs, tamaños (un solo lugar)
│   │   ├── dsp/              # biquad Q31, preamplificación, volumen con rampa, saturación
│   │   ├── eq_coef/          # fórmulas del cookbook → Q2.30
│   │   ├── protocolo/        # COBS, CRC-16, tramas, créditos, protocolo.md
│   │   └── ringbuf/          # búfer circular SPSC con barreras de memoria
│   ├── common/               # memoria compartida y mensajes IPM (de las dos imágenes)
│   ├── app_procpu/           # enlace, bufer, coef, presets, supervisor, consola; sysbuild
│   ├── app_appcpu/           # audio, seguridad (XSMT, watchdog)
│   ├── conf/                 # opciones: generador.conf (tono de prueba), float.conf
│   └── boards/               # overlays por núcleo
├── pc_app/                   # solución C# (.NET 8, WPF): App, Core, Tests, Prueba
├── tests/                    # pruebas de lib/ en el PC, referencia Python, vectores dorados
├── tools/                    # rta.py, simulación de créditos, generador de tonos
├── scripts/                  # verificar_todo.py, comprobar_iram.py, prueba_placa.py
└── docs/                     # diseño, hardware, informe técnico, historial
```

**Hilos de la ESP32-S3** (en Zephyr, número menor = más prioridad):

| Hilo | Núcleo | Prioridad | Se activa | Hace |
| --- | --- | --- | --- | --- |
| `audio` | APPCPU | 2 | Cuando el I2S libera un bloque (cada 10 ms) | Lee el búfer, aplica la cadena, entrega el bloque, alimenta el watchdog |
| ISR del IPM | APPCPU | Interrupción | Aviso de SILENCIO | Baja XSMT de inmediato y vuelve |
| `enlace_rx` | PROCPU | 2 | Cada lote de la FIFO de la UART (el búfer de 8192 B se llena en ≥ 20 ms) | Verifica tramas, copia audio al búfer, despacha órdenes; un SILENCIO se avisa al APPCPU en el acto |
| `coef` | PROCPU | 4 | Cada cambio; escribe un banco libre sin esperar (tres bancos); los cambios seguidos se juntan en un solo banco | Calcula coeficientes y cambia de banco |
| `enlace_tx` | PROCPU | 5 | Cada 10 ms | Envía créditos y confirmaciones |
| `supervisor` | PROCPU | 6 | Cada 50 ms | Comprueba que el contador de bloques avanza |
| `consola` | PROCPU | 9 | Cada 5 ms (duerme entre lecturas) | Comandos de depuración: estado, generador, colgar, bandas, hilos |

Todos los hilos se bloquean o duermen. La memoria compartida (región de SRAM interna reservada en el devicetree de las dos imágenes) guarda el búfer circular con sus índices, los tres bancos de coeficientes con el índice activo y un número de secuencia, la ganancia, la bandera de silencio y el estado del audio. Cada campo tiene un solo escritor y cada escritura de un índice va después de una barrera de memoria.

**Pines** (la DevKitC-1 N16R8 usa los GPIO 26–37 para la flash y la PSRAM; 0, 3, 45 y 46 son de arranque):

| Función | GPIO |
| --- | --- |
| I2S BCK / LRCK / DATA hacia el PCM5102A | 12 / 13 / 14 |
| XSMT del DAC | 21 |
| UART0 TX / RX hacia el PC (puente CH343) | 43 / 44 |
| USB Serial/JTAG (consola de depuración y grabación) | 19 / 20 |

El cableado completo está en `hardware.md`.

## 8. Aplicación gráfica (propuesta B)

La aplicación solo sirve para controlar: elegir y reproducir el audio, ecualizar y ajustar el volumen. No muestra telemetría ni datos técnicos.

![Propuesta B: curva y perillas](img/propuesta_b.png)

La imagen es una referencia de estilo generada con Gemini; los valores que muestra son ilustrativos.

**Ventana:**

| Zona | Contenido |
| --- | --- |
| Barra superior | Agregar canciones, nombre de la canción, Anterior/Reproducir-Pausa/Detener/Siguiente, barra de progreso con tiempos, puerto e indicador "Conectado" |
| Lista de canciones (izquierda) | Las canciones de la carpeta de música elegida (con subcarpetas) y las agregadas a mano; al elegir una suena, y al terminar sigue la siguiente |
| Curva | Respuesta del ecualizador de 20 Hz a 20 kHz en escala logarítmica, con 5 puntos que se arrastran (arriba/abajo cambia la ganancia; en modo avanzado, izquierda/derecha cambia la frecuencia y la rueda del ratón cambia la Q). La curva se calcula en el PC con las mismas fórmulas, solo para dibujar |
| Perillas | Una por banda (Graves, Medios-graves, Medios, Medios-agudos, Agudos) con su valor en dB; doble clic vuelve a 0 |
| Panel derecho | Deslizador vertical de volumen con su porcentaje, botón Silenciar y lista de presets |

**Principios:** una sola ventana; nombres que cualquiera entiende; controles grandes con su valor visible; modo avanzado cerrado por defecto; un único indicador de estado y mensajes cortos que dicen qué hacer; la aplicación recuerda puerto, preset, volumen, carpeta de música y canciones agregadas.

**Tecnología y módulos:** C# con .NET 8 y WPF, patrón MVVM, solo para Windows.

| Módulo | Responsabilidad |
| --- | --- |
| `ConsolaDsp.App` | Vistas y modelos de vista (WPF, MVVM) |
| `ConsolaDsp.Core/Audio` | `IDecodificador` (Media Foundation vía NAudio en Windows; lector WAV propio, multiplataforma, para pruebas), conversión a 44,1 kHz estéreo de 24 bits con remuestreador administrado y entrega por bloques |
| `ConsolaDsp.Core/Enlace` | `ITransporte` con la implementación de puerto serie (`System.IO.Ports.SerialPort`, DTR y RTS apagados); tramas, CRC, créditos. La interfaz permite reemplazar el puerto en las pruebas unitarias |
| `ConsolaDsp.Core/Protocolo` | Codificación y decodificación de mensajes |
| `ConsolaDsp.Core/Ecualizador` | Cálculo de la curva para dibujar y límites de cada banda |
| `ConsolaDsp.Tests` | Pruebas xUnit (`net8.0`, corren en Linux/WSL), incluidas las de vectores dorados |
| `ConsolaDsp.Prueba` | Cliente de consola para probar con la placa: reproduce un WAV con la misma pila que la aplicación (y opcionalmente mueve perillas) e informa bloques/s, vacíos y errores |

## 9. Estado seguro y watchdog

El estado seguro es el silencio: ante cualquier falla, el DAC deja de sonar sin que el software tenga que hacer nada.

El mecanismo es el pin XSMT del PCM5102A: en bajo silencia y en alto deja sonar ([datasheet PCM510xA](https://www.ti.com/lit/pdf/slas859)). Una resistencia de 10 kΩ lo mantiene en bajo y el APPCPU lo sube solo después de varios bloques sanos. Si el chip se reinicia, el GPIO queda en alta impedancia y la resistencia silencia la salida. En muchos módulos PCM5102A, XSMT viene fijado a alto con un puente de soldadura que hay que abrir.

El software baja XSMT con un flanco rápido (el datasheet pide menos de 20 ns para el silencio normal; si el pin tarda 6 ms o más, el chip pasa a su protección por subtensión, §11.3). La rampa de silencio dura 104 muestras, unos 2,4 ms a 44,1 kHz (§9.3.3). Segunda capa sin software: si el reloj del I2S se detiene, el DAC entra en ahorro de energía.

**Quién alimenta y quién muerde:**

1. Solo el hilo de audio alimenta el watchdog de hardware, y solo después de entregar un bloque a tiempo. Nunca un temporizador: seguiría alimentando aunque el audio estuviera muerto.
2. El límite es de 30 ms (3 bloques). El watchdog (MWDT de TIMG0, alimentado por registro solo tras un bloque sano) reinicia el chip a los 30 ms; en el reinicio el GPIO queda en alta impedancia y la resistencia de 10 kΩ baja XSMT (REQ-05). Una interrupción a los 15 ms baja XSMT antes, solo como ayuda por software.
3. El `supervisor` del PROCPU comprueba que el contador de bloques avance y lo reporta en la consola de depuración.

Si el watchdog no se puede manejar desde la imagen del APPCPU, lo alimenta el PROCPU, pero solo cuando ve avanzar el contador de bloques del audio.

## 10. Riesgos

| Riesgo | Qué hacer |
| --- | --- |
| I2S y DMA desde la imagen del APPCPU | Resuelto: funciona en placa (el GDMA reparte sus canales entre los dos núcleos, `common/gdma_reparto.h`) |
| Memoria compartida entre las dos imágenes | Reservar la misma región de SRAM interna en el devicetree de ambas y comprobar las direcciones en los mapas de memoria de las dos compilaciones |
| Ancho de banda real de la UART | Medido en placa (2026-12-01): la recepción por DMA del driver perdía datos con la línea llena; por interrupciones, 100 bloques/s sostenidos durante 60 s sin errores ni vacíos. Si no alcanzara, bajar a 32 kHz estéreo (128 kB/s) cambiando un solo parámetro |
| El PC se atrasa al enviar | El búfer de 250 ms lo absorbe: la simulación de créditos da 0 vacíos y pide al menos 22 bloques con pausas de 200 ms del PC, así que el margen es pequeño. Si aparecen vacíos con la aplicación, 500 ms (88 kB) todavía cabe en SRAM |
| XSMT fijo en el módulo DAC | Revisar el módulo y abrir el puente de soldadura antes de cablear (`hardware.md`) |

## 11. Calidad de audio (alta fidelidad)

| Tramo | Formato | Límite |
| --- | --- | --- |
| Archivo → aplicación | Lo que traiga (16 o 24 bits, cualquier frecuencia) | Windows lo decodifica en float |
| Aplicación → placa (UART a 4 Mbaud) | PCM **24 bits**, 44,1 kHz, estéreo (2117 kbit/s) | La línea da 400 kB/s; el audio usa 267 kB/s |
| Procesamiento en la placa | Q31 (32 bits) con acumulador de 64 bits | — |
| Placa → DAC (I2S) | Palabras de 32 bits a 44,1 kHz, BCK = 64 × fs | 32 bits es la máxima resolución del PCM5102A |

Un archivo de 24 bits llega entero al DAC y uno de 16 bits (CD, MP3) también, sin pérdida: los 8 bits extra del enlace llevan la precisión del decodificador y del *dither*. Todo el procesamiento ocurre en 32 bits, así que el ecualizador y el volumen no agregan ruido de cuantización audible.

**Por qué 44,1 kHz y no 48 o 96 kHz.** A 4 Mbaud cabrían 24 bits a 48 kHz (292 kB/s), pero casi toda la música (CD, MP3, la mayoría de los FLAC) está a 44,1 kHz: con 44,1 kHz llega al DAC muestra por muestra, sin remuestrear. 96 kHz × 24 bits (576 kB/s) no cabe: haría falta más de 5 Mbaud, y el driver del CH343 en Windows no pasa de 4. Tampoco serviría que la placa interpolara a 88,2 o 176,4 kHz: el PCM5102A ya sobremuestrea 8 veces por dentro.

**Para cambiar el formato** (por ejemplo, 48 kHz): `CONSOLA_FS_HZ` y `CONSOLA_MUESTRAS_POR_BLOQUE` (480 para 10 ms) en `consola_config.h` y Kconfig, `Config.FsHz`/`MuestrasPorBloque` en `ConsolaDsp.Core/Config.cs` y en `tests/ref_protocolo/protocolo_ref.py`, regenerar los vectores dorados y subir la versión del protocolo.
