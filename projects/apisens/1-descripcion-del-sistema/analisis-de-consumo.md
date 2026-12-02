# Análisis de consumo

Estimación del consumo de cada parte del sistema a partir de las hojas de datos de los componentes. Sirve como referencia para un prototipo más avanzado que funcione con batería.

## Datos de las hojas de datos

| Componente | Dato | Valor | Fuente |
|---|---|---|---|
| ESP32-C6 | Radio IEEE 802.15.4 recibiendo (CPU en reposo) | 74 mA | ESP32-C6 Datasheet v1.6, tabla 5-9 (3,3 V, 25 °C) |
| ESP32-C6 | Radio 802.15.4 transmitiendo a 20 dBm (pico) | 305 mA | Ídem |
| ESP32-C6 | Radio 802.15.4 transmitiendo a 0 dBm (pico) | 119 mA | Ídem |
| ESP32-C6 | Light-sleep / Deep-sleep | 180 µA / 7 µA | Ídem, tabla 5-11 |
| Raspberry Pi Zero 2 W | Consumo típico de la placa sola en uso | 350 mA a 5 V | Documentación oficial de Raspberry Pi, tabla «Typical power requirements» |
| Raspberry Pi Zero 2 W | Fuente recomendada | 5 V, 2,5 A | Product brief |
| HX711 | Operación normal / apagado | < 1,5 mA / < 1 µA | Datasheet de Avia Semiconductor |
| DS18B20 | Durante la conversión / en espera | 1–1,5 mA / 0,75–1 µA | Datasheet de Maxim (Analog Devices) |
| DS18B20 | Tiempo de conversión a 12 bits | 750 ms máx. | Ídem |

## Supuestos

- **Radio siempre encendida.** Los nodos y el RCP son routers Thread, así que la radio pasa casi todo el tiempo escuchando (74 mA).
- **Transmisión.** Los nodos transmiten a 20 dBm (`CONFIG_OPENTHREAD_DEFAULT_TX_POWER=20`). Se estima que transmiten el 1 % del tiempo, con consultas cada 5 s y mensajes propios de la red.
- **DS18B20.** Una conversión de 750 ms cada 2 s, con el consumo máximo de 1,5 mA.
- **Celda de carga.** Se supone un puente de 1 kΩ alimentado a unos 3 V por el HX711, unos 3 mA. Es un valor típico, no de las cuatro hojas de datos.
- **Fuera del cálculo.** El regulador, el chip USB y el LED de las placas de desarrollo. Para el consumo a 5 V se supone un regulador lineal, en el que entra la misma corriente que sale.

## Estimación del prototipo actual

| Parte | Corriente a 3,3 V | Potencia a 3,3 V | Potencia a la entrada de 5 V |
|---|---|---|---|
| Nodo de temperatura (ESP32-C6 + DS18B20) | ≈ 77 mA | ≈ 0,25 W | ≈ 0,38 W |
| Nodo de peso (ESP32-C6 + HX711 + celda) | ≈ 81 mA | ≈ 0,27 W | ≈ 0,40 W |
| RCP (ESP32-C6) | ≈ 76 mA | ≈ 0,25 W | ≈ 0,38 W |
| Raspberry Pi Zero 2 W | — | — | ≈ 1,75 W |
| **Total** | | | **≈ 2,9 W (≈ 70 Wh por día)** |

**Observaciones:**
- La Raspberry consume alrededor del 60 % del total. Está conectada a la red eléctrica, así que eso no es un problema en este diseño.
- En los nodos, el consumo lo domina la radio escuchando, no los sensores: el DS18B20 y el HX711 suman menos de 5 mA.
- Con la radio siempre encendida, un nodo de peso duraría cerca de un día con una batería de 2000 mAh. Por eso este prototipo usa alimentación USB.

## Nodo con batería (prototipo más avanzado)

Un nodo de colmena podría funcionar como dispositivo Thread dormido (*Sleepy End Device*), con este ciclo:

- Duerme en Light-sleep la mayor parte del tiempo (180 µA).
- Despierta cada 5 min para medir y enviar: unos 100 ms a unos 100 mA.
- Consulta brevemente a su router cada 30 s para recibir mensajes: unos 5 ms a 74 mA.
- Mientras duerme, apaga el HX711 y el DS18B20 (menos de 1 µA cada uno).

**Consumo promedio estimado:** 0,23 mA, unas 350 veces menos que el nodo actual. Una batería de 2000 mAh duraría alrededor de un año, sin contar las pérdidas de la placa de desarrollo; una placa diseñada para el producto debe reducirlas.

En este diseño, la Raspberry y el RCP siguen conectados a la red eléctrica: el RCP debe mantener la radio encendida para atender a los nodos dormidos.
