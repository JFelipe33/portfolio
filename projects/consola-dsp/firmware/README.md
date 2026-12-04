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
| `enlace_usb.c` | Nuestra clase USB: se presenta como puerto serie CDC ACM (VID `2FE3`, PID `00D5`) y deja tres transferencias de 4 KiB en cola para llegar a 812 kB/s |
| `enlace.c` | Hilo `enlace_rx`: recibe lo que entrega `enlace_usb.c`, revisa y despacha las tramas. El SILENCIO se atiende primero |
| `enlace_tx.c` | Hilo `enlace_tx`: créditos cada 10 ms y respuestas |
| `coef.c` | Hilo `coef`: guarda los ajustes y publica los bancos de filtros |
| `presets.c` | Guarda y carga los presets del usuario en la flash |
| `bufer.c` | Prepara la memoria compartida y envía los avisos IPM |
| `supervisor.c` | Revisa cada 50 ms que el audio avance |
| `consola.c` | Comandos por la UART0 (conector UART, 115200): `estado`, `generador on\|off`, `colgar`, `hilos` |

## APPCPU (`app_appcpu/src`)

| Archivo | Qué hace |
|---|---|
| `audio.c` | Hilo `audio`: un bloque cada 10 ms (filtros, volumen, I2S) y alimenta el watchdog |
| `seguridad.c` | Watchdog de hardware, ISR del IPM, aviso de vacíos y pines de medición |

Con `CONFIG_APP_HARD_PATH_IRAM` (activada en `prj.conf`) toda la ruta del bloque corre desde la RAM interna. `scripts/comprobar_iram.py` lo verifica en cada compilación.

## Memoria compartida

108 KiB en `0x3fcaa000` (`boards/consola_shm.dtsi`), entre la imagen del PROCPU y la del APPCPU. Guarda el búfer de audio (18 bloques de 960 muestras, 180 ms), los tres bancos de filtros y las marcas (silencio, estado del audio, contadores). Cada campo tiene un solo escritor. Si una imagen creciera hasta pisarla, el enlazador falla (`common/compartida.ld`).

## Cómo compilar y grabar

```sh
west build -p -b esp32s3_devkitc/esp32s3/procpu firmware/app_procpu --sysbuild -d build/consola
# Con el tono de prueba:
west build ... -- -Dapp_appcpu_EXTRA_CONF_FILE=$PWD/firmware/conf/generador.conf
```

Se graba por el conector **UART** (CH343), porque mientras corre el firmware el conector USB es el enlace de audio. Desde Windows, sin pasar la placa a WSL:

```powershell
python scripts\grabar.py \\wsl.localhost\Ubuntu\<ruta del proyecto>\build\consola
```

`grabar.py` busca solo el puerto del CH343 y graba las dos imágenes con esptool. Desde WSL también sirve `west flash -d build/consola --esp-device /dev/ttyACM0`, con el CH343 pasado a WSL con `usbipd`.

Las dos imágenes se compilan con `-O2` (`CONFIG_SPEED_OPTIMIZATIONS`): a 96 kHz el bloque de audio bajó de 6,9 ms a 5,6 ms (5,9 ms con la interpolación de los filtros al mover perillas).

Los pines están en `docs/hardware.md`.
