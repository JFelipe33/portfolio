# Protocolo del enlace PC ↔ ESP32-S3 (versión 3)

Versión 3 (2026-12-03): 96 kHz, bloques de 960 muestras y el enlace por el USB nativo. La versión 2 llevaba PCM de 24 bits a 44,1 kHz por la UART a 4 Mbaud; la 1, 16 bits a 3 Mbaud.

Especificación exacta de bytes del enlace entre la aplicación de Windows (PC) y la placa. Basta para implementar cualquiera de los dos lados sin leer el código C. La implementación de la placa está en `firmware/lib/protocolo/` (C11); una implementación independiente en Python está en `tests/ref_protocolo/protocolo_ref.py`, y los vectores dorados que deben reproducir las dos (y la aplicación C#) están en `tests/vectores/` (§10).

Origen de los requisitos: `docs/diseno.md` §5 (audio, créditos, tabla de mensajes) y §6 (bandas, volumen, presets).

## 1. Convenciones

- **Enlace:** USB nativo de la ESP32-S3 (velocidad completa). La placa se presenta como un puerto serie CDC ACM (VID `2FE3`, PID `00D5`), así que Windows lo abre como un COM sin instalar nada. La velocidad en baudios no importa en USB. El PC abre el puerto sin activar DTR ni RTS.
- **Orden de bytes:** todos los enteros de varios bytes van en **little endian** (primero el byte menos significativo), incluidos el CRC y las muestras de audio.
- **Tipos:** `u8`, `u16`, `u32` sin signo; `i16` con signo en complemento a dos. `bool` es un `u8` que vale exactamente 0 o 1 (cualquier otro valor es fuera de rango).
- **Offsets** en bytes, desde 0, relativos al inicio de la carga.
- Dos sentidos: **PC → placa** y **placa → PC**. El bit 7 del código de tipo dice el sentido (0: PC → placa; 1: placa → PC).
- Números en hexadecimal con prefijo `0x` o en grupos de bytes `AB CD`.

## 2. COBS

Cada trama se codifica con COBS (*Consistent Overhead Byte Stuffing*, Cheshire y Baker, 1999) y se termina con un byte `0x00`. COBS elimina todos los `0x00` de la trama, así que `0x00` solo aparece como delimitador: el receptor se resincroniza en el siguiente `0x00` tras basura, bytes perdidos o una trama cortada.

**Codificación (forma canónica, la de Wikipedia).** La entrada se parte en grupos. Cada grupo es un byte de código $c \in [1, 255]$ seguido de $c - 1$ bytes distintos de cero:

1. Se recorre la entrada acumulando bytes distintos de cero en el grupo abierto.
2. Al encontrar un `0x00`: se emite el grupo con código $c = 1 + \text{(bytes acumulados)}$, el cero no se escribe (lo representa el fin del grupo) y se abre un grupo nuevo vacío.
3. Si el grupo llega a 254 bytes: se emite con código `0xFF` y **no lleva cero implícito**. El grupo siguiente se abre solo si llega otro byte.
4. Al terminar la entrada se emite el grupo abierto, si lo hay. La entrada vacía se codifica como `01`. Si la entrada termina justo al completar un grupo de 254 bytes, **no** se agrega un `01` final.

**Decodificación.** Se lee un código $c$ y se copian los $c - 1$ bytes siguientes; si $c < $ `0xFF` y quedan más bytes, se agrega un `0x00`. El último grupo no aporta cero. Un decodificador debe aceptar también la forma no canónica con `01` tras un grupo `0xFF` final (da los mismos datos).

**Tamaño.** Para $n$ bytes de entrada la salida tiene entre $n + 1$ y

$$n_{\text{COBS}}(n) \le n + \left\lfloor \frac{n}{254} \right\rfloor + 1$$

bytes, sin contar el `0x00` delimitador.

Ejemplos (de Wikipedia, sin el `00` final): `00` → `01 01`; `00 11 00` → `01 02 11 01`; `11 22 00 33` → `03 11 22 02 33`; `11 00 00 00` → `02 11 01 01 01`; 254 bytes `01 … FE` → `FF 01 … FE`; 255 bytes `01 … FF` → `FF 01 … FE 02 FF`.

## 3. Trama

Antes de COBS, una trama es:

| Offset | Campo | Tipo | Descripción |
| --- | --- | --- | --- |
| 0 | `tipo` | u8 | Código del mensaje (§4) |
| 1 | `seq` | u16 | Número de secuencia del emisor (§5) |
| 3 | `longitud` | u16 | Bytes de carga, $L$ |
| 5 | `carga` | $L$ bytes | Según el tipo (§4) |
| $5 + L$ | `crc` | u16 | CRC-16 de los bytes $[0, 5 + L)$: cabecera y carga |

En el enlace viaja `COBS(trama) 00`.

**CRC-16/CCITT-FALSE** (en el catálogo *reveng*: CRC-16/IBM-3740):

| Parámetro | Valor |
| --- | --- |
| Ancho | 16 bits |
| Polinomio | `0x1021` ($x^{16} + x^{12} + x^5 + 1$), forma normal (MSB primero) |
| Valor inicial | `0xFFFF` |
| Refleja la entrada | no |
| Refleja la salida | no |
| XOR final | `0x0000` |
| Comprobación: CRC de los 9 bytes ASCII `"123456789"` | `0x29B1` |
| CRC de cero bytes | `0xFFFF` |

Algoritmo bit a bit, por cada byte $b$: `crc ^= b << 8`; ocho veces: `crc = (crc & 0x8000) ? (crc << 1) ^ 0x1021 : crc << 1`, quedándose con 16 bits. El CRC se escribe en la trama en little endian: primero `crc & 0xFF`.

**Tamaños** (con los valores del diseño: 960 muestras × 2 canales × 3 bytes):

| Magnitud | Valor |
| --- | --- |
| Cabecera + CRC | 7 bytes |
| Carga más grande (AUDIO) | 5760 bytes |
| Trama más grande sin COBS | 5767 bytes |
| Trama más grande en el enlace (COBS + `00`) | $5767 + 23 + 1 = 5791$ bytes (COBS agrega un byte cada 254) |
| Carga de control más grande (ESTADO) | 58 bytes |

El audio ocupa $5791 \cdot 100 = 579$ kB/s de los 812 kB/s que medí por el USB (71 %).

**Delimitadores extra.** Un `0x00` de más no es un error (trama vacía, se ignora). El emisor debe enviar un `0x00` antes de su primera trama tras abrir el enlace, para separarla de cualquier resto previo.

## 4. Mensajes

| Código | Nombre | Sentido | Carga (bytes) | Respuesta de la placa |
| --- | --- | --- | --- | --- |
| `0x01` | AUDIO | PC → placa | 5760 | Ninguna; lo regulan los créditos (§7) |
| `0x02` | SET_BANDA | PC → placa | 8 | ACK |
| `0x03` | SET_VOLUMEN | PC → placa | 2 | ACK |
| `0x04` | SILENCIO | PC → placa | 1 | ACK |
| `0x05` | PRESET | PC → placa | 2 | ACK y, si fue aceptado, ESTADO |
| `0x06` | PING | PC → placa | 4 | PONG |
| `0x07` | CONECTAR | PC → placa | 4 | ESTADO |
| `0x81` | PONG | placa → PC | 8 | — |
| `0x82` | CREDITO | placa → PC | 14 | — (cada 10 ms) |
| `0x83` | ESTADO | placa → PC | 58 | — |
| `0x84` | ALARMA | placa → PC | 5 | — (inmediata) |
| `0x85` | ACK | placa → PC | 4 | — |

Cualquier otro código es un tipo desconocido. La longitud de la carga es **fija** por tipo; otra longitud es un error de longitud (resultado `LONGITUD`, §5).

CONECTAR no estaba en la tabla de `diseno.md` §5: es como la aplicación pide el ESTADO "al conectar" y abre una sesión de créditos (§7).

### 4.1 AUDIO (`0x01`, PC → placa)

| Offset | Campo | Tipo | Rango |
| --- | --- | --- | --- |
| $4i$ | muestra izquierda $i$ | i16 | −32768…32767 |
| $4i + 2$ | muestra derecha $i$ | i16 | −32768…32767 |

Con $i = 0 \ldots 959$: un bloque de 10 ms a 96 kHz, estéreo intercalado (izquierda, derecha). En los vectores (§10) el campo se llama `muestras` y es la lista de 1920 valores en ese orden.

### 4.2 SET_BANDA (`0x02`, PC → placa)

| Offset | Campo | Tipo | Rango |
| --- | --- | --- | --- |
| 0 | `banda` | u8 | 0…4, de graves a agudos |
| 1 | `tipo` | u8 | 0 = shelf bajo, 1 = pico, 2 = shelf alto; debe ser el de la banda |
| 2 | `f0_hz` | u16 | según la banda, en Hz |
| 4 | `ganancia_cdb` | i16 | −1200…1200 (±12 dB) en centésimas de dB, **múltiplo de 50** (pasos de 0,5 dB) |
| 6 | `q_mil` | u16 | según la banda, en milésimas |

Rangos por banda (`diseno.md` §6):

| `banda` | Nombre | `tipo` | `f0_hz` | `q_mil` |
| --- | --- | --- | --- | --- |
| 0 | Graves | 0 (shelf bajo) | 20…500 | 707 exacto |
| 1 | Medios-graves | 1 (pico) | 50…2000 | 500…4000 |
| 2 | Medios | 1 (pico) | 200…8000 | 500…4000 |
| 3 | Medios-agudos | 1 (pico) | 1000…16000 | 500…4000 |
| 4 | Agudos | 2 (shelf alto) | 2000…20000 | 707 exacto |

Valores por omisión al arrancar la placa: `f0_hz` = 80, 250, 1000, 4000, 10000; ganancia 0; `q_mil` = 707, 1000, 1000, 1000, 707.

### 4.3 SET_VOLUMEN (`0x03`, PC → placa)

| Offset | Campo | Tipo | Rango |
| --- | --- | --- | --- |
| 0 | `volumen_pct` | u8 | 0…100. 0 = silencio exacto; 1…100 = −60 dB…0 dB en línea recta en dB |
| 1 | `bypass` | bool | 1 = ecualizador desactivado |

### 4.4 SILENCIO (`0x04`, PC → placa)

| Offset | Campo | Tipo | Rango |
| --- | --- | --- | --- |
| 0 | `activo` | bool | 1 = silencio (volumen digital a 0 en el bloque siguiente); 0 = vuelve el sonido |

### 4.5 PRESET (`0x05`, PC → placa)

| Offset | Campo | Tipo | Rango |
| --- | --- | --- | --- |
| 0 | `operacion` | u8 | 0 = cargar, 1 = guardar |
| 1 | `numero` | u8 | cargar: 0…7; guardar: 4…7 |

Presets 0…3 de fábrica (Plano, Voz, Graves+, Brillante; no se sobrescriben), 4…7 del usuario. Guardar copia las cinco bandas vigentes. Cargar reemplaza las cinco bandas; no cambia volumen, bypass ni silencio.

**Guardar con el audio sonando se rechaza con OCUPADO**. Escribir la flash, y más aún borrar un sector cuando NVS compacta (hasta ~400 ms), apaga las interrupciones del PROCPU que no están en IRAM: la recepción perdería tramas y el audio se cortaría (RTA en `tests/salidas/rta.md`). La aplicación guarda con la reproducción en pausa o detenida. Cargar no escribe la flash y se acepta siempre. Queda una ventana: si la reproducción empieza durante una escritura ya iniciada, pueden perderse tramas al arrancar; se verifica en placa guardando y reproduciendo en seguida 20 veces, con DIO 4 (vacíos) y los contadores de errores de la consola.

### 4.6 PING (`0x06`, PC → placa) y PONG (`0x81`, placa → PC)

PING:

| Offset | Campo | Tipo | Rango |
| --- | --- | --- | --- |
| 0 | `marca` | u32 | cualquiera; la placa no la interpreta |

PONG:

| Offset | Campo | Tipo | Rango |
| --- | --- | --- | --- |
| 0 | `marca` | u32 | la del PING que responde |
| 4 | `tiempo_placa_us` | u32 | reloj de la placa en µs, da la vuelta cada $2^{32}$ µs ≈ 71,6 min |

El PC mide el tiempo de ida y vuelta con su reloj: envía su tiempo en `marca` y lo resta al recibir el PONG.

### 4.7 CONECTAR (`0x07`, PC → placa)

| Offset | Campo | Tipo | Rango |
| --- | --- | --- | --- |
| 0 | `sesion` | u32 | 1…$2^{32} - 1$ (0 no es válido) |

El PC elige un número de sesión nuevo (al azar) cada vez que abre el enlace o detecta un reinicio. La placa lo guarda, lo devuelve en cada CREDITO y en ESTADO, y responde con ESTADO.

### 4.8 CREDITO (`0x82`, placa → PC)

| Offset | Campo | Tipo | Significado |
| --- | --- | --- | --- |
| 0 | `sesion` | u32 | la del último CONECTAR procesado; 0 si no hubo ninguno desde que arrancó la placa |
| 4 | `limite` | u32 | bytes de audio consumidos + capacidad del búfer, módulo $2^{32}$ |
| 8 | `recibidos` | u32 | bytes de audio aceptados en el búfer, módulo $2^{32}$ |
| 12 | `ultima_seq` | u16 | `seq` de la última trama del PC procesada, de cualquier tipo |

Todos los valores son válidos. Semántica completa en §7.

### 4.9 ESTADO (`0x83`, placa → PC)

| Offset | Campo | Tipo | Rango |
| --- | --- | --- | --- |
| 0 | `version` | u8 | 3 (versión de este protocolo) |
| 1 | `banderas` | u8 | bit 0 = silencio, bit 1 = bypass; bits 2…7 en 0 |
| 2 | `volumen_pct` | u8 | 0…100 |
| 3 | `preset` | u8 | 0…7 si los ajustes son un preset sin cambios; `0xFF` si no |
| 4 | `sesion` | u32 | la sesión vigente (0 si no hay) |
| 8 | `fs_hz` | u32 | frecuencia de muestreo, 96000 |
| 12 | `bytes_por_bloque` | u16 | carga de AUDIO, 5760 |
| 14 | `capacidad_bytes` | u32 | capacidad del búfer de audio, 103680 (18 bloques) |
| 18 | `arranque_bytes` | u32 | ocupación con la que empieza a sonar, 51840 (9 bloques) |
| 22 | `n_bandas` | u8 | 5 |
| $23 + 7k$ | banda $k$, `tipo` | u8 | como en SET_BANDA |
| $24 + 7k$ | banda $k$, `f0_hz` | u16 | como en SET_BANDA |
| $26 + 7k$ | banda $k$, `ganancia_cdb` | i16 | como en SET_BANDA |
| $28 + 7k$ | banda $k$, `q_mil` | u16 | como en SET_BANDA |

Con $k = 0 \ldots 4$: 58 bytes en total. En los vectores, `banderas` aparece como dos campos, `silencio` y `bypass` (0 o 1), y las bandas como la lista `bandas` de objetos `{tipo, f0_hz, ganancia_cdb, q_mil}`. En la versión 3, `fs_hz` vale siempre 96000 y `bytes_por_bloque` siempre 5760 (la carga de AUDIO es fija): el PC los compara con esos valores y, si difieren, rechaza la conexión por versión incompatible. El único que debe leer y usar es `capacidad_bytes`.

### 4.10 ALARMA (`0x84`, placa → PC)

| Offset | Campo | Tipo | Rango |
| --- | --- | --- | --- |
| 0 | `codigo` | u8 | 1 = búfer vacío (el APPCPU no encontró bloque y bajó a silencio); 2 = audio detenido (el supervisor vio que el audio no avanza) |
| 1 | `contador` | u32 | eventos de ese código desde el arranque, da la vuelta |

### 4.11 ACK (`0x85`, placa → PC)

| Offset | Campo | Tipo | Rango |
| --- | --- | --- | --- |
| 0 | `seq` | u16 | `seq` de la trama que se confirma |
| 2 | `tipo` | u8 | `tipo` de la trama que se confirma (cualquier valor, también uno desconocido) |
| 3 | `resultado` | u8 | 0…5, tabla de §5 |

## 5. Secuencia, ACK y resultados

**Números de secuencia.** Cada lado lleva su propio contador `seq` de 16 bits: lo incrementa en 1 con **cada** trama que envía (de cualquier tipo, audio incluido) y da la vuelta de `0xFFFF` a `0x0000`. El valor inicial es libre. El receptor no exige que sean consecutivos (un salto indica tramas perdidas y sirve solo como diagnóstico). Un reintento es una trama nueva, con `seq` nuevo: nunca se repite un `seq` para otra trama dentro de la historia del PC (§7).

**Qué se confirma.** La placa responde un ACK a cada trama del PC con CRC correcto cuyo tipo sea SET_BANDA, SET_VOLUMEN, SILENCIO o PRESET, y también a las de tipo desconocido. AUDIO no se confirma (si su longitud es mala se descarta y se cuenta). PING se responde con PONG y CONECTAR con ESTADO, sin ACK. El ACK se envía después de aplicar la orden (o de rechazarla); en PRESET aceptado, el ESTADO va después del ACK.

**Resultados.**

| `resultado` | Nombre | Significado |
| --- | --- | --- |
| 0 | OK | Aplicado |
| 1 | RANGO | Algún campo fuera de su rango (§4): no se aplicó **nada** de esa trama |
| 2 | LONGITUD | La carga no mide lo que exige el tipo |
| 3 | DESCONOCIDO | Tipo no definido en esta versión |
| 4 | OCUPADO | No se pudo aplicar ahora (por ejemplo, la cola de coeficientes está llena); reintentar |
| 5 | FALLA | Error interno (por ejemplo, al guardar en la flash) |

Un resultado distinto de 0 es un NACK. La placa valida en este orden: tipo, longitud, rangos.

**Reintentos del PC.** Las órdenes llevan valores absolutos, así que aplicar dos veces la misma es inofensivo (idempotentes). Si no llega el ACK en 100 ms (recomendado), el PC reenvía la orden como trama nueva. Con OCUPADO reintenta; con RANGO, LONGITUD o DESCONOCIDO no (es un error del PC). La aplicación limita cada control a 50 cambios por segundo.

**Lo que el PC recibe y no entiende** (tipo desconocido, longitud o rango malos en una trama de la placa) lo descarta y lo cuenta; no responde.

## 6. Recepción por flujo de bytes

El receptor guarda los bytes decodificados de la trama en curso en un búfer de capacidad fija $C$ (en la placa, $C = 5767$, la trama más grande). Byte a byte:

1. **Byte distinto de `0x00`:** si la trama ya se marcó como sobredimensionada, se ignora. Si toca un byte de código (al inicio o al terminar un grupo): si hubo un grupo anterior y su código no fue `0xFF`, se agrega un `0x00` decodificado; se toma el código. Si no, se agrega el byte decodificado. Agregar un byte con el búfer lleno marca la trama como sobredimensionada.
2. **Byte `0x00`:** cierra la trama y se valida en este orden; la primera condición que se cumple decide:
   1. no llegó ningún byte desde el último `0x00`: trama vacía, se ignora sin contar nada;
   2. sobredimensionada: error **longitud**;
   3. el último grupo COBS quedó incompleto: error **cobs**;
   4. menos de 7 bytes decodificados: error **longitud**;
   5. el CRC calculado sobre los bytes $[0, n - 2)$ no es el de los dos últimos: error **crc**;
   6. el campo `longitud` no vale $n - 7$: error **longitud**;
   7. el tipo no está en la tabla de §4: se cuenta **desconocido** y la trama **se entrega igual** (la placa responde ACK DESCONOCIDO);
   8. se entrega la trama.

   Tras cerrar, el receptor vuelve al estado inicial: se resincroniza en cada `0x00`.

Los cuatro contadores de error (cobs, longitud, crc, desconocido) son monótonos y sirven de diagnóstico. Consecuencias: una trama sana que empieza justo después de un `0x00` siempre llega, pase lo que pase con las vecinas; basura sin ceros pegada delante de una trama la arruina (por eso el `0x00` inicial de §3); una trama cortada se pierde junto con la siguiente si le faltó su `0x00`.

## 7. Control de flujo por créditos

**Byte de audio.** Solo cuentan los bytes de carga de tramas AUDIO (5760 por trama). Cabeceras, CRC, COBS, delimitadores y mensajes de control no cuentan.

**Contadores de la placa** (enteros de 32 bits que dan la vuelta, módulo $2^{32}$):

- $R$ = `recibidos`: bytes de audio **aceptados** en el búfer. Una trama AUDIO que llega con el búfer lleno o con longitud mala se descarta y no suma.
- $K$: bytes de audio **consumidos** por el APPCPU.
- $\text{cap}$: capacidad del búfer en bytes (103680).
- `limite` $= L = K + \text{cap} \bmod 2^{32}$. La ocupación es $R - K \le \text{cap}$.
- `ultima_seq` $= S$: `seq` de la última trama del PC procesada (cualquier tipo, también una AUDIO descartada o una orden rechazada).

$R$ y $S$ deben ser un par coherente: $R$ cuenta exactamente el audio aceptado hasta la trama $S$ inclusive (los escribe el mismo hilo, el que recibe). $L$ puede leerse después: $K$ solo crece, y un límite más nuevo sigue siendo correcto.

La placa envía un CREDITO cada 10 ms con $(\text{sesion}, L, R, S)$. En el firmware, $R$ y $K$ salen de los contadores monótonos de bloques del búfer circular: $R = \text{escritos} \cdot 5760$ y $L = (\text{leidos} + 18) \cdot 5760$, productos módulo $2^{32}$ (siguen siendo coherentes cuando los contadores de bloques dan la vuelta, porque $2^{32} \cdot 5760 \equiv 0$).

**Comparación con vuelta.** Para contadores de 32 bits, la diferencia $a - b$ se calcula módulo $2^{32}$ y se interpreta como entero con signo de 32 bits:

$$\Delta(a, b) = \big((a - b) \bmod 2^{32}\big) - \begin{cases} 2^{32} & \text{si } (a - b) \bmod 2^{32} \ge 2^{31} \\ 0 & \text{si no} \end{cases}$$

Es exacta mientras la distancia real sea menor que $2^{31}$ bytes, y nunca pasa de unos pocos búferes (103680 bytes cada uno). En C: `(int32_t)(a - b)` con `a`, `b` de tipo `uint32_t`; en C#: `unchecked((int)(a - b))` con `uint`.

**Algoritmo del PC.** El PC lleva su propio contador $E$ de bytes de audio enviados (módulo $2^{32}$, valor inicial libre) y una **historia** de las últimas $H \ge 128$ tramas que envió (de cualquier tipo): para cada una, su `seq` y el valor de $E$ justo después de enviarla (contando su audio).

1. **Al enviar** cualquier trama: si es AUDIO, $E \leftarrow E + 5760$; se agrega $(\text{seq}, E)$ a la historia (se descarta la más antigua si ya hay $H$).
2. **Al recibir un CREDITO** $(\text{sesion}, L, R, S)$:
   - si `sesion` no es la del PC: queda **sin crédito** y debe enviar CONECTAR (§8);
   - si $S$ no está en la historia: queda sin crédito hasta el próximo CREDITO;
   - si está, con valor $E_S$: guarda $L$ y el **ajuste** $A = R - E_S$ (módulo $2^{32}$), que traduce su contador al de la placa: el byte que hace $E$ en el PC es el byte $E + A$ en la placa. Queda con crédito.
3. **Disponible:** con crédito,

$$D = \max\big(0,\ \Delta(L,\ E + A)\big) = \max\big(0,\ \Delta(L,\ R + (E - E_S))\big)$$

   bytes; sin crédito, $D = 0$. El PC envía una trama AUDIO solo si $D \ge 5760$, y recalcula $D$ después de cada envío (cada uno suma 5760 a $E$).

La búsqueda en la historia va de la trama más reciente a la más antigua. Con $H = 128$ y `seq` de 16 bits no hay dos tramas con el mismo `seq` en la historia.

**Por qué nunca desborda.** Sea $E_S$ lo que el PC había enviado hasta la trama $S$ y $R$ lo que la placa aceptó hasta ella. Todo el audio que el PC envió después de $S$ suma $E - E_S$ y, como el enlace no reordena, la placa lo recibe después de $S$; de ese audio la placa acepta como mucho $E - E_S$ (si se pierde alguna trama, menos). Cuando llegue todo, la placa habrá aceptado como mucho $R + (E - E_S) \le L = K_{\text{CREDITO}} + \text{cap} \le K_{\text{ahora}} + \text{cap}$, porque el PC lo respeta y $K$ solo crece. La ocupación $R_{\text{final}} - K_{\text{ahora}}$ nunca pasa de $\text{cap}$.

**Casos que cubre:**

- **Bytes en tránsito:** están en $E - E_S$; un crédito de "bytes libres" no los vería.
- **CREDITO perdido:** no hay nada que acumular; el siguiente trae valores absolutos. Mientras tanto el PC usa el último, que solo puede quedarse corto (seguro).
- **Trama AUDIO perdida o dañada:** la placa no la cuenta en $R$. Hasta el próximo CREDITO con un $S$ posterior el PC la cree en camino (se queda corto, seguro); ese CREDITO la descuenta, porque $A$ se recalcula con la $R$ real.
- **Vuelta de los contadores:** toda la aritmética es módulo $2^{32}$ y las comparaciones usan $\Delta$.
- **Reinicio de la placa:** la placa acepta AUDIO en cualquier sesión, incluida la 0 (la trama AUDIO no lleva sesión; filtrarla rompería la cuenta de $R$). Arranca con `sesion` = 0 y contadores cualesquiera; el PC ve otra sesión, queda sin crédito y envía CONECTAR. El audio que ya iba en camino fue autorizado contra el búfer viejo y cabe en el nuevo, que empieza vacío.
- **Reinicio o reconexión del PC:** elige una sesión nueva, vacía su historia, envía `00` y CONECTAR, y espera un CREDITO de su sesión. Un CREDITO de una sesión anterior se ignora (no puede confundir un `seq` viejo con uno nuevo).

**Arranque de la reproducción.** La placa empieza a sonar cuando la ocupación llega a `arranque_bytes` (9 bloques, 90 ms). Al empezar, el PC envía tan rápido como se lo permite $D$ (hasta llenar el búfer) y después a medida que llegan créditos.

## 8. Secuencia de conexión

1. El PC abre el puerto de la placa (sin DTR ni RTS) y elige una `sesion` al azar distinta de 0.
2. Envía `00` y CONECTAR(`sesion`), y lo registra en su historia (§7).
3. La placa responde ESTADO con esa `sesion`. Los CREDITO siguientes la llevan y su `ultima_seq` es la del CONECTAR o posterior.
4. Con el primer CREDITO válido el PC tiene crédito y puede enviar audio.
5. Si pasan 100 ms sin ESTADO, o si llega un CREDITO de otra sesión, vuelve al paso 2 (con la misma sesión o una nueva; una nueva es lo más simple).
6. El PC puede enviar PING periódicos para medir la latencia y detectar que la placa dejó de responder.

## 9. Ejemplos completos

Cada ejemplo muestra la carga, la trama antes de COBS (cabecera, carga, CRC) y los bytes que viajan por el enlace. Todos están también en `tests/vectores/`.

**SET_BANDA** `seq` = `0x0102`: banda 1 (medios-graves, pico), 250 Hz, −3,5 dB (−350 = `0xFEA2`), Q = 1,414 (`0x0586`):

```text
carga : 01 01 FA 00 A2 FE 86 05
trama : 02 02 01 08 00 01 01 FA 00 A2 FE 86 05 F8 C0          (CRC = 0xC0F8)
enlace: 05 02 02 01 08 04 01 01 FA 07 A2 FE 86 05 F8 C0 00
```

**ACK** de la placa (`seq` = `0x0201`) confirmando la anterior con OK, y un NACK por RANGO (`seq` = `0x0202`) de la trama `0x0103`:

```text
ACK   trama : 85 01 02 04 00 02 01 02 00 A7 4D
      enlace: 05 85 01 02 04 04 02 01 02 03 A7 4D 00
NACK  trama : 85 02 02 04 00 03 01 02 01 47 E3
      enlace: 05 85 02 02 04 07 03 01 02 01 47 E3 00
```

**SET_VOLUMEN** 75 %, sin bypass, `seq` = 3:

```text
trama : 03 03 00 02 00 4B 00 F2 DB
enlace: 03 03 03 02 02 02 4B 03 F2 DB 00
```

**SILENCIO** activo, `seq` = 4: enlace `03 04 04 02 01 04 01 A6 A6 00`.

**PRESET** guardar en el 4, `seq` = 5: enlace `03 05 05 02 02 05 01 04 B5 55 00`.

**PING** con `marca` = `0x12345678`, `seq` = 6, y su **PONG** (`seq` = `0x0010`, reloj de la placa 1 000 000 µs):

```text
PING  trama : 06 06 00 04 00 78 56 34 12 6A 14
      enlace: 03 06 06 02 04 07 78 56 34 12 6A 14 00
PONG  trama : 81 10 00 08 00 78 56 34 12 40 42 0F 00 2B 24
      enlace: 03 81 10 02 08 08 78 56 34 12 40 42 0F 03 2B 24 00
```

**CONECTAR** con `sesion` = `0xCAFE0001`, `seq` = 0, y el primer **CREDITO** (`seq` = `0x0200`): límite 103680 (`0x019500`, 18 bloques de 5760 B), nada recibido, última trama procesada la 0:

```text
CONECTAR trama : 07 00 00 04 00 01 00 FE CA 04 91
         enlace: 02 07 01 02 04 02 01 05 FE CA 04 91 00
CREDITO  trama : 82 00 02 0E 00 01 00 FE CA 00 95 01 00 00 00 00 00 00 00 BA 2B
         enlace: 02 82 03 02 0E 02 01 03 FE CA 03 95 01 01 01 01 01 01 01 03 BA 2B 00
```

**ALARMA** búfer vacío, tercera vez, `seq` = `0x0203`: enlace `05 84 03 02 05 03 01 03 01 01 03 F0 42 00`.

**ESTADO** por omisión (Plano, volumen 50 %, preset 0, sesión `0xCAFE0001`), `seq` = 1:

```text
carga : 03 00 32 00 01 00 FE CA 00 77 01 00 80 16 00 95 01 00 80 CA 00 00 05
        00 50 00 00 00 C3 02   01 FA 00 00 00 E8 03   01 E8 03 00 00 E8 03
        01 A0 0F 00 00 E8 03   02 10 27 00 00 C3 02
trama : 83 01 00 3A 00 <carga> 30 34
enlace: 03 83 01 02 3A 02 03 02 32 02 01 03 FE CA 03 77 01 03 80 16 03 95 01 03
        80 CA 01 02 05 02 50 01 01 05 C3 02 01 FA 01 01 06 E8 03 01 E8 03 01 06
        E8 03 01 A0 0F 01 06 E8 03 02 10 27 01 05 C3 02 30 34 00
```

**AUDIO** de silencio (5760 ceros), `seq` = 7: la trama sin COBS empieza `01 07 00 80 16 00 00 …` y en el enlace ocupa 5769 bytes: `03 01 07 03 80 16 01 01 01 …` y termina en `… 01 01 03 9D A1 00`. Un bloque sin ningún cero (todo `0x55`) ocupa 5791 bytes, el máximo.

**Formato de la carga de AUDIO.** 1920 muestras intercaladas (izquierda, derecha), cada una un entero de 24 bits con signo en complemento a dos, 3 bytes little endian: la muestra −1 es `FF FF FF`, la escala completa positiva `FF FF 7F` (8 388 607) y la negativa `00 00 80` (−8 388 608).

## 10. Vectores dorados

`tests/ref_protocolo/generar_vectores.py` los genera con la implementación independiente en Python (determinista: semillas fijas de un xorshift32). Se regeneran con

```text
python tests/ref_protocolo/generar_vectores.py
```

y `pytest tests/ref_protocolo` falla si los del repositorio no son exactamente los que genera. Los bytes van en hexadecimal en minúsculas, sin separadores.

| Archivo | Contenido |
| --- | --- |
| `crc16.json` | `parametros` del CRC y `casos`: `{datos, crc}` (`crc` numérico) |
| `cobs.json` | `casos`: `{entrada, salida}`, `salida` sin el `00` final |
| `mensajes.json` | `validos`: `{nombre, tipo, codigo, seq, campos, carga, trama}` con los campos de §4 y la trama tal como viaja; `invalidos`: `{nombre, codigo, seq, carga, trama, resultado}` con `resultado` ∈ {`rango`, `longitud`, `desconocido`} |
| `flujo.json` | `flujos`: `{nombre, bytes, tramas, errores}`: un flujo con basura y errores, las tramas que debe entregar el receptor de §6 (sin COBS: cabecera + carga + CRC) y sus cuatro contadores al final, con capacidad 1771 |
| `creditos.json` | `escenarios`: listas de eventos `iniciar {sesion, enviados}`, `enviada {seq, audio}`, `credito {sesion, limite, recibidos, ultima_seq}`; tras cada uno, el `sincronizado` y el `disponible` que debe dar el algoritmo de §7 |

Una implementación nueva (la de C#) debe: armar cada `trama` válida a partir de sus `campos` byte a byte, decodificar cada `trama` a los mismos `campos`, rechazar cada inválida con su `resultado`, entregar exactamente las `tramas` de cada flujo (alimentándolo de una vez y por trozos) con los mismos contadores, y reproducir cada escenario de créditos.
