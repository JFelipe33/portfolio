Protocolo con el PC: COBS, CRC-16, tramas y su especificación en protocolo.md.

| Archivo | Qué hace |
| --- | --- |
| `protocolo.md` | Especificación exacta de bytes (la referencia para el lado C#) |
| `crc16.h/.c` | CRC-16/CCITT-FALSE sin tabla |
| `cobs.h/.c` | COBS canónico: codificador por partes y decodificador de bloque |
| `protocolo.h/.c` | Tramas, mensajes con validación de rangos y decodificador por flujo de bytes |
| `creditos.h/.c` | Créditos acumulados: el límite de la placa y el algoritmo del PC |

Pruebas: `tests/protocolo/` (gcc y ztest), referencia independiente y generador de vectores en `tests/ref_protocolo/`, vectores dorados en `tests/vectores/`.
