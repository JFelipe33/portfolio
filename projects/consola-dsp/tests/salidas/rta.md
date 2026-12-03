# RTA de la Consola DSP

Generado por `tools/rta.py` a partir de `tools/tareas.yaml`. Tiempos en ms. Todos los $C_i$ son **estimados** por conteo de operaciones (ver `tareas.yaml`); se reemplazan por los medidos con los contadores de la consola (c_max, us).

$$R_i = C_i + B_i + \sum_{h \in hp(i)} \left\lceil \frac{R_i + J_h}{T_h} \right\rceil C_h \qquad R_i \le D_i$$

$B_i$: sección no expropiable más larga de las tareas de menor prioridad. $C_{máx}$: mayor $C_i$ con el que todo el núcleo sigue planificable.

## PROCPU (U total = 0,816)

| Tarea | Prio | T | D | J | C (origen) | B | R | Holgura | C máx | Cumple |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `isr_uart` | isr | 0,213 | 0,213 | 0,000 | 0,021 (estimado) | 0,005 | 0,025 | 0,188 | 0,030 | sí |
| `isr_temporizador` | isr | 1,000 | 10,000 | 0,000 | 0,005 (estimado) | 0,005 | 0,030 | 9,970 | 0,056 | sí |
| `isr_ipm` | isr | 10,000 | 10,000 | 0,000 | 0,005 (estimado) | 0,003 | 0,034 | 9,966 | 0,520 | sí |
| `enlace_rx` | 2 | 27,307 | 27,000 | 0,000 | 2,255 (estimado) | 0,003 | 2,524 | 24,476 | 2,770 | sí |
| `coef` | 4 | 3,333 | 8,000 | 0,000 | 1,962 (estimado) | 0,003 | 4,722 | 3,278 | 2,133 | sí |
| `enlace_tx` | 5 | 10,000 | 10,000 | 0,000 | 0,320 (estimado) | 0,003 | 9,442 | 0,558 | 0,834 | sí |
| `supervisor` | 6 | 50,000 | 50,000 | 0,000 | 0,020 (estimado) | 0,003 | 9,462 | 40,538 | 9,322 | sí |
| `presets_wq` | 7 | 100,000 | 100,000 | 0,000 | 0,020 (estimado) | 0,003 | 9,482 | 90,518 | 18,624 | sí |
| `consola` | 9 | 5,000 | 100,000 | 0,000 | 0,050 (estimado) | 0,000 | 9,529 | 90,471 | 18,655 | sí |

## APPCPU (U total = 0,173)

| Tarea | Prio | T | D | J | C (origen) | B | R | Holgura | C máx | Cumple |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `isr_ipm` | isr | 5,000 | 5,000 | 0,000 | 0,005 (estimado) | 0,010 | 0,015 | 4,985 | 4,136 | sí |
| `isr_i2s` | isr | 10,000 | 10,000 | 0,000 | 0,010 (estimado) | 0,005 | 0,020 | 9,980 | 8,274 | sí |
| `isr_temporizador` | isr | 10,000 | 10,000 | 0,000 | 0,005 (estimado) | 0,003 | 0,023 | 9,977 | 8,269 | sí |
| `audio` | 2 | 10,000 | 10,000 | 0,000 | 1,700 (estimado) | 0,003 | 1,723 | 8,277 | 9,964 | sí |
| `avisos` | 5 | 10,000 | 10,000 | 0,000 | 0,010 (estimado) | 0,000 | 1,730 | 8,270 | 8,274 | sí |

$$C_{audio} + C_{ISR} = 1,700 + 0,025 \le T = 10,000 \ \text{ms}$$

Cumple: sí, $U_{APPCPU} = 0,173$ (meta $\le 0{,}5$: sí).

## Presupuestos de extremo a extremo y riesgos

| Caso | Peor caso | Plazo | Cumple |
| --- | --- | --- | --- |
| REQ-02 desde el fin de la trama: inactividad de la UART + $R$ de `enlace_rx` + $R$ de `coef` + hasta 1 bloque + cola del I2S (1 bloque) + filtro del DAC | 27,944 | 30,000 | sí |
| REQ-04 desde el fin de la trama: inactividad de la UART + $R$ de `enlace_rx` + ISR del IPM | 2,739 | 5,000 | sí |
| `enlace_rx` con un borrado de sector de la flash (solo sin audio) | 402,521 | 27,000 | no aplica con audio |

Filtro del DAC: Retardo de grupo del filtro digital del PCM5102A (latencia normal): 22/fs = 0,5 ms.

Borrado de la flash: Solo sin audio (guardar con el audio sonando responde OCUPADO). Borrado de un sector de 4 KiB cuando NVS compacta (t_SE típ. ~45 ms, máx. ~400 ms en una NOR SPI de 128 Mbit típica), con las interrupciones no-IRAM del PROCPU apagadas.

## Advertencias

