# Aplicación de Windows

La aplicación lee las canciones del usuario, las convierte al formato de la consola y las envía a la placa junto con las órdenes del ecualizador y el volumen. Está hecha en C# con .NET 8 y WPF.

| Proyecto | Qué tiene |
|---|---|
| `ConsolaDsp.Core` | Lo que no depende de Windows: el protocolo (CRC, COBS, mensajes), el enlace (el puerto COM del USB nativo de la placa, créditos, confirmaciones) y la conversión del audio (remuestreo a 96 kHz si hace falta, mezcla a estéreo, limitador suave y *dither* a 24 bits) |
| `ConsolaDsp.App` | La ventana: lista de canciones, reproducción, curva y perillas, volumen y presets. Decodifica los archivos con Media Foundation (NAudio) |
| `ConsolaDsp.Tests` | Pruebas xUnit: vectores dorados, conversión de tonos, curva frente a scipy y la sesión del enlace con un transporte en memoria |
| `ConsolaDsp.Prueba` | Un cliente de consola para probar con la placa, sin ventana (fuera de la solución) |

## Compilar y probar

En WSL: `python scripts/verificar_todo.py --solo dotnet`. La ventana solo se compila en WSL; se abre en Windows.

## Uso en Windows

Windows solo necesita el *.NET 8 Desktop Runtime*. La publicamos desde WSL:

```sh
cd pc_app
dotnet publish ConsolaDsp.App -c Release -r win-x64 --self-contained false \
    -p:EnableWindowsTargeting=true -o "/mnt/c/Users/<usuario>/Desktop/Consola DSP"
```

Luego, en Windows:

1. Conectamos el cable al conector **USB** de la placa y abrimos `ConsolaDsp.exe`. El puerto se selecciona automáticamente (la aplicación busca la placa por su VID `2FE3` y PID `00D5`). Luego pulsamos **Conectar**.
2. Pulsamos **Carpeta…** y elegimos la carpeta de música: todas sus canciones aparecen en la lista. Con **Agregar canciones** añadimos archivos sueltos.
3. Elegimos una canción para iniciar la reproducción. Al terminar continúa la siguiente.
4. Ajustamos el ecualizador con las perillas o arrastrando los puntos de la curva.
5. Pausamos la reproducción antes de guardar un preset del usuario.

La aplicación recuerda sus ajustes en `%APPDATA%\ConsolaDsp\ajustes.json`.

## Probar con la placa sin la ventana

`ConsolaDsp.Prueba` reproduce un WAV en bucle con la misma pila que la aplicación y dice cuántos bloques por segundo envió, cuántos vacíos hubo y si hubo errores. Con `perillas`, además mueve la banda de Medios entre −12 y +12 dB cada 30 ms. Con `auto` busca solo el puerto de la placa:

```sh
dotnet publish ConsolaDsp.Prueba -c Release -r win-x64 --self-contained false -p:EnableWindowsTargeting=true -o <carpeta de Windows>
ConsolaDsp.Prueba.exe auto tono.wav 60 perillas      # en Windows
```
