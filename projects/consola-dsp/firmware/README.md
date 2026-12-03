# Firmware

El firmware tiene dos imágenes de Zephyr, una por núcleo, que se compilan juntas con *sysbuild* desde `app_procpu`. Un solo `west flash` graba las dos.

```text
firmware/
├── app_procpu/       # PROCPU: enlace con el PC, filtros, presets, supervisor, consola
├── app_appcpu/       # APPCPU: la ruta dura del audio y el watchdog
├── common/           # lo que comparten las dos imágenes: memoria compartida e IPM
├── boards/           # pines y periféricos de cada núcleo (overlays)
├── conf/             # generador.conf: tono interno de 1 kHz para probar el DAC sin el PC
└── lib/              # biblioteca C portable, sin Zephyr: la probamos en el PC
    ├── config/       #   consola_config.h: TODOS los parámetros (fs, bloque, bandas, tamaños)
    ├── dsp/          #   filtros, preamplificación, rampas, tono de prueba y tres bancos
    ├── eq_coef/      #   fórmulas RBJ → coeficientes Q2.30 y presets de fábrica
    ├── protocolo/    #   COBS, CRC-16, mensajes, créditos y protocolo.md (la especificación)
    └── ringbuf/      #   búfer circular entre núcleos, sin candados
```

## PROCPU (`app_procpu/src`)

| Archivo | Qué hace |
|---|---|
| `enlace.c` | ISR de la UART e hilo `enlace_rx`: recibe, revisa y despacha las tramas. El SILENCIO se atiende primero |
| `enlace_tx.c` | Hilo `enlace_tx`: créditos cada 10 ms y respuestas |
| `coef.c` | Hilo `coef`: guarda los ajustes y publica los bancos de filtros |
| `presets.c` | Guarda y carga los presets del usuario en la flash |
| `bufer.c` | Prepara la memoria compartida y envía los avisos IPM |
| `supervisor.c` | Revisa cada 50 ms que el audio avance |
| `consola.c` | Comandos por USB: `estado`, `generador on\|off`, `colgar`, `hilos` |

## APPCPU (`app_appcpu/src`)

| Archivo | Qué hace |
|---|---|
| `audio.c` | Hilo `audio`: un bloque cada 10 ms (filtros, volumen, I2S) y alimenta el watchdog |
| `seguridad.c` | Watchdog de hardware, ISR del IPM, aviso de vacíos y pines de medición |

Con `CONFIG_APP_HARD_PATH_IRAM` (activada en `prj.conf`) toda la ruta del bloque corre desde la RAM interna. `scripts/comprobar_iram.py` lo verifica en cada compilación.

## Memoria compartida

80 KiB en `0x3fcb1000` (`boards/consola_shm.dtsi`), justo debajo de la imagen del APPCPU. Guarda el búfer de audio (25 bloques), los tres bancos de filtros y las marcas (silencio, estado del audio, contadores). Cada campo tiene un solo escritor. Si una imagen creciera hasta pisarla, el enlazador falla (`common/compartida.ld`).

## Cómo compilar y grabar

```sh
west build -p -b esp32s3_devkitc/esp32s3/procpu firmware/app_procpu --sysbuild -d build/consola
west flash -d build/consola --esp-device /dev/ttyACM0
# Con el tono de prueba:
west build ... -- -Dapp_appcpu_EXTRA_CONF_FILE=$PWD/firmware/conf/generador.conf
```

Los pines están en `docs/hardware.md`.
