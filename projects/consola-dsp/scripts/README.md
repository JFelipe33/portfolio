# Scripts

| Script | Para qué |
|---|---|
| `verificar_todo.py` | Compila todo y corre todas las pruebas, en 5 etapas: gcc, twister, firmware, tools y dotnet. Si termina en 0, el proyecto está sano |
| `comprobar_iram.py` | Revisa que la ruta dura del APPCPU quedó en la RAM interna. Lo llama `verificar_todo.py` |
| `grabar.py` | Graba las dos imágenes por el conector UART (CH343) con esptool, desde Windows o Linux. Busca solo el puerto |
| `prueba_placa.py` | Pruebas del protocolo con la placa conectada por el USB nativo (la busca por VID/PID): conexión, créditos, ping, confirmaciones, presets y audio sostenido regulado por créditos (100 bloques/s). Para el CRC y COBS del audio usa una versión rápida, comprobada contra la referencia |
