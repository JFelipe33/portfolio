# tools/

Herramientas de análisis (plan S6). Cada script corre sin argumentos y escribe sus
resultados, deterministas, en `tests/salidas/`; `scripts/verificar_todo.py` los
ejecuta todos en la etapa `tools` (obligatoria desde S6).

| Archivo | Qué hace | Salida |
| --- | --- | --- |
| `tareas.yaml` | Tareas de los dos núcleos: prioridad (comprobada contra Kconfig), T, D, J, C (estimado o medido, con su origen) y sección no expropiable | — |
| `rta.py` | RTA con bloqueo y jitter del PROCPU y del APPCPU, condición $C_{audio} + C_{ISR} \le T$, holguras, C máximo admisible, presupuestos de REQ-02 y REQ-04. Sale con 1 si algo no es planificable | `rta.md`, `rta.json` |
| `prueba_rta.py` | Comprueba `rta.py` contra ejemplos de libro calculados a mano (también con pytest) | — |
| `sim_creditos.py` | Eventos discretos: PC con retrasos de cola larga y pausas de 50/100/200 ms contra el búfer, con el algoritmo de crédito de `tests/ref_protocolo`. Sale con 1 si el búfer se desborda | `sim_creditos.md`, `.json` |
| `tonos.py` | Tonos de 1 kHz para las pruebas de conversión de la aplicación: mono, 48 kHz, 96 kHz, 24 bits y MP3 (si hay ffmpeg con libmp3lame) | `tonos/` (WAV y MP3 no versionados) |

Al medir con la placa: reemplazar `c_us` y `origen: medido` en `tareas.yaml` y volver a correr `rta.py`.
