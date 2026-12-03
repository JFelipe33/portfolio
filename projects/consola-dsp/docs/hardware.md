# Hardware: piezas, pines y cableado

## Piezas

| Pieza | Para qué |
| --- | --- |
| ESP32-S3 DevKitC-1 N16R8 (16 MB de flash, 8 MB de PSRAM) | Todo el procesamiento (dos núcleos con Zephyr) |
| Módulo DAC PCM5102A (los comunes de 6 pines + puentes de soldadura) | Salida estéreo por I2S hacia un jack de 3,5 mm |
| Resistencia de 10 kΩ | Mantiene XSMT en bajo (silencio) mientras el firmware no lo suba |
| 2 cables USB-C | Puerto **UART** (puente CH343): audio y órdenes de la aplicación. Puerto **USB** (USB Serial/JTAG nativo): grabar el firmware y consola de depuración |
| Parlante amplificado o audífonos con amplificador | Escuchar. La salida del PCM5102A es de línea (2,1 Vrms a escala completa, carga mínima 1 kΩ): no conviene conectar audífonos de baja impedancia directo |

## Pines usados

| Función | GPIO de la ESP32-S3 | Hacia |
| --- | --- | --- |
| I2S BCK (reloj de bit, 2,8224 MHz) | 12 | `BCK` del PCM5102A |
| I2S LRCK / WS (reloj de palabra, 44,1 kHz) | 13 | `LCK` (o `LRCK`) del PCM5102A |
| I2S DATA | 14 | `DIN` del PCM5102A |
| XSMT (alto = sonando, bajo = silencio) | 21 | `XSMT` del PCM5102A, con 10 kΩ a GND |
| UART0 TX / RX (enlace con el PC a 3 Mbaud) | 43 / 44 | puente CH343 de la placa (ya cableado) |
| USB D− / D+ (consola y grabación) | 19 / 20 | conector USB de la placa (ya cableado) |

No usar: GPIO 26–37 (flash y PSRAM de la N16R8) ni 0, 3, 45 y 46 (pines de arranque). Los pines están definidos en `firmware/boards/esp32s3_devkitc_appcpu.overlay` (I2S y XSMT) y `firmware/boards/esp32s3_devkitc_procpu.overlay` (UART0 y consola).

## Cableado del PCM5102A

```text
ESP32-S3                PCM5102A
  3V3  ───────────────── VIN (o VCC; algunos módulos aceptan 5 V)
  GND  ───────────────── GND
  GPIO 12 ────────────── BCK
  GPIO 13 ────────────── LCK / LRCK
  GPIO 14 ────────────── DIN
  GPIO 21 ──────┬─────── XSMT
                └─ 10 kΩ ─ GND
                         SCK  → GND (sin reloj maestro: el PCM5102A usa su PLL con BCK)
                         FMT  → GND (formato I2S)
                         FLT  → GND (filtro normal)
                         DEMP → GND (sin de-énfasis)
```

**Ojo con los puentes de soldadura del módulo.** En la mayoría de los módulos, la parte de atrás tiene los puentes H1L–H4L para FLT, DEMP, XSMT y FMT, y XSMT suele venir fijado a alto (sonando siempre). Hay que **abrir el puente de XSMT** para que el firmware lo maneje; si no, el silencio por hardware y el estado seguro del watchdog no funcionan. FMT, FLT y DEMP pueden quedar en bajo con sus puentes. Si el módulo trae el pin SCK suelto, va a GND.

## Formato de la señal

- 44,1 kHz, estéreo, palabras de 32 bits en formato I2S (Philips), BCK = 64 × fs.
- La placa es maestra de los dos relojes; no hay MCLK.
- 32 bits es la máxima resolución que acepta el PCM5102A. El audio llega del PC en 16 bits (calidad CD) y se procesa en 32 bits (ver `diseno.md` §11).

## Estado seguro

Si el firmware se cuelga, el watchdog reinicia la placa en 30 ms; durante el reinicio el GPIO 21 queda en alta impedancia y la resistencia de 10 kΩ baja XSMT, así que el DAC se calla sin depender del software (`diseno.md` §9).
