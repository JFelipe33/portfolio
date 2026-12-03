# Aplicación de Windows

Solución .NET 8 `ConsolaDsp.sln`:

| Proyecto | Destino | Qué tiene |
| --- | --- | --- |
| `ConsolaDsp.Core` | `net8.0` | `Protocolo/` (CRC, COBS, 12 mensajes, decodificador por flujo), `Enlace/` (`ITransporte`, puerto serie a 4 Mbaud sin DTR/RTS, sesión con créditos, ACK y 50 cambios/s), `Audio/` (lector WAV, remuestreador sinc-Kaiser a 44,1 kHz, mezcla a estéreo, limitador suave sobre −1 dBFS, dither TPDF a 24 bits, bloques de 441), `Ecualizador/` (curva RBJ, límites, volumen) |
| `ConsolaDsp.App` | `net8.0-windows` | Ventana WPF (propuesta B), MVVM: lista de canciones (carpeta de música + agregadas), reproducción, curva y perillas, volumen y presets; decodificador Media Foundation vía NAudio; ajustes en `%APPDATA%\ConsolaDsp\ajustes.json` |
| `ConsolaDsp.Prueba` | `net8.0` | Cliente de consola para probar con la placa (fuera de la solución) |
| `ConsolaDsp.Tests` | `net8.0` | xUnit: vectores dorados de `tests/vectores/`, tonos de `tests/salidas/tonos/`, curva contra scipy, sesión con transporte en memoria |

## Compilar y probar en WSL

```text
python scripts/verificar_todo.py --solo dotnet
```

Equivale a `dotnet build ConsolaDsp.sln -p:EnableWindowsTargeting=true` y `dotnet test`. La App solo se compila en WSL; no se puede abrir allí.

Si faltan los tonos: `python tools/tonos.py`. Si cambia `tests/ref/eq_ref.py`: `python tests/ref/generar_curva.py`.

## Ejecutar en Windows

Windows solo necesita el **runtime** de .NET 8 (Desktop Runtime). Se publica desde WSL y se ejecuta en Windows:

```sh
cd pc_app
dotnet publish ConsolaDsp.App -c Release -r win-x64 --self-contained false \
    -p:EnableWindowsTargeting=true -o "/mnt/c/Users/<usuario>/Desktop/Consola DSP"
```

Después, doble clic en `ConsolaDsp.exe`. Uso:

1. Elige el puerto del **UART** de la placa (el del puente CH343, por ejemplo `COM12`) y pulsa **Conectar**. El otro puerto (USB Serial/JTAG) es la consola de depuración.
2. Pulsa **Carpeta…** y elige tu carpeta de música: todas sus canciones (MP3, WAV, FLAC, M4A, AAC, WMA, OGG, también en subcarpetas) aparecen en la lista. Con **Agregar canciones** sumas archivos sueltos (puedes elegir varios a la vez).
3. Elige una canción de la lista: empieza a sonar. Al terminar sigue la siguiente; ⏮ y ⏭ saltan.
4. Ecualiza con las perillas o arrastrando los puntos de la curva; el volumen y Silenciar están a la derecha.
5. Para guardar un preset del usuario, pausa la reproducción (escribir la flash con el audio sonando lo cortaría).

## Prueba con la placa sin interfaz

`ConsolaDsp.Prueba` reproduce un WAV en bucle por el puerto con `ConsolaDsp.Core` (la misma pila que la aplicación) y mide bloques/s, vacíos, latencia, órdenes y errores. Con el argumento `perillas`, mueve la banda de Medios entre −12 y +12 dB cada 30 ms mientras suena.

```sh
dotnet publish ConsolaDsp.Prueba -c Release -r win-x64 --self-contained false -p:EnableWindowsTargeting=true -o <carpeta de Windows>
# en Windows:
dotnet ConsolaDsp.Prueba.dll COM12 tono.wav 20 perillas
```
