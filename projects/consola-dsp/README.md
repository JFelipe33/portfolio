# Consola DSP en tiempo real sobre ESP32-S3

Una aplicación de Windows reproduce tu música a través de una ESP32-S3 con Zephyr: la placa aplica un ecualizador de 5 bandas y el volumen, y saca el audio por un DAC PCM5102A. El audio corre solo en uno de los dos núcleos (APPCPU), con un plazo duro de 10 ms por bloque; el otro (PROCPU) maneja el enlace con el PC, los coeficientes y los presets.

| | |
|---|---|
| **Estado** | 🟢 Funciona en placa de punta a punta (2026-12-02) |
| **Contexto** | Proyecto del curso Sistemas de Tiempo Real |
| **Hardware** | ESP32-S3 DevKitC-1 N16R8 · módulo DAC PCM5102A · resistencia de 10 kΩ |
| **Software** | Zephyr RTOS (`bf226c6`, AMP con sysbuild: una imagen por núcleo) · C11 · C# .NET 8 + WPF · Python para pruebas y análisis |

```mermaid
flowchart LR
  PC["Aplicación Windows<br/>lista de canciones · ecualizador · volumen"]
  PRO["PROCPU<br/>enlace UART · coeficientes · presets"]
  APP["APPCPU<br/>5 biquads Q31 + volumen<br/>cada 10 ms"]
  DAC["PCM5102A<br/>32 bits · 44,1 kHz"]
  PC -- "UART 3 Mbaud: audio 16 bits + órdenes" --> PRO
  PRO -- "memoria compartida + IPM" --> APP
  APP -- I2S --> DAC
```

## Qué hace

- Reproduce WAV, MP3, FLAC, AAC/M4A, WMA y OGG de cualquier frecuencia y número de canales. La aplicación los convierte a 16 bits y 44,1 kHz estéreo, con remuestreo sinc, limitador suave de picos y *dither*.
- Muestra una **lista de canciones**: eliges una carpeta de música (con subcarpetas) y/o agregas archivos sueltos. Al terminar una canción sigue la siguiente.
- **Ecualizador de 5 bandas** (graves shelf, 3 de pico con Q ajustable y agudos shelf, ±12 dB), volumen, silencio y 8 presets (4 de fábrica y 4 del usuario, guardados en la flash).
- Todo el procesamiento ocurre en la placa, en punto fijo Q31 de 32 bits. Un cambio se oye en ≤ 30 ms, sin cortes ni saturación.
- **Estado seguro:** si el software del audio se cuelga, un watchdog de hardware reinicia la placa en 30 ms y una resistencia mantiene callado al DAC.

## Estructura

```text
consola-dsp/
├── README.md                 ← estás aquí
├── docs/
│   ├── diseno.md             # arquitectura, requisitos, protocolo, ecualizador, hilos, calidad de audio
│   ├── hardware.md           # piezas, pines y cableado del PCM5102A
│   ├── informe_tecnico.md    # análisis de tiempo (RTA), 41 decisiones (ADR) y evidencia
│   └── historial.md          # cómo se construyó y lo que se encontró en la placa
├── firmware/
│   ├── lib/                  # C11 portable, sin Zephyr (se prueba en el PC)
│   │   ├── config/           #   consola_config.h: TODOS los parámetros (fs, bloque, bandas…)
│   │   ├── dsp/              #   biquads Q31, preamplificación, rampas, tono de prueba
│   │   ├── eq_coef/          #   fórmulas RBJ → coeficientes Q2.30, presets de fábrica
│   │   ├── protocolo/        #   COBS, CRC-16, mensajes, créditos; protocolo.md (especificación)
│   │   └── ringbuf/          #   búfer circular entre núcleos sin candados
│   ├── app_procpu/           # imagen del PROCPU (y sysbuild: compila las dos)
│   ├── app_appcpu/           # imagen del APPCPU: la ruta dura del audio, en IRAM
│   ├── common/               # memoria compartida y mensajes IPM
│   ├── boards/               # overlays de pines por núcleo
│   └── conf/                 # opciones: generador.conf (tono de prueba), float.conf
├── pc_app/                   # aplicación de Windows (C#, .NET 8, WPF) y sus pruebas
├── tests/                    # pruebas de firmware/lib (gcc y ztest), referencias Python, vectores dorados
├── tools/                    # análisis de tiempo de respuesta, simulación de créditos, tonos
└── scripts/                  # verificar_todo.py (todo), comprobar_iram.py, prueba_placa.py
```

## Preparar el entorno (una vez)

El desarrollo es en **WSL2 con Ubuntu** (o Linux); la aplicación se ejecuta en **Windows**.

1. **Zephyr.** Un workspace de Zephyr en la revisión `bf226c622b16` con el SDK 1.0.1 (guía oficial: *Getting Started* de Zephyr):
   ```sh
   west init ~/zephyrproject --mr bf226c622b16 && cd ~/zephyrproject && west update
   west blobs fetch hal_espressif
   pip install -r zephyr/scripts/requirements.txt numpy scipy matplotlib pytest pyyaml
   ```
2. **Este proyecto dentro del workspace** (`west build` necesita estar dentro de él), por ejemplo en `~/zephyrproject/consola-dsp`.
3. **Herramientas del PC:** CMake, Ninja, `gcc-multilib` (para `native_sim`) y el SDK de .NET 8 (`dotnet-install.sh --channel 8.0`). Si falta libicu: `export DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1` (`verificar_todo.py` ya lo pone).
4. **En Windows:** el *.NET 8 Desktop Runtime* para la aplicación, y [`usbipd-win`](https://github.com/dorssel/usbipd-win) para pasar la placa a WSL al grabar.

Las versiones exactas usadas están en [`docs/historial.md`](docs/historial.md), "Entorno detectado".

## Comprobar que todo está bien

```sh
source ~/zephyrproject/.venv/bin/activate
cd ~/zephyrproject/consola-dsp
python scripts/verificar_todo.py               # 5 etapas: gcc, twister, firmware, tools, dotnet (~6 min)
python scripts/verificar_todo.py --solo gcc    # una sola etapa
CMAKE_BUILD_PARALLEL_LEVEL=4 python scripts/verificar_todo.py   # si hay poca memoria
```

Termina con código 0 solo si pasa todo: pruebas de la biblioteca con sanitizadores, ztest en `native_sim`, las variantes de firmware sin advertencias (y la ruta dura en IRAM), el análisis de tiempo y las pruebas de la aplicación. Los registros quedan en `build/verificar/logs/`.

## Armar el hardware

Cablea el PCM5102A según [`docs/hardware.md`](docs/hardware.md): BCK → GPIO 12, LRCK → 13, DIN → 14, XSMT → 21 con 10 kΩ a GND, SCK/FMT/FLT/DEMP a GND. **Abre el puente de soldadura de XSMT del módulo.** Conecta los dos USB de la placa: **UART** (audio) y **USB** (grabar y consola).

## Grabar el firmware

```sh
# En PowerShell de Windows (una vez por sesión): pasar el puerto USB nativo a WSL
usbipd list                          # busca "USB JTAG/serial debug unit"
usbipd attach --wsl --busid <id>

# En WSL
west build -p -b esp32s3_devkitc/esp32s3/procpu firmware/app_procpu --sysbuild -d build/consola
west flash -d build/consola --esp-device /dev/ttyACM0

# En PowerShell: devolver el puerto a Windows
usbipd detach --busid <id>
```

Un `west flash` graba las dos imágenes. La **consola de depuración** está en ese mismo puerto USB (115200): `ayuda`, `estado` (contadores de audio, vacíos, saturaciones, tiempos), `generador on|off` (tono interno, con `conf/generador.conf`), `colgar` (prueba el watchdog), `bandas N`, `hilos`.

## Usar la aplicación

```sh
cd pc_app
dotnet publish ConsolaDsp.App -c Release -r win-x64 --self-contained false \
    -p:EnableWindowsTargeting=true -o "/mnt/c/Users/<usuario>/Desktop/Consola DSP"
```

En Windows abre `ConsolaDsp.exe`, elige el puerto del puente CH343 (el UART) y pulsa **Conectar**. Pulsa **Carpeta…** para elegir tu música, o **Agregar canciones**, y elige una canción. Detalle en [`pc_app/README.md`](pc_app/README.md).

## Resultados en placa

| Qué | Resultado |
| --- | --- |
| Tiempo de cálculo de un bloque (plazo 10 ms) | 2,84 ms (ruta dura en IRAM) |
| Audio por el enlace | 100,4–100,6 bloques/s, 0 vacíos, 0 errores de trama |
| Mover una perilla cada 30 ms durante 20 s | 626 cambios aplicados, 0 vacíos, 0 saturaciones |
| Tono a escala completa con la banda saltando ±12 dB | 0 saturaciones |
| Confirmación de una orden (plazo 100 ms) | ≤ 5,5 ms |
| Latencia del enlace (ida y vuelta) | 6–7 ms |
| Watchdog con el audio colgado | reinicia la placa (`TG0WDT_SYS_RST`) |

Detalle y origen de cada cifra en [`docs/informe_tecnico.md`](docs/informe_tecnico.md) §6.1.

## Cómo continuar

Ideas ordenadas de más a menos útiles, con dónde tocar:

1. **Más calidad que CD.** El DAC ya recibe 32 bits; el límite es la UART (16 bits, 44,1 kHz). Para 24 bits o 48/96 kHz: subir `CONSOLA_UART_BAUDIOS` a 4–5 Mbaud (probar en placa la ISR de recepción a ese ritmo), cambiar `CONSOLA_BYTES_POR_MUESTRA`/`CONSOLA_FS_HZ` en `firmware/lib/config/consola_config.h`, la versión del protocolo (`protocolo.md`) y `pc_app/ConsolaDsp.Core/Config.cs`. Ver `docs/diseno.md` §11.
2. **Captura de la ventana** en `docs/img/app.png` para la documentación.
3. **Pasar los tiempos medidos al modelo** (`tools/tareas.yaml`: `c_max` del audio, `us` de `coef`) y regenerar `tests/salidas/rta.md` con `python tools/rta.py`.
4. **Transmisión de la placa por interrupciones** (`app_procpu/src/enlace_tx.c` usa sondeo): el modelo de tiempos solo cumple con ≤ 185 B por ventana de 10 ms (ADR-38).
5. **Búfer de 500 ms** si con el PC muy cargado aparecen vacíos (`CONSOLA_BUFER_BLOQUES`; cabe en SRAM).

Reglas que conviene respetar al tocar el código:

- Los parámetros viven **solo** en `consola_config.h`; todo lo demás se deriva.
- La ruta dura del APPCPU no usa flash, malloc, double ni divisiones; `comprobar_iram.py` lo vigila.
- Un cambio de protocolo se hace en `protocolo.md`, en C (`lib/protocolo`), en C# (`ConsolaDsp.Core/Protocolo`) y en los vectores dorados (`tests/ref_protocolo/generar_vectores.py`).
- `python scripts/verificar_todo.py` debe terminar en 0 antes de dar algo por hecho.
