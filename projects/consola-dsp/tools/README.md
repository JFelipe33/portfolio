# Herramientas de análisis

Cada script corre sin argumentos y escribe sus resultados en `tests/salidas/`. `scripts/verificar_todo.py` los corre todos.

| Archivo | Qué hace |
|---|---|
| `tareas.yaml` | Las tareas de los dos núcleos con su prioridad, periodo, plazo y tiempo de cómputo (C) |
| `rta.py` | Análisis de tiempo de respuesta con bloqueo, más los presupuestos de REQ-02 y REQ-04. Termina con error si algo no cumple. Escribe `rta.md` |
| `prueba_rta.py` | Comprueba `rta.py` contra ejemplos de libro calculados a mano |
| `sim_creditos.py` | Simula un PC que se atrasa al enviar y comprueba que el búfer de la placa nunca se desborde ni se vacíe. Escribe `sim_creditos.md` |
| `tonos.py` | Genera tonos de 1 kHz en varios formatos para las pruebas de la aplicación |

Cuando tengas los C_i medidos con el Analog Discovery 2, cámbialos en `tareas.yaml` (campos `c_us` y `origen: medido`) y vuelve a correr `python tools/rta.py`.
