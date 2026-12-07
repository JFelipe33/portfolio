# Pruebas

Probamos la biblioteca `firmware/lib` en el PC, sin la placa, de dos maneras. `scripts/verificar_todo.py` ejecuta todas las pruebas.

| Carpeta | Qué prueba |
|---|---|
| `config/`, `dsp/`, `protocolo/`, `ringbuf/` | Los casos en C. Se compilan con gcc (normal, con AddressSanitizer y con ThreadSanitizer) y también como ztest en `native_sim` |
| `ref/` | Una referencia independiente en Python y scipy: compara la salida del DSP en C con filtros calculados en doble precisión |
| `ref_protocolo/` | Una implementación del protocolo en Python, escrita solo a partir de `protocolo.md`, que genera los vectores dorados |
| `vectores/` | Los vectores dorados: tramas y escenarios de créditos que el C y el C# deben reproducir exactamente |
| `salidas/` | Lo que generan las herramientas: RTA, simulación de créditos, gráfica de los presets y tonos de prueba |
| `marco/`, `comun/`, `ztest/` | El pequeño marco que permite correr la misma batería con gcc y con ztest |

Si cambiamos el protocolo, regeneramos los vectores con `python tests/ref_protocolo/generar_vectores.py`.
