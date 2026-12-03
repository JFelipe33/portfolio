/*
 * CRC-16 de las tramas del enlace con el PC.
 *
 * Variante: CRC-16/CCITT-FALSE (en el catálogo de Greg Cook, "reveng", se llama
 * CRC-16/IBM-3740):
 *   ancho 16, polinomio 0x1021 (x^16 + x^12 + x^5 + 1), valor inicial 0xFFFF,
 *   sin reflejar la entrada ni la salida, xor final 0x0000.
 *   Valor de comprobación: CRC("123456789" en ASCII) = 0x29B1.
 *
 * Por qué esta: detecta todos los errores de 1, 2 y 3 bits y todas las ráfagas de
 * hasta 16 bits en tramas mucho más largas que las nuestras (2653 B), está en todas
 * las bibliotecas (System.IO.Hashing no la trae, pero se escribe en diez líneas de C#)
 * y no necesita reflejar bits. Se calcula sin tabla, con la forma de un byte por paso
 * para el polinomio 0x1021 (unas diez operaciones por byte, sin 512 B de tabla).
 */

#ifndef CONSOLA_CRC16_H_
#define CONSOLA_CRC16_H_

#include <stddef.h>
#include <stdint.h>

#define PROTO_CRC16_INICIAL 0xFFFFu
#define PROTO_CRC16_COMPROBACION 0x29B1u /* CRC de "123456789" */

/* Continúa un CRC con `n` bytes más (empezar con PROTO_CRC16_INICIAL). */
uint16_t proto_crc16_actualizar(uint16_t crc, const uint8_t *datos, size_t n);

/* CRC de un bloque completo. */
uint16_t proto_crc16(const uint8_t *datos, size_t n);

#endif /* CONSOLA_CRC16_H_ */
