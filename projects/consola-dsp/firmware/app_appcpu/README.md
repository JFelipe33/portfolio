# Imagen del APPCPU (ruta dura del audio)

| Elemento | Prioridad | Archivo | Qué hace |
| --- | --- | --- | --- |
| hilo `audio` | 2, cada bloque del I2S | `src/audio.c` | Toma el banco de coeficientes, procesa un bloque y lo entrega al I2S; alimenta el watchdog |
| hilo `avisos` | 5 | `src/seguridad.c` | Envía al PROCPU el aviso IPM de vacío (fuera de la ruta dura) |
| ISR del IPM | interrupción | `src/seguridad.c` | Baja XSMT (GPIO 21) si llegó SILENCIO |
| watchdog `wdt0` | — | `src/seguridad.c` | Reinicio del chip a 30 ms (REQ-05); ISR auxiliar a 15 ms que baja XSMT |

- I2S0 TX maestro, 44,1 kHz, palabras de 32 bits (BCK = 64 × fs), GDMA canal 1; pines 12/13/14 (`docs/hardware.md`).
- La lógica portable está en `lib/dsp`: `dsp_procesar_bloque_n` (0–20 biquads), `generador` (1 kHz a −6 dBFS) y `ciclo` (arranque con medio búfer, vacíos, XSMT tras bloques sanos).
- `CONFIG_APP_HARD_PATH_IRAM` (activada en `prj.conf`) pone la ruta dura en IRAM con `CONSOLA_RUTA_DURA` (`src/ruta_dura.h`, incluido en todas las fuentes de esta imagen); XSMT se escribe por registro (`gpio_ll`).
- Con ella toda la ruta del bloque corre desde IRAM: el código propio, el núcleo de Zephyr (ya en IRAM por el linker del SoC), `i2s_esp32_write` (sus secciones se renombran a `.iram1.*` en la biblioteca del driver) y los callbacks del DMA y del I2S (`IRAM_ATTR`). El watchdog se alimenta por registro (`mwdt_ll`). Quedan en flash, fuera del bloque: `ipm_send` del aviso de vacío, el rearranque del I2S tras un error y la iniciación. `scripts/comprobar_iram.py` lo verifica en cada compilación.
