# Diseño de la Consola DSP

Este documento explica cómo funciona la consola y las razones de su diseño. Las conexiones están en `hardware.md` y la evidencia de tiempo, con las medidas, en `RET_final.md`.

## 1. Qué hace

La consola reproduce música desde un computador con Windows y la procesa en una ESP32-S3 con Zephyr: le aplica un ecualizador de 5 bandas y el volumen, y la saca por un DAC PCM5102A. El computador solo envía el audio y las órdenes; todo el procesamiento ocurre en la placa.

El reto de tiempo real es este: cada 10 ms la placa debe entregar al DAC un bloque de 960 muestras estéreo (96 kHz, 24 bits). Si se atrasa una sola vez, el DAC se queda sin datos y se oye un corte.

## 2. Arquitectura

Cada núcleo tiene una función definida. El **APPCPU** se dedica exclusivamente al audio; el **PROCPU** atiende las tareas que admiten espera. Se comunican por una región de memoria compartida y por avisos IPM, que funcionan como un timbre: el dato siempre está en la memoria compartida.

```mermaid
flowchart TB
  PC["Computador · aplicación de Windows<br/>lee la canción y la convierte a 24 bits / 96 kHz"]
  subgraph S3["ESP32-S3 · Zephyr, un programa por núcleo"]
    PRO["PROCPU<br/>recibe el audio y las órdenes · calcula los filtros<br/>guarda los presets · consola de depuración"]
    SHM[("Memoria compartida (108 KiB)<br/>búfer de 180 ms · 3 bancos de filtros · marcas")]
    APP["APPCPU (ruta dura, en RAM interna)<br/>cada 10 ms: búfer → 5 filtros → volumen → I2S"]
    WDT["Watchdog de hardware<br/>reinicia a los 30 ms"]
  end
  DAC["DAC PCM5102A → parlante"]
  PC <-->|"USB nativo: audio y órdenes ↓ · créditos y confirmaciones ↑"| PRO
  PRO -->|escribe| SHM -->|lee| APP
  PRO -. IPM .-> APP
  APP -->|I2S, 32 bits| DAC
  APP -->|"lo alimenta tras cada bloque a tiempo"| WDT
```

## 3. Decisiones principales

| Decisión | Alternativa descartada | Por qué |
|---|---|---|
| El audio solo en el APPCPU; lo demás en el PROCPU (dos imágenes de Zephyr, AMP) | Todo en un núcleo | En el laboratorio, un lazo periódico que compartía núcleo con carga tuvo 10,5 µs de jitter; solo en un núcleo y en RAM, 0,25 µs |
| Código del audio en IRAM y datos en SRAM interna | Ejecutar desde la flash o usar PSRAM | Los dos núcleos comparten la caché de la flash, y escribir un preset la detiene. En RAM interna el audio no se entera |
| Procesamiento en punto fijo Q31 con acumulador de 64 bits | Float | Q31 pasa de 90 dB de SNR en el peor caso (graves a 20 Hz y +12 dB); float32 daba 56 dB ya a 44,1 kHz |
| Pasar de los coeficientes viejos a los nuevos dentro del bloque, en 60 pasos | Cambiarlos de inmediato al empezar el bloque; un paso por muestra | Con el cambio inmediato, arrastrar una perilla producía un escalón cada 10 ms que se percibía como ruido (bandas laterales a 100 Hz de −38 dBc con un tono); con los pasos quedan en −57 dBc o menos. Un paso por muestra daba lo mismo pero subía el bloque de 5,6 a 7,9 ms; con 60 pasos, a 5,9 ms |
| Realimentación del error de redondeo (2.º orden) en cada biquad | Redondear sin más | A 96 kHz un filtro de graves en 20 Hz tiene los polos tan cerca de 1 que el ruido de redondeo bajaba la SNR a 86 dB; con la realimentación vuelve a pasar de 90 dB |
| Enlace por el USB nativo con una clase USB propia | UART a 4 Mbaud por el CH343; la clase CDC ACM de Zephyr | La UART llega a 400 kB/s (5 Mbaud falla con el driver del CH343 en Windows) y 96 kHz con 24 bits piden 580 kB/s. La clase CDC ACM de Zephyr deja un solo paquete de 64 B en cola y en la placa dio 383 kB/s. La clase propia deja tres transferencias de 4 KiB en cola y dio 812 kB/s |
| Ecualizador y volumen en la placa | Procesar en el PC | El búfer guarda 180 ms; si procesara el PC, cada cambio se oiría con ese retraso |
| Lógica en una biblioteca C portable (`firmware/lib`) | Lógica dentro de los hilos de Zephyr | Se prueba en el PC con sanitizadores y el firmware queda como adaptadores delgados |
| Sin candados entre núcleos | Una cola con candado | Sin candados entre núcleos no hay inversión de prioridad entre ellos |
| Control de flujo por créditos que envía la placa | Que el PC envíe a su ritmo | Manda el reloj del I2S de la placa: el PC nunca se adelanta ni se atrasa |
| Decodificar COBS por tramos (`memchr`/`memcpy`) y el CRC con tabla | Byte a byte | A 580 kB/s, byte a byte `enlace_rx` usaba el 18 % del PROCPU; así usa el 7,7 % (medido con el comando `hilos`) |
| Estado seguro por el watchdog de hardware | Solo por software | El silencio se alcanza aunque el software esté colgado |

## 4. Requisitos de tiempo

| ID | Requisito | Tipo |
|---|---|---|
| REQ-01 | Mientras el audio esté activo, cada bloque de 960 muestras se procesa y entrega al I2S en ≤ 10 ms. | Duro |
| REQ-02 | Un cambio de ecualizador o volumen se oye en ≤ 30 ms. | Firme |
| REQ-03 | Ningún bloque usa filtros de un banco a medio escribir. | Firme |
| REQ-04 | Después de la orden SILENCIO, el bloque que baja el volumen a cero empieza en ≤ 15 ms. | Firme |
| REQ-05 | Si el audio deja de alimentar el watchdog durante 30 ms, el hardware lleva la salida al silencio sin depender del software. | Duro |
| REQ-06 | El búfer de recepción del enlace (16 KiB) nunca se desborda: se vacía en ≤ 20 ms. | Firme |
| REQ-07 | Mientras se reproduce, el búfer de audio no se vacía (0 vacíos). | Blando |
| REQ-08 | Si el audio deja de llegar, la salida baja a silencio en un bloque, sin ruido. | Firme |
| REQ-09 | La aplicación recibe la confirmación de cada orden en ≤ 100 ms. | Blando |

El audio es duro porque un solo corte es una falla que se oye y no se puede corregir después.

## 5. El audio desde la aplicación

1. La aplicación abre cualquier archivo que Windows sepa decodificar (WAV, MP3, FLAC, AAC, WMA, OGG) y lo convierte al formato de la consola: estéreo, 96 kHz y 24 bits. Si el archivo ya viene a 96 kHz no lo remuestrea; si no, usa un filtro sinc. Además mezcla a estéreo, suaviza los picos que pasan de −1 dBFS y agrega *dither*.
2. Envía el audio en tramas de un bloque: 5760 bytes (960 × 2 canales × 3 bytes). Cada trama lleva tipo, número de secuencia, longitud y CRC-16, y va delimitada con COBS. Las órdenes viajan por el mismo enlace, el USB nativo de la placa, que Windows ve como un puerto COM.
3. En la placa, la pila USB entrega cada transferencia recibida (hasta 4 KiB) a la clase USB del proyecto, que la copia en un búfer circular de 16 KiB. El hilo `enlace_rx` revisa cada trama y copia el audio, tal como llega, al búfer de 180 ms (18 bloques) de la memoria compartida.
4. El APPCPU toma un bloque cada 10 ms, lo procesa y lo entrega al DAC.

**Créditos.** Cada 10 ms la placa le dice al PC hasta dónde puede enviar: los bytes consumidos más la capacidad del búfer. El PC nunca pasa ese límite, aunque se pierda una trama o un crédito. La reproducción empieza con el búfer a la mitad (9 bloques, 90 ms).

**Si el búfer se vacía**, el APPCPU igual cumple su plazo: entrega un bloque que baja suavemente a silencio, cuenta el vacío y sigue.

El detalle byte a byte del enlace está en `firmware/lib/protocolo/protocolo.md`.

## 6. El ecualizador y el volumen

El PROCPU calcula los coeficientes, que usan senos, cosenos y potencias, y el APPCPU solo los usa. Por cada bloque, el APPCPU:

1. Toma 960 muestras estéreo del búfer, o silencio si está vacío.
2. Las pasa de 24 bits a Q31.
3. Aplica la **preamplificación automática**: atenúa la entrada lo justo para que ningún filtro sature, más un margen fijo de 3 dB. El margen también evita que el nivel salte al pasar de plano a ecualizado y deja la salida al 100 % en −3 dBFS.
4. Pasa la señal por 5 filtros biquad en serie, con estado propio por canal y realimentación del error de redondeo. Si los filtros cambiaron, va de los viejos a los nuevos a lo largo del bloque.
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

**Cómo llega un cambio al audio.** `coef` escribe los coeficientes nuevos en uno de tres bancos: nunca en el activo ni en el que el APPCPU dijo estar usando. Luego publica el índice en una sola escritura atómica. El APPCPU lee el índice solo al empezar cada bloque, así que ningún bloque usa un banco a medio escribir (REQ-03). En el bloque en que llega un banco nuevo, el APPCPU no cambia los filtros de inmediato: pasa de los coeficientes viejos a los nuevos en línea recta, en 60 pasos de 16 muestras, y la preamplificación acompaña con una rampa en el mismo bloque. Así, arrastrar una perilla no deja un escalón cada 10 ms.

**Volumen y silencio.** El volumen va de 0 a 100 % (de −60 a 0 dB). Con la orden SILENCIO, el PROCPU pone una marca en la memoria compartida y el APPCPU, al empezar el bloque siguiente, baja el volumen a cero con la rampa de ese bloque.

**Presets.** Hay 4 de fábrica (Plano, Voz, Graves+, Brillante) y 4 del usuario, guardados en la flash. Solo se guardan con el audio detenido, porque escribir la flash detiene la caché que comparten los núcleos.

## 7. Hilos

En Zephyr, un número menor es más prioridad.

| Hilo | Núcleo | Prioridad | Se activa | Qué hace |
|---|---|---|---|---|
| `audio` | APPCPU | 2 | Cada 10 ms, cuando el I2S libera un bloque | Procesa el bloque, lo entrega y alimenta el watchdog |
| `avisos` | APPCPU | 5 | Tras un vacío | Avisa al PROCPU (fuera de la ruta dura) |
| ISR del IPM | APPCPU | interrupción | Aviso del PROCPU | Timbre: el dato está en la memoria compartida |
| ISR e hilos de la pila USB | PROCPU | interrupción y cooperativos (−8) | Cada transferencia USB (hasta 4 KiB) | Pasan los bytes recibidos al búfer de recepción |
| `enlace_rx` | PROCPU | 2 | Cuando hay bytes | Revisa tramas, copia el audio y atiende las órdenes (el SILENCIO primero) |
| `coef` | PROCPU | 4 | Con cada cambio (los seguidos se juntan) | Calcula y publica un banco de filtros |
| `enlace_tx` | PROCPU | 5 | Cada 10 ms y con cada respuesta | Envía créditos y confirmaciones |
| `supervisor` | PROCPU | 6 | Cada 50 ms | Revisa que el audio avance |
| `presets_wq` | PROCPU | 7 | Al guardar o cargar un preset | Lee y escribe la flash |
| `consola` | PROCPU | 9 | Cada 5 ms | Comandos de depuración por la UART0 (conector UART) |

## 8. La aplicación de Windows

Es una sola ventana (C#, .NET 8, WPF):

| Zona | Contenido |
|---|---|
| Barra superior | Agregar canciones, nombre de la canción, Anterior · Reproducir/Pausa · Detener · Siguiente, barra de progreso, puerto y estado de la conexión |
| Izquierda | Lista de canciones: las de una carpeta de música (con subcarpetas) y las agregadas a mano. Al elegir una suena, y al terminar sigue la siguiente |
| Centro | Curva del ecualizador con 5 puntos que se arrastran y una perilla por banda |
| Derecha | Volumen, Silenciar y presets |

La aplicación reconoce automáticamente el puerto de la placa por su identificador USB (VID `2FE3`, PID `00D5`) y recuerda el volumen, el preset, la carpeta de música y las canciones agregadas.

## 9. Estado seguro

El estado seguro es el silencio, y se alcanza por tres caminos:

- **El hilo de audio deja de responder:** solo el hilo de audio alimenta el watchdog de hardware, y solo después de entregar un bloque a tiempo. En ese caso, el I2S termina los bloques que tenía en cola y deja de dar reloj, y el PCM5102A, sin reloj, silencia su salida por sí mismo. Si pasan 30 ms sin alimentar el watchdog, el hardware reinicia el chip, aunque el software no responda.
- **El audio deja de llegar:** el búfer se vacía y el APPCPU entrega bloques que bajan a silencio con una rampa (REQ-08).
- **El usuario pide silencio:** el volumen baja a cero en el bloque siguiente (REQ-04).

## 10. Calidad de audio

| Tramo | Formato |
|---|---|
| Archivo → aplicación | Lo que traiga; Windows lo decodifica en float |
| Aplicación → placa | PCM de 24 bits, 96 kHz, estéreo, por el USB nativo (579 kB/s, el 71 % de los 812 kB/s medidos) |
| Procesamiento | Q31 (32 bits) con acumulador de 64 bits y realimentación del error |
| Placa → DAC | Palabras de 32 bits a 96 kHz, la máxima resolución del PCM5102A |

La calidad se elevó hasta donde lo permiten dos límites medidos en la placa:

- **El enlace:** el USB de velocidad completa da 812 kB/s con la clase propia. 96 kHz con 24 bits piden 579 kB/s; 192 kHz pedirían 1,16 MB/s, que no caben.
- **El APPCPU:** a 96 kHz el bloque tarda 5,9 ms de los 10 ms del periodo (`c_max` moviendo perillas, compilado con `-O2`). A 192 kHz serían más de 11 ms y no llegaría a tiempo.

El DAC no es el límite: el PCM5102A acepta hasta 384 kHz. Las canciones a 44,1 kHz se remuestrean a 96 kHz en el PC con un filtro sinc; las grabadas a 96 kHz llegan al DAC muestra por muestra. Para cambiar la frecuencia hay que tocar `CONSOLA_FS_HZ` y `CONSOLA_MUESTRAS_POR_BLOQUE` (`firmware/lib/config/consola_config.h`), `Config.cs` de la aplicación y `tests/ref_protocolo/protocolo_ref.py`, regenerar los vectores dorados y subir la versión del protocolo.
