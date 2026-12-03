# Historial

Aquí contamos cómo construimos la consola y qué aprendimos en el camino. Sirve para entender por qué el código es como es. El diseño vigente está en `diseno.md`.

## Cómo la construimos

Trabajamos por fases. En cada una implementamos una parte, la probamos y la revisamos antes de seguir:

| Fase | Qué hicimos | Cómo lo comprobamos |
|---|---|---|
| S0 | Entorno (Zephyr `bf226c6`, SDK 1.0.1, WSL) y el script `verificar_todo.py` | El ejemplo `amp_node` del curso compila sin advertencias |
| S1 | Parámetros en un solo archivo y el búfer circular entre núcleos | Un millón de bloques entre dos hilos, sin errores, con ThreadSanitizer |
| S2 | El DSP: filtros, preamplificación y volumen | Coeficientes idénticos a una referencia en Python; 0 saturaciones en 2400 tonos a escala completa |
| S3 | El protocolo: COBS, CRC, mensajes y créditos | Vectores dorados de una referencia independiente en Python; 10⁵ tramas corruptas sin errores de memoria |
| S4 | Firmware del PROCPU | Las dos imágenes compilan y la memoria compartida queda en la misma dirección |
| S5 | Firmware del APPCPU | La ruta dura queda entera en IRAM (`comprobar_iram.py`) |
| S6 | Análisis de tiempo y del búfer | RTA de los dos núcleos y simulación de créditos: todo cumple |
| S7 | Aplicación de Windows | 31 pruebas, todos los vectores dorados |
| S8–S10 | Integración y documentos | Las 5 etapas de verificación pasan desde una copia limpia |

## Lo que encontramos al probar en la placa

- **El APPCPU no arrancaba.** Había tres causas: el driver del GDMA reservaba una interrupción por cada canal y se quedaba sin líneas; el driver I2S necesitaba heap; y leer los presets de la flash con el APPCPU corriendo cortaba la caché compartida. Las corregimos limitando las interrupciones del GDMA, dándole 1 KB de heap y cargando los presets antes de arrancar el APPCPU.
- **La recepción por DMA de la UART perdía datos** con la línea llena (99 errores de COBS en una ráfaga de 20 bloques). La pasamos a interrupciones con un búfer circular: 0 errores.
- **Guardar un preset con el audio sonando** podía cortarlo, porque escribir la flash detiene la caché. Por eso solo se guarda con el audio detenido, y mientras escribe detenemos el APPCPU.
- **El audio saturaba con el volumen al máximo y se oían cortes al mover las perillas.** La preamplificación ahora deja siempre 3 dB de margen y baja en la misma muestra en que entran los filtros nuevos. Con un tono a escala completa y una banda saltando de −12 a +12 dB pasamos de 6 saturaciones a 0.
- **Subimos la calidad a 24 bits.** Probamos la UART a 4, 5 y 6 Mbaud: solo 4 Mbaud funciona con el driver del CH343 en Windows. A 4 Mbaud llevamos 24 bits a 44,1 kHz: en 60 s de audio, con una perilla moviéndose cada 30 ms, tuvimos 0 errores y 0 vacíos.
- **Pasamos la ruta dura a IRAM por omisión:** el tiempo de cálculo de un bloque bajó de 3,13 a 2,84 ms.
- **Ojo con las pruebas en Python en Windows:** su bucle se detenía hasta 280 ms y parecía que la placa perdía audio. Con el cliente en C# (`ConsolaDsp.Prueba`), que usa la misma pila que la aplicación, no hubo ningún vacío.

## Lo que quitamos

Al final dejamos solo lo que se usa:

- **XSMT:** el silencio ahora es digital y el estado seguro lo da el watchdog (el DAC se calla al perder el reloj).
- **La variante en float:** fue un experimento; el proyecto usa Q31.
- **El modo de N bandas:** solo servía para un experimento de medición.
- **Los restos del DMA de la UART** y el reparto del GDMA entre los núcleos, que ya no hacía falta.
- **La carga sintética y la traza CTF.**

Los pines de medición volvieron para el RET final, uno por tarea, igual que en los laboratorios.
