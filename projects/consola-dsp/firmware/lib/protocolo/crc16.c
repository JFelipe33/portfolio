/*
 * CRC-16/CCITT-FALSE sin tabla (ver crc16.h).
 *
 * Un paso por byte: con x = (crc >> 8) ^ byte y luego x ^= x >> 4, el resto de
 * dividir x·2^16 entre 0x1021 es (x << 12) ^ (x << 5) ^ x. Es la forma conocida del
 * algoritmo bit a bit para este polinomio; las pruebas la comparan con la versión bit
 * a bit y con la referencia en Python.
 */

#include "protocolo/crc16.h"

uint16_t proto_crc16_actualizar(uint16_t crc, const uint8_t *datos, size_t n)
{
	for (size_t i = 0; i < n; i++) {
		uint16_t x = (uint16_t)((crc >> 8) ^ datos[i]);

		x ^= (uint16_t)(x >> 4);
		crc = (uint16_t)((crc << 8) ^ (x << 12) ^ (x << 5) ^ x);
	}
	return crc;
}

uint16_t proto_crc16(const uint8_t *datos, size_t n)
{
	return proto_crc16_actualizar(PROTO_CRC16_INICIAL, datos, n);
}
