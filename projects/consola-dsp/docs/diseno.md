# Diseño de la Consola DSP

En este documento explicamos cómo funciona la consola y por qué la hicimos así. Las conexiones están en `hardware.md` y la evidencia de tiempo, con las medidas, en `RET_final.md`.

## 1. Qué hace

La consola reproduce música desde un computador con Windows y la procesa en una ESP32-S3 con Zephyr: le aplica un ecualizador de 5 bandas y el volumen, y la saca por un DAC PCM5102A. El computador solo envía el audio y las órdenes; todo el procesamiento ocurre en la placa.

El reto de tiempo real es este: cada 10 ms la placa debe entregar al DAC un bloque de 441 muestras estéreo (44,1 kHz). Si se atrasa una sola vez, el DAC se queda sin datos y se oye un corte.

## 2. Arquitectura

Le dimos a cada núcleo un solo trabajo. El **APPCPU** hace el audio y nada más; el **PROCPU** hace todo lo que puede esperar. Se comunican por una región de memoria compartida y por avisos IPM, que funcionan como un timbre: el dato siempre está en la memoria compartida.

```mermaid
flowchart TB
  PC["Computador · aplicación de Windows<br/>lee la canción y la convierte a 24 bits / 44,1 kHz"]
  subgraph S3["ESP32-S3 · Zephyr, un programa por núcleo"]
    PRO["PROCPU<br/>recibe el audio y las órdenes · calcula los filtros<br/>guarda los presets · consola de depuración"]
    SHM[("Memoria compartida (80 KiB)<br/>búfer de 250 ms · 3 bancos de filtros · marcas")]
    APP["APPCPU (ruta dura, en RAM interna)<br/>cada 10 ms: búfer → 5 filtros → volumen → I2S"]
    WDT["Watchdog de hardware<br/>reinicia a los 30 ms"]
  end
  DAC["DAC PCM5102A → parlante"]
  PC <-->|"UART 4 Mbaud: audio y órdenes ↓ · créditos y confirmaciones ↑"| PRO
  PRO -->|escribe| SHM -->|lee| APP
  PRO -. IPM .-> APP
  APP -->|I2S, 32 bits| DAC
  APP -->|"lo alimenta tras cada bloque a tiempo"| WDT
```

## 3. Decisiones principales

| Decisión | Qué descartamos | Por qué |
|---|---|---|
| El audio solo en el APPCPU; lo demás en el PROCPU (dos imágenes de Zephyr, AMP) | Todo en un núcleo | En el laboratorio, un lazo periódico que compartía núcleo con carga tuvo 10,5 µs de jitter; solo en un núcleo y en RAM, 0,25 µs |
| Código del audio en IRAM y datos en SRAM interna | Ejecutar desde la flash o usar PSRAM | Los dos núcleos comparten la caché de la flash, y escribir un preset la detiene. En RAM interna el audio no se entera |
| Procesamiento en punto fijo Q31 con acumulador de 64 bits | Float | Q31 da 96 dB de SNR en el peor caso (graves a 20 Hz y +12 dB); float32 daba 56 dB |
| UART a 4 Mbaud | USB nativo de la ESP32-S3 | El driver USB de Zephyr llega a unos 60 KiB/s; la UART a 4 Mbaud, a 400 kB/s. En placa, 5 Mbaud no funciona con el driver del CH343 en Windows |
| Ecualizador y volumen en la placa | Procesar en el PC | El búfer guarda 250 ms; si procesara el PC, cada cambio se oiría con ese retraso |
| Lógica en una biblioteca C portable (`firmware/lib`) | Lógica dentro de los hilos de Zephyr | La probamos en el PC con sanitizadores y el firmware queda como adaptadores delgados |
| Sin candados entre núcleos | Una cola con candado | Sin candados entre núcleos no hay inversión de prioridad entre ellos |
| Control de flujo por créditos que envía la placa | Que el PC envíe a su ritmo | Manda el reloj del I2S de la placa: el PC nunca se adelanta ni se atrasa |
| Recepción de la UART por interrupciones | Por DMA | En placa, la recepción por DMA del driver perdía datos con la línea llena |
| Estado seguro por el watchdog de hardware | Solo por software | El silencio se alcanza aunque el software esté colgado |

## 4. Requisitos de tiempo

| ID | Requisito | Tipo |
|---|---|---|
| REQ-01 | Mientras el audio esté activo, cada bloque de 441 muestras se procesa y entrega al I2S en ≤ 10 ms. | Duro |
| REQ-02 | Un cambio de ecualizador o volumen se oye en ≤ 30 ms. | Firme |
| REQ-03 | Ningún bloque mezcla filtros viejos y nuevos. | Firme |
| REQ-04 | Después de la orden SILENCIO, el bloque que baja el volumen a cero empieza en ≤ 15 ms. | Firme |
| REQ-05 | Si el audio deja de alimentar el watchdog durante 30 ms, el hardware lleva la salida al silencio sin depender del software. | Duro |
| REQ-06 | El búfer de recepción de la UART (8192 B) nunca se desborda: se vacía en ≤ 20 ms. | Firme |
| REQ-07 | Mientras se reproduce, el búfer de audio no se vacía (0 vacíos en 10 min). | Blando |
| REQ-08 | Si el audio deja de llegar, la salida baja a silencio en un bloque, sin ruido. | Firme |
| REQ-09 | La aplicación recibe la confirmación de cada orden en ≤ 100 ms. | Blando |

El audio es duro porque un solo corte es una falla que se oye y no se puede corregir después.

## 5. El audio desde la aplicación

1. La aplicación abre cualquier archivo que Windows sepa decodificar (WAV, MP3, FLAC, AAC, WMA, OGG) y lo convierte al formato de la consola: estéreo, 44,1 kHz y 24 bits. Para eso remuestrea con un filtro sinc, mezcla a estéreo, suaviza los picos que pasan de −1 dBFS y agrega *dither*.
2. Envía el audio en tramas de un bloque: 2646 bytes (441 × 2 canales × 3 bytes). Cada trama lleva tipo, número de secuencia, longitud y CRC-16, y va delimitada con COBS. Las órdenes viajan por el mismo enlace.
3. En la placa, una interrupción vacía la FIFO de la UART en un búfer circular de 8192 B. El hilo `enlace_rx` revisa cada trama y copia el audio, tal como llega, al búfer de 250 ms (25 bloques) de la memoria compartida.
4. El APPCPU toma un bloque cada 10 ms, lo procesa y lo entrega al DAC.

**Créditos.** Cada 10 ms la placa le dice al PC hasta dónde puede enviar: los bytes consumidos más la capacidad del búfer. El PC nunca pasa ese límite, aunque se pierda una trama o un crédito. La reproducción empieza con el búfer a la mitad (13 bloques, 130 ms).

**Si el búfer se vacía**, el APPCPU igual cumple su plazo: entrega un bloque que baja suavemente a silencio, cuenta el vacío y sigue.

El detalle byte a byte del enlace está en `firmware/lib/protocolo/protocolo.md`.

## 6. El ecualizador y el volumen

El PROCPU calcula los coeficientes, que usan senos, cosenos y potencias, y el APPCPU solo los usa. Por cada bloque, el APPCPU:

1. Toma 441 muestras estéreo del búfer, o silencio si está vacío.
2. Las pasa de 24 bits a Q31.
3. Aplica la **preamplificación automática**: atenúa la entrada lo justo para que ningún filtro sature, más un margen fijo de 3 dB. El margen también evita que el nivel salte al pasar de plano a ecualizado y deja la salida al 100 % en −3 dBFS.
4. Pasa la señal por 5 filtros biquad en serie, con estado propio por canal.
5. Aplica el volumen con una rampa dentro del bloque, para que no haya saltos.
6. Entrega palabras de 32 bits al I2S, la máxima resolución que acepta el PCM5102A.

| Banda | Tipo | Frecuencia por defecto | Rango | Ganancia | Q |
|---|---|---|---|---|---|
| Graves | Shelf | 80 Hz | 20–500 Hz | ±12 dB en pasos de 0,5 dB | 0,707 fija |
| Medios-graves | Pico | 250 Hz | 50 Hz–2 kHz | ±12 dB | 0,5–4 |
| Medios | Pico | 1 kHz | 200 Hz–8 kHz | ±12 dB | 0,5–4 |
| Medios-agudos | Pico | 4 kHz | 1–16 kHz | ±12 dB | 0,5–4 |
| Agudos | Shelf | 10 kHz | 2–20 kHz | ±12 dB | 0,707 fija |

Cada banda es un biquad en forma directa I con las fórmulas del *Audio EQ Cookbook* de Robert Bristow-Johnson. Las muestras van en Q31 y los coeficientes en Q2.30.

**Cómo llega un cambio al audio.** `coef` escribe los coeficientes nuevos en uno de tres bancos: nunca en el activo ni en el que el APPCPU dijo estar usando. Luego publica el índice en una sola escritura atómica. El APPCPU lee el índice solo al empezar cada bloque, así que ningún bloque mezcla filtros (REQ-03). Cuando la preamplificación debe bajar, baja en la misma muestra en que entran los filtros nuevos; cuando sube, lo hace con una rampa.

**Volumen y silencio.** El volumen va de 0 a 100 % (de −60 a 0 dB). Con la orden SILENCIO, el PROCPU pone una marca en la memoria compartida y el APPCPU, al empezar el bloque siguiente, baja el volumen a cero con la rampa de ese bloque.

**Presets.** Hay 4 de fábrica (Plano, Voz, Graves+, Brillante) y 4 del usuario, guardados en la flash. Solo se guardan con el audio detenido, porque escribir la flash detiene la caché que comparten los núcleos.

## 7. Hilos

En Zephyr, un número menor es más prioridad.

| Hilo | Núcleo | Prioridad | Se activa | Qué hace |
|---|---|---|---|---|
| `audio` | APPCPU | 2 | Cada 10 ms, cuando el I2S libera un bloque | Procesa el bloque, lo entrega y alimenta el watchdog |
| `avisos` | APPCPU | 5 | Tras un vacío | Avisa al PROCPU (fuera de la ruta dura) |
| ISR del IPM | APPCPU | interrupción | Aviso del PROCPU | Timbre: el dato está en la memoria compartida |
| ISR de la UART | PROCPU | interrupción | Cada 64 B recibidos | Pasa los bytes de la FIFO al búfer de recepción |
| `enlace_rx` | PROCPU | 2 | Cuando hay bytes | Revisa tramas, copia el audio y atiende las órdenes (el SILENCIO primero) |
| `coef` | PROCPU | 4 | Con cada cambio (los seguidos se juntan) | Calcula y publica un banco de filtros |
| `enlace_tx` | PROCPU | 5 | Cada 10 ms y con cada respuesta | Envía créditos y confirmaciones |
| `supervisor` | PROCPU | 6 | Cada 50 ms | Revisa que el audio avance |
| `presets_wq` | PROCPU | 7 | Al guardar o cargar un preset | Lee y escribe la flash |
| `consola` | PROCPU | 9 | Cada 5 ms | Comandos de depuración por USB |

## 8. La aplicación de Windows

Es una sola ventana (C#, .NET 8, WPF):

| Zona | Contenido |
|---|---|
| Barra superior | Agregar canciones, nombre de la canción, Anterior · Reproducir/Pausa · Detener · Siguiente, barra de progreso, puerto y estado de la conexión |
| Izquierda | Lista de canciones: las de una carpeta de música (con subcarpetas) y las agregadas a mano. Al elegir una suena, y al terminar sigue la siguiente |
| Centro | Curva del ecualizador con 5 puntos que se arrastran y una perilla por banda |
| Derecha | Volumen, Silenciar y presets |

La aplicación recuerda el puerto, el volumen, el preset, la carpeta de música y las canciones agregadas.

## 9. Estado seguro

El estado seguro es el silencio, y lo alcanzamos por tres caminos:

- **El audio se cuelga:** solo el hilo de audio alimenta el watchdog de hardware, y solo después de entregar un bloque a tiempo. Si pasan 30 ms sin alimentarlo, el hardware reinicia el chip. En el reinicio el I2S deja de dar reloj y el PCM5102A, al perder el reloj, silencia su salida por sí mismo.
- **El audio deja de llegar:** el búfer se vacía y el APPCPU entrega bloques que bajan a silencio con una rampa (REQ-08).
- **El usuario pide silencio:** el volumen baja a cero en el bloque siguiente (REQ-04).

## 10. Calidad de audio

| Tramo | Formato |
|---|---|
| Archivo → aplicación | Lo que traiga; Windows lo decodifica en float |
| Aplicación → placa | PCM de 24 bits, 44,1 kHz, estéreo (67 % de la UART a 4 Mbaud) |
| Procesamiento | Q31 (32 bits) con acumulador de 64 bits |
| Placa → DAC | Palabras de 32 bits, la máxima resolución del PCM5102A |

Elegimos 44,1 kHz porque casi toda la música está grabada así: llega al DAC muestra por muestra, sin remuestrear. A 4 Mbaud cabrían 24 bits a 48 kHz; 96 kHz no cabe. Para cambiar la frecuencia hay que tocar `CONSOLA_FS_HZ` y `CONSOLA_MUESTRAS_POR_BLOQUE` (`firmware/lib/config/consola_config.h`), `Config.cs` de la aplicación y `tests/ref_protocolo/protocolo_ref.py`, regenerar los vectores dorados y subir la versión del protocolo.
