# RET final — Consola DSP en tiempo real

**Equipo:** Juan Felipe Pachon Restrepo · Rafael Ricardo Torres Choperena
**Placa:** ESP32-S3 DevKitC-1 N16R8 (Zephyr, un programa por núcleo) + DAC PCM5102A

Todas las medidas son del Analog Discovery 2: cada tarea sube un pin al empezar y lo baja al terminar, y el ancho del pulso es su tiempo. Los tiempos están en ms.

## 1. Requisitos (EARS) y task set

### Requisitos

| ID | Requisito | Tipo |
|---|---|---|
| REQ-01 | Mientras el audio esté activo, el APPCPU deberá procesar y entregar cada bloque de 960 muestras (96 kHz) en ≤ 10 ms (plazo = periodo). | Duro |
| REQ-02 | Cuando llegue un cambio de ecualizador o volumen, el sistema deberá hacerlo audible en ≤ 30 ms. | Firme |
| REQ-03 | Mientras se cambian los filtros, el APPCPU no deberá procesar ningún bloque con filtros de un banco a medio escribir. | Firme |
| REQ-04 | Cuando llegue la orden SILENCIO, el APPCPU deberá empezar el bloque que baja el volumen a cero en ≤ 15 ms. | Firme |
| REQ-05 | Si el audio deja de alimentar el watchdog durante 30 ms, entonces el hardware deberá reiniciar el chip y dejar la salida en silencio sin depender del software. | Duro |
| REQ-06 | Mientras llegue audio, el PROCPU deberá vaciar el búfer de recepción de 16 KiB antes de que se llene (≤ 20 ms). | Firme |
| REQ-07 | Mientras se reproduce, el búfer de audio no deberá vaciarse (0 vacíos en 10 min). | Blando |

### Task set con los C_i medidos

| Tarea | Núcleo | Prio. | Req. | Tipo | T | D | C_i medido | Cómo lo medimos |
|---|---|---|---|---|---|---|---|---|
| `audio` | APPCPU | 2 | REQ-01, 04, 05 | Duro | 10 | 10 | 5,709 | ancho máximo de DIO 0 |
| Aviso IPM (`ipm_rx`) | APPCPU | isr | REQ-02, 04 | Firme | 5 | 5 | 0,001 | ancho máximo de DIO 1 (resolución de 1 µs) |
| Recepción USB (`al_recibir`) | PROCPU | −8 (coop.) | REQ-06 | Firme | 2 | 2 | 0,029 | ancho máximo de DIO 5 |
| `enlace_rx` | PROCPU | 2 | REQ-02, 04, 06 | Firme | 20 | 20 | 0,525 | ancho máximo de DIO 2 |
| `coef` | PROCPU | 4 | REQ-02, 03 | Firme | 3,333 | 8 | 0,729 | ancho máximo de DIO 3 moviendo perillas |
| `enlace_tx` | PROCPU | 5 | REQ-07 | Firme | 10 | 10 | 0,592 | dos pulsos de DIO 4 por periodo, ambos con el ancho máximo (2 × 0,296) |

Son los máximos observados en registros de 60 s a 1 MHz, con audio a 96 kHz y las perillas moviéndose. T de la recepción USB: la transferencia más corta de una trama de audio tarda 2,1 ms. T de `enlace_rx`: el plazo de REQ-06. T de `coef`: seis controles a 50 cambios por segundo.

El análisis también incluye las tareas cortas que no tienen pin, con una cota estimada de C:

| Núcleo | Tarea (C / T) |
|---|---|
| PROCPU | ISR del temporizador (0,005 / 1) · ISR del USB (0,010 / 2) · ISR del IPM (0,005 / 10) · `supervisor` (0,020 / 50) · `presets_wq` (0,020 / 100) · `consola` (0,050 / 5) |
| APPCPU | ISR del I2S (0,010 / 10) · ISR del temporizador (0,005 / 10) · `avisos` (0,010 / 10) |

**Captura 1 — Tareas con audio y perillas moviéndose** (DIO 0 `audio`, DIO 1 aviso IPM, DIO 2 `enlace_rx`, DIO 3 `coef`, DIO 4 `enlace_tx`, DIO 5 recepción USB, DIO 6 vacíos, DIO 8 LRCK):

![Captura 1 — Tareas con audio y perillas moviéndose](capturas/captura1.png)

## 2. Decisiones de arquitectura (ADR)

### ADR-001 — Arquitectura del nodo: dos núcleos, cada uno con su tarea

- **Contexto:** el audio tiene un plazo duro de 10 ms por bloque y comparte la placa con el enlace USB, el cálculo de filtros y los presets en flash.
- **Decisión:** usamos los dos núcleos con un Zephyr cada uno (AMP). El APPCPU solo hace el audio, y su ruta dura corre desde la RAM interna: 41 funciones verificadas con `comprobar_iram.py`, incluida la ISR que recarga el I2S. El PROCPU hace todo lo demás con hilos por prioridad. Se comunican por memoria compartida y avisos IPM.
- **Justificación:** en el laboratorio, un lazo periódico que compartía núcleo con carga llegó a 10,5 µs de jitter; solo en el APPCPU y en RAM, a 0,25 µs. En la placa, con las funciones de recarga del GDMA en flash se oían microcortes al mover perillas, porque los dos núcleos comparten la caché y el FIFO del I2S solo guarda unos 83 µs. Con esas funciones en RAM interna el audio salió limpio y el periodo varió ±3 µs.
- **Estado:** aceptada.

### ADR-002 — Política de candados entre prioridades

- **Contexto:** varias tareas comparten datos: el búfer de audio (PROCPU escribe, APPCPU lee), los filtros (`coef` escribe, `audio` lee) y contadores dentro del PROCPU.
- **Decisión:** entre núcleos no usamos candados. El búfer es de un solo escritor y un solo lector con barreras de memoria, y los filtros usan tres bancos: el APPCPU avisa cuál está usando y el PROCPU siempre escribe en otro. Dentro del PROCPU solo usamos spinlocks cortos, nunca un `k_sem` como candado.
- **Justificación:** sin candados entre núcleos no hay inversión de prioridad entre ellos. Dentro del PROCPU el bloqueo está acotado: el spinlock más largo copia una transferencia USB dentro de `al_recibir` (≤ 0,029 ms) y solo puede retrasar a las interrupciones. A los hilos los bloquean, como mucho, los spinlocks de los hilos de menor prioridad: B = 0,003 ms (estimado).
- **Estado:** aceptada.

### ADR-005 — La orden de seguridad se atiende primero, en la fuente

- **Contexto:** SILENCIO es la orden con la que el usuario calla la salida. No debe depender de la cola de cambios ni del cálculo de filtros.
- **Decisión:** `enlace_rx` atiende SILENCIO apenas decodifica la trama: escribe la marca en la memoria compartida y avisa al APPCPU. El hilo de audio lee la marca al empezar cada bloque y baja el volumen a cero con una rampa dentro de ese bloque, sin chasquido.
- **Justificación:** el peor caso calculado es 11,58 ms (latencia del USB 1 + R de `enlace_rx` 0,58 + hasta un bloque de espera 10), frente a un plazo de 15 ms. Por el camino de los filtros se sumaría el R de `coef` (1,31 ms) y la orden dependería de que ese hilo avanzara.
- **Estado:** aceptada.

### ADR-006 — Estado seguro: silencio garantizado por el watchdog

- **Contexto:** si el software del audio se cuelga, la salida no puede quedar en un estado desconocido. El estado seguro es el silencio y no puede depender del software que falló.
- **Decisión:** solo el hilo de audio alimenta el watchdog de hardware (MWDT de TIMG0), y solo después de entregar un bloque al I2S; nunca un temporizador. Si pasan 30 ms sin alimentarlo, el hardware reinicia el chip. Sin reloj de I2S, el PCM5102A silencia su salida por sí mismo.
- **Justificación:** 30 ms son tres bloques. Entre dos alimentaciones pasan a lo sumo T + R de `audio` ≈ 15,7 ms, así que un bloque lento pero válido no lo dispara. Al colgarse el hilo, el I2S termina los bloques que tenía en cola y se detiene; el reinicio por hardware es la garantía que no depende del software.
- **Estado:** aceptada.

## 3. Planificabilidad

$$U = \sum \frac{C_i}{T_i} \qquad R_i = C_i + B_i + \sum_{h \in hp(i)} \left\lceil \frac{R_i}{T_h} \right\rceil C_h \le D_i$$

### Utilización y prueba aplicada

| Núcleo | U | Prueba aplicada | Resultado |
|---|---|---|---|
| APPCPU | 0,574 | $C_{audio} + C_{ISR} = 5{,}709 + 0{,}017 \le 10$ ms, y RTA con bloqueo | Cumple |
| PROCPU | 0,340 | RTA con bloqueo | Cumple |

En el PROCPU no usamos la cota de Liu y Layland porque las prioridades no siguen el orden de los periodos: `enlace_rx` (T = 20) tiene más prioridad que `coef` (T = 3,333), para que el enlace y la orden SILENCIO se atiendan primero. Además, `coef` tiene un plazo distinto de su periodo. El RTA sirve para cualquier asignación de prioridades fijas.

### RTA con bloqueo, comparado contra lo medido

| Tarea | C | B | R calculado | Medido | D | ¿Cumple? |
|---|---|---|---|---|---|---|
| `audio` | 5,709 | 0,003 | 5,729 | 5,709 | 10 | sí |
| Aviso IPM | 0,001 | 0,010 | 0,011 | 0,001 | 5 | sí |
| Recepción USB | 0,029 | 0,003 | 0,052 | 0,029 | 2 | sí |
| `enlace_rx` | 0,525 | 0,003 | 0,577 | 0,525 | 20 | sí |
| `coef` | 0,729 | 0,003 | 1,311 | 0,729 | 8 | sí |
| `enlace_tx` | 0,592 | 0,003 | 1,903 | 0,296 por trama | 10 | sí |

**Medido** es el ancho máximo del pulso: el tiempo desde que la tarea empieza hasta que termina, con las interrupciones que sufrió en medio. Usamos ese mismo valor como C, así que el RTA vuelve a sumar esa interferencia y queda del lado conservador. El R calculado incluye además la espera antes de empezar, por eso es mayor. El B de los hilos y el de las ISR salen de las secciones no expropiables de `tools/tareas.yaml`; el cálculo completo lo hace `tools/rta.py` (`tests/salidas/rta.md`).

### Requisitos contra lo medido

| Requisito | Calculado | Medido | Plazo |
|---|---|---|---|
| REQ-01: periodo y tiempo de cada bloque (DIO 0) | 10 / 5,729 | 9,999 (9,996–10,002) / 5,709 | 10 |
| REQ-02: de la trama al sonido | 23,12 | — | 30 |
| REQ-04: de la subida de DIO 7 al siguiente bloque (DIO 0) | ≤ 10; 11,58 desde la trama | 4,87 (captura 3) | 15 |
| REQ-06: vaciar el búfer de recepción (DIO 2) | 0,577 | 0,525 | 20 |
| REQ-07: vacíos del búfer (DIO 6) | 0 | 0 en el registro de 60 s | 0 |

REQ-03 se cumple por diseño: el APPCPU toma el banco una sola vez al empezar el bloque y el PROCPU nunca escribe en el que está en uso (ADR-002).

**Captura 2 — Periodo y tiempo del audio** (DIO 0 sin mover perillas: periodo 9,999 ms y ancho 5,687 ms en promedio, 5,691 ms como máximo; con las perillas moviéndose el máximo fue 5,709 ms):

![Captura 2 — Periodo y tiempo del audio](capturas/captura2.jpg)

**Captura 3 — Orden SILENCIO** (de la subida de DIO 7 a la siguiente subida de DIO 0: 4,87 ms):

![Captura 3 — Orden SILENCIO](capturas/captura3.png)

## 4. Estado seguro

**Estado seguro declarado:** la salida en silencio. **Mecanismo:** el watchdog de hardware (ADR-006). **Cómo lo disparamos:** con el audio sonando escribimos `colgar` en la consola de depuración, y el hilo de audio deja de alimentar el watchdog.

**Captura 4 — El watchdog dispara** (DIO 0 `audio`, DIO 8 LRCK):

![Captura 4 — El watchdog dispara](capturas/captura4.jpg)

| Momento en la captura | Tiempo desde el último bloque |
|---|---|
| Último bloque: DIO 0 baja y no vuelve a subir (cursor 1) | 0 |
| El I2S termina su cola y LRCK deja de oscilar: el DAC queda sin reloj y en silencio (cursor 2) | 13,61 ms |
| El watchdog reinicia el chip: DIO 8 cae a 0 | ≈ 32 ms (leído en la escala de la captura; configurado a 30 ms) |

La salida queda en silencio antes del reinicio y sigue en silencio después de él. Tras `colgar`, la consola muestra el arranque de nuevo y el contador de bloques empieza desde cero, lo que confirma el reinicio.
