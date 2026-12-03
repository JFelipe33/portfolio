# Scripts

| Script | Para qué |
|---|---|
| `verificar_todo.py` | Compila todo y corre todas las pruebas, en 5 etapas: gcc, twister, firmware, tools y dotnet. Si termina en 0, el proyecto está sano |
| `comprobar_iram.py` | Revisa que la ruta dura del APPCPU quedó en la RAM interna. Lo llama `verificar_todo.py` |
| `prueba_placa.py` | Pruebas del protocolo con la placa conectada: conexión, créditos, ping, confirmaciones y presets. Para probar el audio sostenido usa `pc_app/ConsolaDsp.Prueba`, porque Python en Windows no alcanza 100 bloques por segundo |
