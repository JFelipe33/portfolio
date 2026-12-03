# Simulación de créditos frente al búfer

Generado por `tools/sim_creditos.py` (semilla 20261130). Búfer de diseño: 25 bloques (250 ms), arranque con la mitad redondeada hacia arriba. Trama AUDIO en la línea: 1779 B = 5,93 ms a 3 Mbaud.

PC: despierta cada 5 ms + retraso lognormal (mediana 1 ms, $\sigma$ = 1); pausas de Poisson cada 5 s en promedio. Corridas de 60 s; la de diseño, también de 600 s (REQ-07).

Probabilidad de vacío por bloque:

$$P_{vacío} = \frac{\text{bloques rellenados con silencio}}{\text{bloques reproducidos}}$$

Con 0 vacíos en $n$ bloques se da la cota superior al 95 % (regla del tres), $P_{vacío} < 3/n$. El nivel mínimo incluye el arranque (13 − 1 = 12 bloques).

| Escenario | Vacíos (60 s) | Vacíos (600 s) | $P_{vacío}$ (600 s) | Nivel medio | Nivel mínimo | Búfer mínimo sin vacíos (60 s) |
| --- | --- | --- | --- | --- | --- | --- |
| sin pausas | 0 | 0 | < 5,0e-05 | 23,74 | 12 | 7 (70 ms) |
| pausas de 50 ms | 0 | 0 | < 5,0e-05 | 23,69 | 12 | 9 (90 ms) |
| pausas de 100 ms | 0 | 0 | < 5,0e-05 | 23,48 | 12 | 12 (120 ms) |
| pausas de 200 ms | 0 | 0 | < 5,0e-05 | 22,75 | 2 | 22 (220 ms) |
| mezcla 50/100/200 | 0 | 0 | < 5,0e-05 | 23,58 | 3 | 22 (220 ms) |

Desbordes del búfer en todas las corridas: 0 (el crédito acumulado los impide).
