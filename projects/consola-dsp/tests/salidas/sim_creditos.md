# Simulación de créditos frente al búfer

Generado por `tools/sim_creditos.py` (semilla 20261130). Búfer de diseño: 18 bloques (180 ms), arranque con la mitad redondeada hacia arriba. Trama AUDIO en la línea: 5791 B = 7,13 ms por el USB.

PC: despierta cada 5 ms + retraso lognormal (mediana 1 ms, $\sigma$ = 1); pausas de Poisson cada 5 s en promedio. Corridas de 60 s; la de diseño, también de 600 s (REQ-07).

Probabilidad de vacío por bloque:

$$P_{vacío} = \frac{\text{bloques rellenados con silencio}}{\text{bloques reproducidos}}$$

Con 0 vacíos en $n$ bloques se da la cota superior al 95 % (regla del tres), $P_{vacío} < 3/n$. El nivel mínimo incluye el arranque (13 − 1 = 12 bloques).

| Escenario | Vacíos (60 s) | Vacíos (600 s) | $P_{vacío}$ (600 s) | Nivel medio | Nivel mínimo | Búfer mínimo sin vacíos (60 s) |
| --- | --- | --- | --- | --- | --- | --- |
| sin pausas | 0 | 0 | < 5,0e-05 | 16,56 | 8 | 6 (60 ms) |
| pausas de 50 ms | 0 | 0 | < 5,0e-05 | 16,5 | 9 | 9 (90 ms) |
| pausas de 100 ms | 0 | 0 | < 5,0e-05 | 16,22 | 5 | 13 (130 ms) |
| pausas de 200 ms | 12 | 107 | 1,8e-03 | 16,17 | 0 | 23 (230 ms) |
| mezcla 50/100/200 | 1 | 11 | 1,8e-04 | 16,37 | 0 | 22 (220 ms) |

Desbordes del búfer en todas las corridas: 0 (el crédito acumulado los impide).
