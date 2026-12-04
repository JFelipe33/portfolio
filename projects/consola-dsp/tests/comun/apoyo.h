/*
 * Utilidades que solo usan las pruebas: copiar bloques al búfer circular, pasar PCM de
 * 24 bits a enteros y de 16 bits a Q31, y codificar COBS de un bloque. Antes estaban en
 * la biblioteca del firmware, pero el firmware no las usa: escribe y lee el búfer sin
 * copiar (reservar/confirmar, mirar/liberar), pasa el audio tal como llega y codifica
 * las tramas por partes.
 */

#ifndef PRUEBAS_APOYO_H_
#define PRUEBAS_APOYO_H_

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "protocolo/cobs.h"
#include "ringbuf/ringbuf.h"

/* ---- Búfer circular ------------------------------------------------------------- */

/* Copia hasta `n` bloques contiguos; devuelve cuántos cupieron. */
static inline uint32_t rb_escribir(struct consola_rb *rb, const void *bloques, uint32_t n)
{
	const uint8_t *origen = bloques;
	uint32_t hechos = 0u;

	while (hechos < n) {
		void *destino = consola_rb_reservar(rb);

		if (destino == NULL) {
			break;
		}
		memcpy(destino, origen + (size_t)hechos * rb->bytes_por_bloque, rb->bytes_por_bloque);
		(void)consola_rb_confirmar(rb);
		hechos++;
	}
	return hechos;
}

/* Copia hasta `n` bloques en `destino`; devuelve cuántos había. */
static inline uint32_t rb_leer(struct consola_rb *rb, void *destino, uint32_t n)
{
	uint8_t *dst = destino;
	uint32_t hechos = 0u;

	while (hechos < n) {
		const void *origen = consola_rb_mirar(rb);

		if (origen == NULL) {
			break;
		}
		memcpy(dst + (size_t)hechos * rb->bytes_por_bloque, origen, rb->bytes_por_bloque);
		(void)consola_rb_liberar(rb);
		hechos++;
	}
	return hechos;
}

static inline uint32_t rb_bytes_libres(const struct consola_rb *rb)
{
	return consola_rb_libres(rb) * rb->bytes_por_bloque;
}

/* ---- PCM ------------------------------------------------------------------------ */

/* Muestras de 24 bits (int32 en −2^23 … 2^23 − 1) a 3 bytes little endian, y al revés. */
static inline void pcm_a_bytes(const int32_t *muestras, size_t n, uint8_t *bytes)
{
	for (size_t i = 0; i < n; i++) {
		const uint32_t u = (uint32_t)muestras[i];

		bytes[3u * i] = (uint8_t)u;
		bytes[3u * i + 1u] = (uint8_t)(u >> 8);
		bytes[3u * i + 2u] = (uint8_t)(u >> 16);
	}
}

static inline void bytes_a_pcm(const uint8_t *bytes, size_t n, int32_t *muestras)
{
	for (size_t i = 0; i < n; i++) {
		const uint32_t u = (uint32_t)bytes[3u * i] | ((uint32_t)bytes[3u * i + 1u] << 8) |
				   ((uint32_t)bytes[3u * i + 2u] << 16);

		muestras[i] = (int32_t)(u ^ 0x800000u) - 0x800000; /* signo desde el bit 23 */
	}
}

/* Q31 a 24 bits empaquetados (se descartan los 8 bits bajos, sin redondeo). */
static inline void q31_a_s24(int32_t x, uint8_t *p)
{
	const uint32_t u = (uint32_t)x;

	p[0] = (uint8_t)(u >> 8);
	p[1] = (uint8_t)(u >> 16);
	p[2] = (uint8_t)(u >> 24);
}

static inline int32_t s16_a_q31(int16_t x)
{
	return (int32_t)((uint32_t)(int32_t)x << 16);
}

/* `n` muestras de 16 bits a 24 bits empaquetados (x · 2^8). */
static inline void s16_a_s24(const int16_t *x, size_t n, uint8_t *salida)
{
	for (size_t i = 0; i < n; i++) {
		q31_a_s24(s16_a_q31(x[i]), &salida[3u * i]);
	}
}

/* Q31 a 16 bits con redondeo al más cercano y saturación. */
static inline int16_t q31_a_s16(int32_t x)
{
	int64_t r = ((int64_t)x + (1 << 15)) >> 16;

	return (int16_t)(r > INT16_MAX ? INT16_MAX : r);
}

/* ---- COBS ----------------------------------------------------------------------- */

/* Un bloque completo con el codificador por partes del firmware (sin el 0x00 final). */
static inline size_t cobs_codificar(const uint8_t *entrada, size_t n, uint8_t *salida, size_t cap)
{
	struct proto_cobs_cod c;

	proto_cobs_cod_iniciar(&c, salida, cap);
	proto_cobs_cod_agregar(&c, entrada, n);
	return proto_cobs_cod_terminar(&c);
}

#endif /* PRUEBAS_APOYO_H_ */
