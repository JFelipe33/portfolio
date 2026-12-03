/*
 * Las pruebas del DSP generan su entrada en 16 bits (así las cuentas esperadas siguen
 * siendo `entrada · 2^16`) y la empaquetan al PCM de 24 bits que lee dsp_procesar_bloque.
 * La prueba dsp.entrada_de_24_bits cubre los 8 bits bajos.
 */
#ifndef PRUEBAS_PCM24_H_
#define PRUEBAS_PCM24_H_

#include "dsp/dsp.h"

#define PCM24_MUESTRAS (CONSOLA_MUESTRAS_POR_BLOQUE * CONSOLA_CANALES)

static inline const uint8_t *pcm24_de16(const int16_t *e)
{
	static uint8_t b[PCM24_MUESTRAS * CONSOLA_BYTES_POR_MUESTRA];

	if (e == NULL) {
		return NULL;
	}
	dsp_s16_a_s24(e, PCM24_MUESTRAS, b);
	return b;
}

static inline void dsp_bloque16(struct dsp_estado *st, const struct dsp_banco *banco,
				const int16_t *entrada, int32_t *salida)
{
	dsp_procesar_bloque(st, banco, pcm24_de16(entrada), salida);
}

static inline void dsp_bloque16_n(struct dsp_estado *st, const struct dsp_banco *banco,
				  const int16_t *entrada, int32_t *salida, uint32_t n)
{
	dsp_procesar_bloque_n(st, banco, pcm24_de16(entrada), salida, n);
}

#endif /* PRUEBAS_PCM24_H_ */
