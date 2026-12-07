# Consola DSP en tiempo real sobre ESP32-S3

El proyecto es una consola de audio: una aplicación de Windows reproduce música a través de una ESP32-S3 con Zephyr, que aplica un ecualizador de 5 bandas y el volumen, y la entrega a un DAC PCM5102A. El audio corre solo en uno de los dos núcleos (APPCPU), con un plazo duro de 10 ms por bloque; el otro (PROCPU) maneja el enlace con el PC, los filtros y los presets.

| | |
|---|---|
| **Estado** | 🟢 Funciona en placa de punta a punta |
| **Contexto** | Proyecto final del curso Sistemas de Tiempo Real |
| **Hardware** | ESP32-S3 DevKitC-1 N16R8 · módulo DAC PCM5102A |
| **Software** | Zephyr RTOS `bf226c6` (AMP, una imagen por núcleo) · C11 · C# .NET 8 + WPF · Python para pruebas y análisis |

```mermaid
flowchart LR
  PC["Aplicación de Windows<br/>canciones · ecualizador · volumen"]
  PRO["PROCPU<br/>enlace · filtros · presets"]
  APP["APPCPU<br/>5 filtros + volumen<br/>cada 10 ms"]
  DAC["PCM5102A"]
  PC -- "USB nativo: audio de 24 bits / 96 kHz + órdenes" --> PRO
  PRO -- "memoria compartida + IPM" --> APP
  APP -- "I2S, 32 bits" --> DAC
```

## Qué hace

- Reproduce WAV, MP3, FLAC, AAC/M4A, WMA y OGG. La aplicación los convierte a 24 bits y 96 kHz (los que ya vienen a 96 kHz pasan sin remuestrear); la placa procesa en 32 bits y el DAC recibe 32 bits a 96 kHz.
- Muestra una lista de canciones: el usuario elige una carpeta de música o agrega archivos sueltos. Al terminar una canción sigue la siguiente.
- Ecualizador de 5 bandas (±12 dB), volumen, silencio y 8 presets (4 de fábrica y 4 del usuario, guardados en la placa).
- Si el software del audio deja de responder, el DAC silencia su salida al perder el reloj y el watchdog de hardware, configurado a 30 ms, reinicia la placa.

## Estructura del proyecto

```text
consola-dsp/
├── docs/
│   ├── RET_final.md      # el entregable del curso, con las medidas y capturas del Analog Discovery 2
│   ├── diseno.md         # cómo funciona y por qué
│   ├── hardware.md       # conexiones y pines
│   └── historial.md      # proceso de construcción y hallazgos en la placa
├── firmware/             # las dos imágenes de Zephyr y la biblioteca portable (ver su README)
├── pc_app/               # la aplicación de Windows y sus pruebas (ver su README)
├── tests/                # pruebas de la biblioteca en el PC, referencias en Python, vectores dorados
├── tools/                # análisis de tiempo de respuesta (RTA), simulación de créditos, tonos de prueba
└── scripts/              # verificar_todo.py, comprobar_iram.py, grabar.py, prueba_placa.py
```

## Preparar el entorno (una vez)

El desarrollo se realiza en **WSL2 con Ubuntu**; la aplicación se ejecuta en **Windows**.

1. Un workspace de Zephyr en la revisión `bf226c622b16` con el Zephyr SDK 1.0.1 (cadena `xtensa-espressif_esp32s3_zephyr-elf`):
   ```sh
   west init ~/zephyrproject --mr bf226c622b16 && cd ~/zephyrproject && west update
   west blobs fetch hal_espressif
   pip install -r zephyr/scripts/requirements.txt numpy scipy matplotlib pytest pyyaml
   ```
2. Este proyecto **dentro del workspace** (`west build` lo necesita), por ejemplo en `~/zephyrproject/consola-dsp`.
3. En WSL: CMake, Ninja, `gcc-multilib` y el SDK de .NET 8 (`dotnet-install.sh --channel 8.0`). Si falta libicu, se debe exportar `DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1` (`verificar_todo.py` ya lo hace).
4. En Windows: el *.NET 8 Desktop Runtime* y Python con `esptool` y `pyserial` (`pip install esptool pyserial`) para grabar la placa.

## Verificación

```sh
source ~/zephyrproject/.venv/bin/activate
cd ~/zephyrproject/consola-dsp
python scripts/verificar_todo.py            # 5 etapas: gcc, twister, firmware, tools, dotnet (~6 min)
python scripts/verificar_todo.py --solo gcc
```

Solo termina en 0 si todo pasa. Los registros quedan en `build/verificar/logs/`.

## Armar, grabar y usar

1. **Cablear el DAC** según `docs/hardware.md`: BCK → GPIO 12, LCK → 13, DIN → 14, 3V3 y GND; SCK, FMT, FLT y DEMP a GND.
2. **Conectar los dos USB** de la placa: USB (audio) y UART (grabar y consola).
3. **Grabar el firmware:**
   ```sh
   # WSL: compila las dos imágenes
   west build -p -b esp32s3_devkitc/esp32s3/procpu firmware/app_procpu --sysbuild -d build/consola
   ```
   ```powershell
   # PowerShell (Windows): graba por el conector UART; busca solo el puerto del CH343
   python \\wsl.localhost\Ubuntu\<ruta del proyecto>\scripts\grabar.py \\wsl.localhost\Ubuntu\<ruta del proyecto>\build\consola
   ```
   Se graba por el UART porque, mientras corre el firmware, el conector USB es el enlace de audio y ya no el USB Serial/JTAG de fábrica.
4. **Publicar la aplicación** y abrirla en Windows:
   ```sh
   cd pc_app
   dotnet publish ConsolaDsp.App -c Release -r win-x64 --self-contained false \
       -p:EnableWindowsTargeting=true -o "/mnt/c/Users/<usuario>/Desktop/Consola DSP"
   ```
   Al abrir `ConsolaDsp.exe`, el puerto de la placa se selecciona automáticamente por su identificador USB. Después se pulsa **Conectar**, se elige la carpeta de música con **Carpeta…** y se selecciona una canción.

La **consola de depuración** está en el puerto del CH343, el conector UART (115200): `estado`, `colgar` (prueba el watchdog), `hilos` y `generador on|off` (con `firmware/conf/generador.conf`).

## Resultados en placa

| Qué | Resultado |
|---|---|
| Tiempo de cálculo de un bloque de 960 muestras a 96 kHz (plazo 10 ms) | 5,709 ms (máximo en 60 s con el Analog Discovery 2, moviendo perillas) |
| Capacidad del enlace USB con la clase propia | 812 kB/s (el audio usa 579 kB/s, el 71 %) |
| FLAC de 24 bits / 96 kHz durante 25 s | 2502 bloques, 0 vacíos, 0 saturaciones, 0 errores de trama, 0 bytes perdidos |
| CPU del PROCPU con audio | 88 % libre; `enlace_rx` usa el 7,7 % |
| `prueba_placa.py`, 30 s de tono regulado por créditos | 100,2 bloques/s, 0 alarmas, 0 errores de trama |
| Confirmación de 25 órdenes (plazo 100 ms) | ≤ 19,3 ms; la fuera de rango se rechaza |
| Guardar un preset con audio | responde OCUPADO (no borra la flash mientras suena) |
| Tono a −0,01 dBFS con la banda de medios saltando ±12 dB cada 30 ms, 60 s | 99,8 bloques/s, 1834 cambios, 0 vacíos, 0 saturaciones; `coef` tarda como mucho 1,58 ms |
| Audio colgado (`colgar`) | el watchdog reinicia la placa |

Las medidas con el Analog Discovery 2 están en `docs/RET_final.md`.

## Cómo continuar

1. **Si cambia el tiempo de alguna tarea,** se mide de nuevo con los pines de `docs/hardware.md`, se actualiza `c_us` en `tools/tareas.yaml` y se corre `python tools/rta.py`.
2. **Más de 96 kHz no se puede con esta placa:** 192 kHz pedirían 1,16 MB/s (el USB de velocidad completa da 812 kB/s) y más de 11 ms de cálculo por bloque de 10 ms. Los detalles están en `docs/diseno.md` §10.

Reglas que conviene respetar:

- Los parámetros viven **solo** en `firmware/lib/config/consola_config.h`; todo lo demás se deriva.
- La ruta dura del APPCPU no usa flash, malloc, double ni divisiones; `comprobar_iram.py` lo vigila.
- Un cambio de protocolo se hace en `protocolo.md`, en C (`firmware/lib/protocolo`), en C# (`ConsolaDsp.Core/Protocolo`) y en los vectores dorados (`tests/ref_protocolo/generar_vectores.py`).
- `python scripts/verificar_todo.py` debe terminar en 0 antes de dar algo por hecho.
