/* Tono de prueba por tabla (ver generador.h). */

#include "dsp/generador.h"

#include <math.h>

static uint32_t mcd(uint32_t a, uint32_t b)
{
	while (b != 0u) {
		const uint32_t r = a % b;

		a = b;
		b = r;
	}
	return a;
}

int gen_tono_iniciar(struct gen_tono *g, uint32_t f_hz, uint32_t fs_hz, int16_t amplitud)
{
	const double pi = 3.14159265358979323846;

	if (f_hz == 0u || fs_hz == 0u) {
		return -1;
	}
	const uint32_t largo = fs_hz / mcd(f_hz, fs_hz);

	if (largo > GEN_TABLA_MAX) {
		return -1;
	}
	for (uint32_t k = 0; k < largo; k++) {
		const double v = (double)amplitud * sin(2.0 * pi * (double)f_hz * k / fs_hz);

		g->tabla[k] = (int16_t)lround(v);
	}
	g->largo = largo;
	g->fase = 0;
	return 0;
}

CONSOLA_RUTA_DURA void gen_tono_bloque(struct gen_tono *g, int16_t *salida, uint32_t n_tramas,
				       uint32_t canales)
{
	uint32_t fase = g->fase;

	for (uint32_t n = 0; n < n_tramas; n++) {
		const int16_t v = g->tabla[fase];

		for (uint32_t c = 0; c < canales; c++) {
			salida[n * canales + c] = v;
		}
		fase = (fase + 1u == g->largo) ? 0u : fase + 1u;
	}
	g->fase = fase;
}

CONSOLA_RUTA_DURA void gen_tono_bloque24(struct gen_tono *g, uint8_t *salida, uint32_t n_tramas,
					 uint32_t canales)
{
	uint32_t fase = g->fase;

	for (uint32_t n = 0; n < n_tramas; n++) {
		const uint32_t v = (uint32_t)(int32_t)g->tabla[fase] << 8; /* 16 → 24 bits */

		for (uint32_t c = 0; c < canales; c++) {
			uint8_t *m = &salida[(n * canales + c) * 3u];

			m[0] = (uint8_t)v;
			m[1] = (uint8_t)(v >> 8);
			m[2] = (uint8_t)(v >> 16);
		}
		fase = (fase + 1u == g->largo) ? 0u : fase + 1u;
	}
	g->fase = fase;
}
