# RET final — Consola DSP en tiempo real

**Equipo:** `<nombres>` · **Placa:** ESP32-S3 DevKitC-1 N16R8 + DAC PCM5102A · **Repositorio:** `<enlace>` (tag `consola-dsp-final`)

En este informe mostramos, con medidas tomadas con el Analog Discovery 2, que la consola cumple sus requisitos de tiempo y que falla de forma segura. Cada tarea sube un pin al empezar y lo baja al terminar, igual que en los laboratorios: el ancho del pulso en el analizador lógico es su tiempo de cómputo.

## 1. Cómo funciona

Un programa en el computador lee la canción y la envía por USB a la ESP32-S3. La placa tiene dos núcleos y a cada uno le dimos un solo trabajo: el **PROCPU** recibe el audio y las órdenes del usuario (ecualizador, volumen, silencio) y calcula los filtros; el **APPCPU** procesa el audio cada 10 ms y lo entrega al DAC, que lo convierte en sonido. Si el APPCPU deja de trabajar, el watchdog reinicia la placa y el DAC se calla solo.

```mermaid
flowchart LR
  PC["Computador<br/>aplicación de Windows"]
  subgraph S3["ESP32-S3 (Zephyr, un programa por núcleo)"]
    PRO["PROCPU<br/>isr_uart → enlace_rx → coef<br/>enlace_tx (créditos y confirmaciones)"]
    SHM[("Memoria compartida<br/>búfer de 250 ms + filtros")]
    APP["APPCPU<br/>hilo audio cada 10 ms:<br/>5 filtros + volumen"]
    WDT["Watchdog<br/>reinicia a los 30 ms"]
  end
  DAC["DAC PCM5102A<br/>→ parlante"]
  PC -- "UART 4 Mbaud: audio y órdenes" --> PRO
  PRO -- "créditos cada 10 ms" --> PC
  PRO --> SHM --> APP
  PRO -. "aviso IPM" .-> APP
  APP -- "I2S" --> DAC
  APP -- "lo alimenta tras cada bloque a tiempo" --> WDT
```

### Conexiones

| De (ESP32-S3) | A | Para qué |
|---|---|---|
| GPIO 12 | BCK del PCM5102A | Reloj de bit del I2S |
| GPIO 13 | LCK del PCM5102A | Reloj de palabra (44,1 kHz) |
| GPIO 14 | DIN del PCM5102A | Datos de audio |
| 3V3 y GND | VIN y GND del PCM5102A | Alimentación (SCK, FMT, FLT y DEMP del módulo a GND) |
| Conector UART (CH343) | PC | Audio y órdenes |
| Conector USB | PC | Grabar el firmware y consola de depuración |

### Pines de medición (Analog Discovery 2)

Une la tierra del Analog Discovery 2 con un GND de la placa.

| Canal | GPIO | Señal | Sube cuando | Baja cuando |
|---|---|---|---|---|
| DIO 0 | 4 | `audio` (APPCPU) | empieza un bloque | lo entrega al I2S |
| DIO 1 | 5 | ISR del IPM (APPCPU) | llega un aviso | termina la ISR |
| DIO 2 | 6 | `enlace_rx` (PROCPU) | despierta con datos | termina el lote |
| DIO 3 | 7 | `coef` (PROCPU) | empieza a calcular filtros | los publica |
| DIO 4 | 8 | `enlace_tx` (PROCPU) | empieza a enviar una trama | la termina |
| DIO 5 | 9 | ISR de la UART (PROCPU) | entra la ISR | sale |
| DIO 6 | 17 | vacío del búfer | pulso por cada vacío | — |
| DIO 7 | 18 | llega la orden SILENCIO | `enlace_rx` la atiende | termina de marcarla |
| DIO 8 | 13 | LRCK del I2S | reloj del DAC (sirve para ver el reinicio) | — |

## 2. Requisitos (EARS) y tareas

| ID | Requisito | Tipo |
|---|---|---|
| REQ-01 | Mientras el audio esté activo, el APPCPU deberá procesar y entregar cada bloque de 441 muestras en ≤ 10 ms (plazo = periodo). | Duro |
| REQ-02 | Cuando llegue un cambio de ecualizador o volumen, el sistema deberá hacerlo audible en ≤ 30 ms. | Firme |
| REQ-03 | Mientras se cambian los filtros, el APPCPU no deberá procesar ningún bloque con filtros viejos y nuevos mezclados. | Firme |
| REQ-04 | Cuando llegue la orden SILENCIO, el APPCPU deberá empezar el bloque que baja el volumen a cero en ≤ 15 ms. | Firme |
| REQ-05 | Si el audio deja de alimentar el watchdog durante 30 ms, el hardware deberá llevar la salida al silencio sin depender del software. | Duro |
| REQ-06 | Mientras llegue audio, el PROCPU deberá vaciar el búfer de recepción de 8192 B antes de que se llene (≤ 20 ms). | Firme |
| REQ-07 | Mientras se reproduce, el búfer de audio no deberá vaciarse (0 vacíos en 10 min). | Blando |

| Tarea | Núcleo | Prio. | Req. | Tipo | T (ms) | D (ms) | C_i medido (ms) | Cómo lo medimos |
|---|---|---|---|---|---|---|---|---|
| `audio` | APPCPU | 2 | REQ-01, 04 | Duro | 10 | 10 | ____ | ancho máximo de DIO 0 en 60 s |
| ISR del IPM | APPCPU | isr | — (timbre) | Firme | 5 | 5 | ____ | ancho máximo de DIO 1 |
| ISR de la UART | PROCPU | isr | REQ-06 | Firme | 0,160 | 0,160 | ____ | ancho máximo de DIO 5 con audio |
| `enlace_rx` | PROCPU | 2 | REQ-02, 04, 06 | Firme | 20,48 | 20 | ____ | ancho máximo de DIO 2 con audio |
| `coef` | PROCPU | 4 | REQ-02, 03 | Firme | 3,33 | 8 | ____ | ancho máximo de DIO 3 moviendo perillas |
| `enlace_tx` | PROCPU | 5 | REQ-07 | Firme | 10 | 10 | ____ | suma de los pulsos de DIO 4 en una ventana de 10 ms |

T de `enlace_rx` y de la ISR de la UART: lo que tarda la línea llena a 4 Mbaud en llenar 8192 B y 64 B. T de `coef`: seis controles a 50 cambios por segundo.

**Captura 1 — Tareas con audio y perillas moviéndose** (DIO 0–5, 60 s):

`[imagen del Analog Discovery 2]`

## 3. Decisiones de arquitectura (ADR)

### ADR-001 — Arquitectura del nodo: dos núcleos, cada uno con su tarea

**Contexto:** el audio tiene un plazo duro de 10 ms por bloque y comparte la placa con el enlace USB, el cálculo de filtros y los presets en flash. **Decisión:** usamos los dos núcleos con un Zephyr cada uno (AMP). El APPCPU solo hace el audio y su código corre desde la RAM interna; el PROCPU hace todo lo demás con hilos por prioridad. Se comunican por memoria compartida y avisos IPM. **Justificación:** en el laboratorio, un lazo periódico compartiendo núcleo con carga llegó a 10,5 µs de jitter; solo en el APPCPU y en RAM, a 0,25 µs. Escribir la flash detiene la caché de los dos núcleos: con el audio en RAM interna eso no lo frena. **Estado:** aceptada.

### ADR-002 — Política de candados entre prioridades

**Contexto:** varias tareas comparten datos: el búfer de audio (PROCPU escribe, APPCPU lee), los filtros (`coef` escribe, `audio` lee) y contadores dentro del PROCPU. **Decisión:** entre núcleos no usamos ningún candado: el búfer es de un solo escritor y un solo lector con barreras de memoria, y los filtros usan tres bancos (el APPCPU avisa cuál está usando y el PROCPU siempre escribe en otro). Dentro del PROCPU solo usamos spinlocks cortos (copiar unos bytes), nunca un `k_sem` como candado. **Justificación:** sin candados entre núcleos no puede haber inversión de prioridad entre ellos; el bloqueo B_i más largo en el PROCPU es de unos 5 µs (sección de la ISR de la UART), frente a plazos de 0,16 ms o más. **Estado:** aceptada.

### ADR-005 — La orden de seguridad se atiende primero, en la fuente

**Contexto:** la orden SILENCIO es la única que el usuario usa para callar la salida; si esperara a la cola de órdenes o al cálculo de filtros (hasta 28 ms) llegaría tarde. **Decisión:** `enlace_rx` atiende el SILENCIO apenas decodifica la trama, antes que cualquier otra cosa: escribe la marca en la memoria compartida y avisa al APPCPU. El hilo de audio lee la marca al empezar cada bloque y baja el volumen a cero con una rampa dentro de ese mismo bloque, sin chasquido. **Justificación:** peor caso estimado 12,8 ms (UART 0,2 + R de `enlace_rx` 2,6 + hasta un bloque de espera 10) frente a 15 ms; por la cola de filtros serían 28,2 ms. **Estado:** aceptada.

### ADR-006 — Estado seguro: silencio garantizado por el watchdog

**Contexto:** si el software del audio se cuelga, el DAC podría repetir ruido. El estado seguro es el silencio y no puede depender del software que falló. **Decisión:** solo el hilo de audio alimenta el watchdog de hardware (MWDT de TIMG0), y solo después de entregar un bloque a tiempo; nunca un temporizador. Si pasan 30 ms sin alimentarlo, el hardware reinicia el chip. En el reinicio el I2S deja de dar reloj y el PCM5102A, al perder el reloj, silencia su salida por sí mismo. **Justificación:** 30 ms son tres bloques; con menos, un bloque lento pero válido lo dispararía (la primera etapa, a 15 ms, debe superar T + R_audio ≈ 11,7 ms). **Estado:** aceptada.

## 4. Planificabilidad

Usamos los C_i medidos. Fórmula de utilización y RTA con bloqueo:

$$U = \sum \frac{C_i}{T_i} \qquad R_i = C_i + B_i + \sum_{h \in hp(i)} \left\lceil \frac{R_i}{T_h} \right\rceil C_h \le D_i$$

**APPCPU.** Tiene una sola tarea periódica, así que la prueba es directa: $C_{audio} + C_{ISR} \le T = 10$ ms.

| | Estimado | Medido |
|---|---|---|
| $C_{audio}$ | 1,70 ms | ____ |
| $U_{APPCPU}$ | 0,17 | ____ |
| ¿Cumple? | sí | ____ |

**PROCPU.** Las prioridades no siguen exactamente el orden de los periodos (`coef` tiene más prioridad que `enlace_tx` con un periodo menor, pero un plazo mayor), así que la cota de Liu y Layland no aplica directamente: usamos el RTA, que es exacto para prioridades fijas.

| Tarea | C estimado | C medido | B | R estimado | R con C medido | D | ¿Cumple? |
|---|---|---|---|---|---|---|---|
| ISR de la UART | 0,021 | ____ | 0,005 | 0,025 | ____ | 0,160 | ____ |
| `enlace_rx` | 2,255 | ____ | 0,003 | 2,626 | ____ | 20 | ____ |
| `coef` | 1,962 | ____ | 0,003 | 4,886 | ____ | 8 | ____ |
| `enlace_tx` | 0,272 | ____ | 0,003 | 9,723 | ____ | 10 | ____ |

$U_{PROCPU}$ estimada = 0,87; con C medidos = ____. Los valores estimados salen de `tools/rta.py`; para recalcular con lo medido, se reemplaza `c_us` en `tools/tareas.yaml` y se corre `python tools/rta.py`.

**Contra lo medido** (el R real, del inicio del periodo al final del pulso, máximo en 60 s):

| Requisito | Estimado | Medido | Plazo | Captura |
|---|---|---|---|---|
| REQ-01: periodo del bloque y ancho máximo de DIO 0 | 10 ms / 1,7 ms | ____ | 10 ms | 2 |
| REQ-04: de la subida de DIO 7 a la siguiente subida de DIO 0 | 12,8 ms | ____ | 15 ms | 3 |
| REQ-06: ancho máximo de DIO 2 | 2,6 ms | ____ | 20 ms | 1 |
| REQ-07: pulsos en DIO 6 en 10 min | 0 | ____ | 0 | — |

**Captura 2 — Periodo y C del audio** (DIO 0, medir periodo y ancho máximo):

`[imagen del Analog Discovery 2]`

**Captura 3 — Orden SILENCIO** (DIO 7 y DIO 0; pulsar Silenciar en la aplicación):

`[imagen del Analog Discovery 2]`

## 5. Estado seguro

**Estado seguro declarado:** la salida en silencio. **Mecanismo:** el watchdog de hardware (ADR-006). **Cómo lo disparamos:** con el audio sonando, escribimos `colgar` en la consola de depuración: el hilo de audio deja de alimentar el watchdog.

**Qué debe verse en la captura:** DIO 0 deja de pulsar (último bloque); a los ≤ 30 ms el chip se reinicia y DIO 8 (LRCK) se detiene: el DAC queda sin reloj y en silencio. Medimos el tiempo entre el último pulso de DIO 0 y la caída de LRCK.

| | Esperado | Medido |
|---|---|---|
| Del último bloque al reinicio (LRCK detenido) | ≤ 30 ms | ____ |

**Captura 4 — El watchdog dispara** (DIO 0 y DIO 8, disparo en el flanco de bajada de DIO 0):

`[imagen del Analog Discovery 2]`

En la placa ya comprobamos que el reinicio ocurre: después de `colgar`, la consola muestra el arranque de nuevo y el contador de bloques empieza desde cero.

## 6. Repositorio

`<enlace al repositorio>`, tag `consola-dsp-final`. Para grabar y medir: `README.md` del proyecto, sección "Grabar el firmware".
