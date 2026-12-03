| Script | Para qué |
| --- | --- |
| `verificar_todo.py` | Compila todo y ejecuta todas las pruebas (5 etapas: gcc, twister, firmware, tools, dotnet). Es la definición de "terminado" |
| `comprobar_iram.py` | Comprueba en el `zephyr.elf` del APPCPU que la ruta dura quedó en IRAM (lo llama `verificar_todo.py`) |
| `prueba_placa.py` | Pruebas funcionales con la placa conectada por la UART: CONECTAR/ESTADO, CREDITO, PING, ACK de órdenes, presets. Para el audio sostenido usar `pc_app/ConsolaDsp.Prueba` (Python en Windows no llega a 100 bloques/s) |
