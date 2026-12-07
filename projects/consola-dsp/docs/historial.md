# Historial

Este documento describe el proceso de construcción de la consola y sus principales hallazgos. Permite entender las razones del código actual. El diseño vigente está en `diseno.md`.

## Proceso de construcción

El trabajo se realizó por fases. En cada una se implementó una parte, se probó y se revisó antes de continuar:

| Fase | Trabajo realizado | Comprobación |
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
| S11 | Enlace por el USB nativo y audio a 96 kHz / 24 bits | FLAC 24/96 y tono con perillas en la placa: 100 bloques/s, 0 vacíos, 0 errores; RTA con costos medidos en la placa: todo cumple |

## Hallazgos de las pruebas en la placa

- **El APPCPU no arrancaba.** Había tres causas: el driver del GDMA reservaba una interrupción por cada canal y se quedaba sin líneas; el driver I2S necesitaba heap; y leer los presets de la flash con el APPCPU corriendo cortaba la caché compartida. Se corrigieron limitando las interrupciones del GDMA, asignando 1 KB de heap y cargando los presets antes de arrancar el APPCPU.
- **La recepción por DMA de la UART perdía datos** con la línea llena (99 errores de COBS en una ráfaga de 20 bloques). Se reemplazó por interrupciones con un búfer circular: 0 errores.
- **Guardar un preset con el audio sonando** podía cortarlo, porque escribir la flash detiene la caché. Por eso solo se guarda con el audio detenido, y el APPCPU se detiene durante la escritura.
- **El audio saturaba con el volumen al máximo y se oían cortes al mover las perillas.** La preamplificación ahora deja siempre 3 dB de margen y baja en la misma muestra en que entran los filtros nuevos. Con un tono a escala completa y una banda saltando de −12 a +12 dB, las saturaciones bajaron de 6 a 0.
- **La calidad se elevó a 24 bits.** Se probó la UART a 4, 5 y 6 Mbaud: solo 4 Mbaud funciona con el driver del CH343 en Windows. A 4 Mbaud se transmitieron 24 bits a 44,1 kHz: en 60 s de audio, con una perilla moviéndose cada 30 ms, hubo 0 errores y 0 vacíos.
- **La ruta dura pasó a IRAM por omisión:** el tiempo de cálculo de un bloque bajó de 3,13 a 2,84 ms.
- **Las pruebas en Python en Windows daban resultados engañosos:** su bucle se detenía hasta 280 ms y parecía que la placa perdía audio. Con el cliente en C# (`ConsolaDsp.Prueba`), que usa la misma pila que la aplicación, no hubo ningún vacío.
- **El enlace pasó al USB nativo y el audio a 96 kHz.** La UART a 4 Mbaud daba 400 kB/s y 96 kHz con 24 bits piden 580 kB/s. La clase CDC ACM de Zephyr, con un solo paquete de 64 B en cola, solo dio 383 kB/s en la placa. Se escribió una clase propia que se presenta igual a Windows (puerto COM sin instalar nada) pero deja tres transferencias de 4 KiB en cola: 812 kB/s. Con eso el bloque pasó a 960 muestras, la memoria compartida a 108 KiB y el búfer a 18 bloques (180 ms). El conector UART quedó para grabar y para la consola.
- **A 96 kHz el filtro de graves perdía SNR.** Con los polos tan cerca de 1, el ruido de redondeo del biquad bajaba la SNR a 86 dB. Se agregó realimentación del error de redondeo de segundo orden y volvió a pasar de 90 dB.
- **El límite ahora es el hardware.** A 96 kHz el bloque tardaba 6,94 ms; compilando con `-O2` bajó a 5,57 ms. En el PROCPU, decodificar COBS y el CRC byte a byte usaba el 18 % de la CPU; con COBS por tramos y CRC con tabla, el 7,7 %. 192 kHz no cabe: serían 1,16 MB/s por el USB (da 812 kB/s) y más de 11 ms de cálculo por bloque de 10 ms.
- **Al mover las perillas se escuchaba ruido.** Los contadores de la placa no mostraban vacíos ni saturaciones. El problema se reprodujo en el PC con la misma biblioteca: cada cambio se aplicaba de inmediato al empezar el bloque (filtros nuevos y preamplificación en una sola muestra), y arrastrar una perilla daba un escalón cada 10 ms. Con un tono, las bandas laterales a 100 Hz quedaban en −38 dBc. Ahora el bloque pasa de los coeficientes viejos a los nuevos en 60 pasos y la preamplificación lo acompaña: −57 dBc o menos, sin saturaciones ni con saltos de ±12 dB a escala completa. El volumen ya cambiaba con una rampa por muestra (−72 dBc). Interpolar en cada muestra subía el bloque a 7,9 ms; en 60 pasos queda en 5,86 ms.
- **El problema de `prueba_placa.py` no era solo Python.** Al empezar el audio no registraba la última orden enviada en la historia de créditos, así que no tenía crédito hasta mucho después. Corregido eso y con el CRC y COBS rápidos, envía 100 bloques/s y 0 alarmas.

## Elementos retirados

Al final se conservó solo lo que se utiliza:

- **XSMT:** el silencio ahora es digital y el estado seguro lo da el watchdog (el DAC silencia su salida al perder el reloj).
- **La variante en float:** fue un experimento; el proyecto usa Q31.
- **El modo de N bandas:** solo servía para un experimento de medición.
- **Los restos del DMA de la UART** y el reparto del GDMA entre los núcleos, que ya no hacía falta.
- **La carga sintética y la traza CTF.**

Los pines de medición volvieron para el RET final, uno por tarea, igual que en los laboratorios.
