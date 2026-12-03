# Hardware: piezas, conexiones y pines

## Piezas

| Pieza | Para qué la usamos |
|---|---|
| ESP32-S3 DevKitC-1 N16R8 | Todo el procesamiento (dos núcleos con Zephyr) |
| Módulo DAC PCM5102A | Convierte el audio digital (I2S) en señal analógica para el jack de 3,5 mm |
| 2 cables USB-C | Conector **UART** (puente CH343): audio y órdenes de la aplicación. Conector **USB** (nativo): grabar el firmware y consola de depuración |
| Parlante amplificado | Escuchar. La salida del PCM5102A es de línea (2,1 Vrms a escala completa); no conviene conectar audífonos directamente |
| Analog Discovery 2 | Medir los tiempos con sus entradas digitales (solo para el RET) |

## Conexiones del DAC

```text
ESP32-S3                PCM5102A
  3V3  ───────────────── VIN
  GND  ───────────────── GND
  GPIO 12 ────────────── BCK   (reloj de bit, 2,8224 MHz)
  GPIO 13 ────────────── LCK   (reloj de palabra, 44,1 kHz)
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
| 43, 44 | UART0 hacia el PC por el puente CH343 (ya cableado en la placa) | `firmware/boards/esp32s3_devkitc_procpu.overlay` |
| 19, 20 | USB nativo: grabar y consola (ya cableado en la placa) | placa |
| 4, 5, 17 | Medición del APPCPU (ver abajo) | `esp32s3_devkitc_appcpu.overlay` |
| 6, 7, 8, 9, 18 | Medición del PROCPU (ver abajo) | `esp32s3_devkitc_procpu.overlay` |

No usamos los GPIO 26–37 (flash y PSRAM de la N16R8) ni los de arranque 0, 3, 45 y 46.

## Pines de medición para el Analog Discovery 2

Igual que en los laboratorios del curso, cada tarea sube su pin al empezar y lo baja al terminar: el ancho del pulso es su tiempo de cómputo. Conecta la tierra del Analog Discovery 2 a un GND de la placa.

| Canal | GPIO | Señal |
|---|---|---|
| DIO 0 | 4 | Hilo `audio` (un pulso por bloque) |
| DIO 1 | 5 | ISR del IPM |
| DIO 2 | 6 | Hilo `enlace_rx` |
| DIO 3 | 7 | Hilo `coef` |
| DIO 4 | 8 | Hilo `enlace_tx` (un pulso por trama enviada) |
| DIO 5 | 9 | ISR de la UART |
| DIO 6 | 17 | Vacío del búfer de audio |
| DIO 7 | 18 | Llega la orden SILENCIO |
| DIO 8 | 13 | LRCK del I2S (para ver cuándo se detiene el reloj) |

## Formato de la señal de audio

- 44,1 kHz, estéreo, palabras de 32 bits en formato I2S, BCK = 64 × fs.
- La placa genera los dos relojes; no hay MCLK.
