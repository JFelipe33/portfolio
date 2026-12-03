# Imagen del PROCPU

Enlace con el PC, búfer compartido, coeficientes, presets, supervisor y consola. Con `--sysbuild` compila también `../app_appcpu` (`sysbuild.cmake`, `sysbuild.conf`): un `west flash` graba las dos imágenes.

```sh
west build -p -b esp32s3_devkitc/esp32s3/procpu consola-dsp/firmware/app_procpu --sysbuild -d build/consola
# tono de prueba:    ... -- -Dapp_appcpu_EXTRA_CONF_FILE=$PWD/consola-dsp/firmware/conf/generador.conf
# float en las dos:  ... -- -DSB_CONFIG_CONSOLA_DSP_FLOAT=y
```

| Hilo | Prioridad | Módulo |
| --- | --- | --- |
| ISR de la UART0 | interrupción | `src/enlace.c`: vacía la FIFO (umbral 64 B) en un búfer circular de 8192 B |
| enlace_rx | 2 | `src/enlace.c`: decodifica tramas (COBS, CRC), copia el audio al búfer compartido, despacha órdenes; SILENCIO se avisa al APPCPU en el acto |
| coef | 4 | `src/coef.c`: ajustes, cola de cambios, tres bancos de coeficientes, aviso IPM |
| enlace_tx | 5 | `src/enlace_tx.c`: CREDITO cada 10 ms, ACK, PONG, ESTADO, ALARMA (por sondeo) |
| supervisor | 6 | `src/supervisor.c`: contador de bloques cada 50 ms |
| presets_wq | 7 | `src/presets.c`: settings + NVS en `storage` (solo con el audio detenido) |
| consola | 9 | `src/consola.c`: USB Serial/JTAG; `estado`, `generador on\|off`, `colgar`, `bandas N`, `hilos` |

La lógica portable (despacho de tramas, CREDITO coherente, aplicar órdenes, ESTADO) está en `lib/protocolo/despacho.c` y se prueba en el PC.
