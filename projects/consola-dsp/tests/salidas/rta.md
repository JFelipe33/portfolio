# RTA de la Consola DSP

Generado por `tools/rta.py` a partir de `tools/tareas.yaml`. Tiempos en ms. Todos los $C_i$ son **estimados** por conteo de operaciones (ver `tareas.yaml`); se reemplazan por los medidos con los contadores de la consola (c_max, us).

$$R_i = C_i + B_i + \sum_{h \in hp(i)} \left\lceil \frac{R_i + J_h}{T_h} \right\rceil C_h \qquad R_i \le D_i$$

$B_i$: sección no expropiable más larga de las tareas de menor prioridad. $C_{máx}$: mayor $C_i$ con el que todo el núcleo sigue planificable.

## PROCPU (U total = 0,315)

| Tarea | Prio | T | D | J | C (origen) | B | R | Holgura | C máx | Cumple |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `isr_temporizador` | isr | 1,000 | 10,000 | 0,000 | 0,005 (estimado) | 0,040 | 0,045 | 9,955 | 0,673 | sí |
| `isr_usb` | isr | 2,000 | 2,000 | 0,000 | 0,010 (estimado) | 0,040 | 0,055 | 1,945 | 1,347 | sí |
| `isr_ipm` | isr | 10,000 | 10,000 | 0,000 | 0,005 (estimado) | 0,040 | 0,060 | 9,940 | 1,947 | sí |
| `rx_usb` | -8 | 2,000 | 2,000 | 0,000 | 0,029 (medido) | 0,003 | 0,052 | 1,948 | 1,367 | sí |
| `enlace_rx` | 2 | 20,000 | 20,000 | 0,000 | 0,525 (medido) | 0,003 | 0,577 | 19,423 | 7,066 | sí |
| `coef` | 4 | 3,333 | 8,000 | 0,000 | 0,729 (medido) | 0,003 | 1,311 | 6,689 | 2,958 | sí |
| `enlace_tx` | 5 | 10,000 | 10,000 | 0,000 | 0,343 (medido) | 0,003 | 1,654 | 8,346 | 7,033 | sí |
| `supervisor` | 6 | 50,000 | 50,000 | 0,000 | 0,020 (estimado) | 0,003 | 1,674 | 48,326 | 34,516 | sí |
| `presets_wq` | 7 | 100,000 | 100,000 | 0,000 | 0,020 (estimado) | 0,003 | 1,694 | 98,306 | 69,474 | sí |
| `consola` | 9 | 5,000 | 100,000 | 0,000 | 0,050 (estimado) | 0,000 | 1,741 | 98,259 | 69,504 | sí |

## APPCPU (U total = 0,574)

| Tarea | Prio | T | D | J | C (origen) | B | R | Holgura | C máx | Cumple |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `isr_ipm` | isr | 5,000 | 5,000 | 0,000 | 0,001 (medido) | 0,010 | 0,011 | 4,989 | 2,132 | sí |
| `isr_i2s` | isr | 10,000 | 10,000 | 0,000 | 0,010 (estimado) | 0,005 | 0,016 | 9,984 | 4,273 | sí |
| `isr_temporizador` | isr | 10,000 | 10,000 | 0,000 | 0,005 (estimado) | 0,003 | 0,019 | 9,981 | 4,268 | sí |
| `audio` | 2 | 10,000 | 10,000 | 0,000 | 5,709 (medido) | 0,003 | 5,729 | 4,271 | 9,972 | sí |
| `avisos` | 5 | 10,000 | 10,000 | 0,000 | 0,010 (estimado) | 0,000 | 5,736 | 4,264 | 4,273 | sí |

$$C_{audio} + C_{ISR} = 5,709 + 0,017 \le T = 10,000 \ \text{ms}$$

Cumple: sí, $U_{APPCPU} = 0,573$ (meta $\le 0{,}7$: sí).

## Presupuestos de extremo a extremo y riesgos

| Caso | Peor caso | Plazo | Cumple |
| --- | --- | --- | --- |
| REQ-02 desde el fin de la trama: latencia del USB + $R$ de `enlace_rx` + $R$ de `coef` + hasta 1 bloque + cola del I2S (1 bloque) + filtro del DAC | 23,118 | 30,000 | sí |
| REQ-04 desde el fin de la trama hasta el bloque silenciado: latencia del USB + $R$ de `enlace_rx` + hasta 1 bloque | 11,577 | 15,000 | sí |
| `enlace_rx` con un borrado de sector de la flash (solo sin audio) | 400,574 | 20,000 | no aplica con audio |

Filtro del DAC: Retardo de grupo del filtro digital del PCM5102A (latencia normal): 22/fs = 0,23 ms a 96 kHz.

Borrado de la flash: Solo sin audio (guardar con el audio sonando responde OCUPADO). Borrado de un sector de 4 KiB cuando NVS compacta (t_SE típ. ~45 ms, máx. ~400 ms en una NOR SPI de 128 Mbit típica), con las interrupciones no-IRAM del PROCPU apagadas.

## Advertencias

