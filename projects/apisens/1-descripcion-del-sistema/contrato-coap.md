# Contrato CoAP de los nodos

Recursos que ofrecen los nodos ESP32-C6. La Raspberry (`apisensd`) es el único cliente.

**Transporte:** CoAP sobre UDP 5684 con DTLS 1.2 (`TLS_PSK_WITH_AES_128_CCM_8`). La identidad PSK es `apisens-kit` y la clave es propia de cada kit; nunca se guarda en el repositorio. Cada cliente puede enviar 8 peticiones cada 10 s; si las supera, el nodo responde `4.29 Too Many Requests` e indica en Max-Age cuántos segundos debe esperar. Todas las cargas usan CBOR (Content-Format 60).

| Recurso | Nodo | Métodos | Carga | Comportamiento |
|---|---|---|---|---|
| `/env/temp` | Temperatura | GET, Observe | `{"t": float16}` en °C | Max-Age = 60 s menos la edad de la lectura. Responde `5.03` con el texto `no fresh reading` si no hay una lectura válida de menos de 60 s |
| `/env/weight` | Peso | GET, Observe | `{"w": float32}` en kg | Igual que `/env/temp`. Descarta valores fuera de −1 a 12 kg. No entrega datos mientras la báscula no esté calibrada |
| `/sys/health` | Ambos | GET, Observe (cada 60 s) | `{"batt", "rssi", "up", "hsfail", "ver"}` | Tiempo encendido, señal del enlace, handshakes DTLS fallidos y versión del firmware |
| `/act/alert` | Ambos | GET, PUT | `{"a": 0 \| 1}` | Enciende o apaga el parpadeo rojo del LED. El aviso caduca solo si la Raspberry deja de repetirlo |
| `/cal/zero` | Peso | GET, PUT | PUT `{"op": 1}` inicia y `{"op": 0}` cancela. GET devuelve el estado | Ajusta la tara solo si las 3 últimas ventanas de 10 s son estables: desviación ≤ 2,0 µV y deriva ≤ 1,5 µV. Se rinde a los 90 s y, en ese caso, conserva la tara anterior. El factor no cambia |
| `/cal/set` | Peso | PUT | `{"r0": float64, "k": float64}` | Guarda la tara y el factor en un solo registro de flash. Responde `4.00` a una carga inválida y `4.09` mientras hay un ajuste de cero en curso |

## Cálculo del peso

El HX711 entrega la lectura cruda `R` en microvoltios. Con la plataforma vacía se toma la tara `R0`. Con una masa conocida `m_ref` se toma `R_ref`. De ahí salen el factor y la masa:

```
k = (R_ref − R0) / m_ref          m = (R − R0) / k
```

## Ejemplos de carga

| Valor | Bytes en el aire |
|---|---|
| `{"t": 23.75}` | `A1 61 74 F9 4D F0` |
| `{"w": 1.0}` | `A1 61 77 FA 3F 80 00 00` |
| `{"a": 1}` | `A1 61 61 01` |
| `{"op": 1}` | `A1 62 6F 70 01` |
