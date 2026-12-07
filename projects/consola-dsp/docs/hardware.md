# Hardware: piezas, conexiones y pines

## Piezas

| Pieza | Para qué la usamos |
|---|---|
| ESP32-S3 DevKitC-1 N16R8 | Todo el procesamiento (dos núcleos con Zephyr) |
| Módulo DAC PCM5102A | Convierte el audio digital (I2S) en señal analógica para el jack de 3,5 mm |
| 2 cables USB-C | Conector **USB** (nativo de la ESP32-S3): audio y órdenes de la aplicación. Conector **UART** (puente CH343): grabar el firmware y consola de depuración |
| Parlante amplificado | Escuchar. La salida del PCM5102A es de línea (2,1 Vrms a escala completa); no conviene conectar audífonos directamente |
| Analog Discovery 2 | Medir los tiempos con sus entradas digitales (solo para el RET) |

## Conexiones del DAC

```text
ESP32-S3                PCM5102A
  3V3  ───────────────── VIN
  GND  ───────────────── GND
  GPIO 12 ────────────── BCK   (reloj de bit, 6,144 MHz)
  GPIO 13 ────────────── LCK   (reloj de palabra, 96 kHz)
  GPIO 14 ────────────── DIN   (datos de audio)
                         SCK, FMT, FLT y DEMP → GND
```

- **SCK a GND:** el PCM5102A genera su propio reloj interno a partir de BCK, así que no hace falta reloj maestro.
- **FMT a GND:** formato I2S estándar. **FLT y DEMP a GND:** filtro normal y sin de-énfasis.
- **XSMT:** no lo usamos. Lo dejamos como viene en el módulo (normalmente fijo en alto con su puente de soldadura), así que el DAC siempre está habilitado. El silencio lo hacemos en digital y el estado seguro lo da el watchdog: al reiniciarse la placa el I2S deja de dar reloj y el PCM5102A se calla solo.

## Todos los pines que usamos

| GPIO | Para qué | Dónde se define |
|---|---|---|
| 12, 13, 14 | I2S hacia el PCM5102A (BCK, LRCK, DATA) | `firmware/boards/esp32s3_devkitc_appcpu.overlay` |
| 19, 20 | USB nativo (USB OTG): enlace con la aplicación (ya cableado en la placa) | `firmware/boards/esp32s3_devkitc_procpu.overlay` |
| 43, 44 | UART0 por el puente CH343: grabar el firmware y consola a 115200 (ya cableado en la placa) | placa |
| 4, 5, 17 | Medición del APPCPU (ver abajo) | `esp32s3_devkitc_appcpu.overlay` |
| 6, 7, 8, 9, 18 | Medición del PROCPU (ver abajo) | `esp32s3_devkitc_procpu.overlay` |

No usamos los GPIO 26–37 (flash y PSRAM de la N16R8) ni los de arranque 0, 3, 45 y 46.

## Pines de medición para el Analog Discovery 2

Igual que en los laboratorios del curso, cada tarea sube su pin al empezar y lo baja al terminar: el ancho del pulso es su tiempo de cómputo. Conecta la tierra del Analog Discovery 2 a un GND de la placa.

| Canal | GPIO | Señal | Sube cuando | Baja cuando |
|---|---|---|---|---|
| DIO 0 | 4 | Hilo `audio` (APPCPU) | empieza un bloque | lo entregó al I2S |
| DIO 1 | 5 | Aviso IPM (APPCPU) | llega un aviso | enseguida: marca el momento |
| DIO 2 | 6 | Hilo `enlace_rx` (PROCPU) | despierta con datos | termina el lote |
| DIO 3 | 7 | Hilo `coef` (PROCPU) | empieza a calcular filtros | los publica |
| DIO 4 | 8 | Hilo `enlace_tx` (PROCPU) | empieza a enviar una trama | la dejó en la cola del USB |
| DIO 5 | 9 | Recepción USB, `al_recibir` (PROCPU) | llega una transferencia | la copió al búfer |
| DIO 6 | 17 | Vacío del búfer de audio | un pulso por cada vacío | — |
| DIO 7 | 18 | Orden SILENCIO | `enlace_rx` la atiende | la marcó y avisó al APPCPU |
| DIO 8 | 13 | LRCK del I2S | reloj del DAC, para ver cuándo se detiene | — |

## Formato de la señal de audio

- 96 kHz, estéreo, palabras de 32 bits en formato I2S, BCK = 64 × fs = 6,144 MHz.
- La placa genera los dos relojes; no hay MCLK.

## Los dos conectores USB

Mientras corre el firmware, el conector **USB** deja de ser el USB Serial/JTAG de fábrica: lo toma el USB OTG y Windows lo ve como un puerto COM nuevo ("Dispositivo serie USB", VID `2FE3`, PID `00D5`). Por eso el firmware se graba por el conector **UART**, que además lleva la consola de depuración. Si la placa queda en un estado raro, mantener BOOT apretado al reiniciar la deja en el modo de descarga de la ROM y se puede grabar igual por el conector UART.
