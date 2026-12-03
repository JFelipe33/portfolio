/*
 * Procesamiento de un bloque (ver dsp.h para el porqué del diseño).
 *
 * Las constantes que necesitarían una división (1/N del bloque, el paso de la rampa de
 * silencio) se calculan en compilación: la ruta dura no divide.
 */

#include "dsp/dsp.h"

#include <stddef.h>
#include <string.h>

#define N_BLOQUE CONSOLA_MUESTRAS_POR_BLOQUE
#define N_CANALES CONSOLA_CANALES

/* El redondeo con >> supone desplazamiento aritmético de negativos (gcc lo garantiza). */
_Static_assert((-1 >> 1) == -1, "se necesita desplazamiento aritmético");

#define UNO DSP_Q31_UNO
#define CERO 0

/* 2^32 / n redondeado, para dividir por n con una multiplicación. */
#define RECIPROCO(n) ((int64_t)((((uint64_t)1 << 32) + (n) / 2u) / (n)))
#define RECIPROCO_BLOQUE RECIPROCO(N_BLOQUE)
#define RECIPROCO_BAJADA RECIPROCO(CONSOLA_RAMPA_BAJADA_MUESTRAS)
/* Paso de la rampa de silencio, redondeado hacia arriba: llega a 0 en exactamente
 * CONSOLA_RAMPA_SILENCIO_MUESTRAS pasos (el último se recorta). */
#define PASO_DESVANECER \
	((int32_t)(((int64_t)UNO + CONSOLA_RAMPA_SILENCIO_MUESTRAS - 1) / \
		   CONSOLA_RAMPA_SILENCIO_MUESTRAS))

static CONSOLA_EN_LINEA int32_t saturar(int64_t v, uint32_t *saturaciones)
{
	if (v > INT32_MAX) {
		(*saturaciones)++;
		return INT32_MAX;
	}
	if (v < INT32_MIN) {
		(*saturaciones)++;
		return INT32_MIN;
	}
	return (int32_t)v;
}

/* x · g, con g en [0, 1): el resultado nunca crece, no hace falta saturar. */
static CONSOLA_EN_LINEA int32_t por_ganancia(int32_t x, int32_t g)
{
	return (int32_t)(((int64_t)x * g + ((int64_t)1 << 30)) >> 31);
}

/*
 * Un paso del biquad DF-I. Productos Q2.30 × Q31 = Q61, cada uno >> DSP_GUARDA;
 * los numeradores vienen divididos por 2^s y se reescalan multiplicando la suma.
 *
 * Realimentación del error de segundo orden: guardo lo que se pierde al redondear la
 * salida a Q31 (e1, e2) y lo devuelvo al acumulador como 2·e1 − e2. Así el ruido de
 * redondeo pasa por (1 − z⁻¹)² antes de los polos. Hace falta a 96 kHz: un filtro de
 * graves en 20 Hz tiene los polos tan cerca de 1 que, sin esto, amplificaba ese ruido
 * hasta dejar la SNR en 86 dB; con esto vuelve a pasar de 90 dB. Cuesta unas pocas
 * sumas y desplazamientos por muestra.
 */
static CONSOLA_EN_LINEA int32_t biquad(const int32_t *c, uint8_t s, int32_t x, int32_t *x1, int32_t *x2,
			     int32_t *y1, int32_t *y2, int32_t *e1, int32_t *e2,
			     uint32_t *saturaciones)
{
	int64_t num = (((int64_t)c[DSP_B0] * x) >> DSP_GUARDA) +
		      (((int64_t)c[DSP_B1] * *x1) >> DSP_GUARDA) +
		      (((int64_t)c[DSP_B2] * *x2) >> DSP_GUARDA);
	int64_t acc = num * ((int64_t)1 << s) -
		      (((int64_t)c[DSP_A1] * *y1) >> DSP_GUARDA) -
		      (((int64_t)c[DSP_A2] * *y2) >> DSP_GUARDA) +
		      2 * (int64_t)*e1 - (int64_t)*e2;
	/* De Q(61 − guarda) a Q31, redondeando al más cercano. */
	const int desplazar = 30 - DSP_GUARDA;
	const int64_t yq = (acc + ((int64_t)1 << (desplazar - 1))) >> desplazar;
	int32_t y = saturar(yq, saturaciones);

	*e2 = *e1;
	/* El error de redondeo cabe en 27 bits; si saturó, no lo arrastro. */
	*e1 = (y == yq) ? (int32_t)(acc - yq * ((int64_t)1 << desplazar)) : 0;
	*x2 = *x1;
	*x1 = x;
	*y2 = *y1;
	*y1 = y;
	return y;
}

static CONSOLA_EN_LINEA int32_t entrada_a_muestra(const uint8_t *p)
{
	return dsp_s24_a_q31(p);
}

static CONSOLA_EN_LINEA int32_t muestra_a_salida(int32_t y)
{
	return y;
}

/* Rampa lineal de g0 a g1 en L muestras: g[n] = g0 + (g1 − g0)·(n + 1)/L, y g1 desde
 * la muestra L − 1 (L = N o CONSOLA_RAMPA_BAJADA_MUESTRAS). */
struct rampa {
	int32_t g0;
	int32_t g1;
	int64_t inc; /* (g1 − g0)/L en Q32 */
	int64_t acc;
	uint32_t largo;
};

static CONSOLA_EN_LINEA void rampa_iniciar(struct rampa *r, int32_t g0, int32_t g1, int corta)
{
	r->g0 = g0;
	r->g1 = g1;
	r->largo = corta ? CONSOLA_RAMPA_BAJADA_MUESTRAS : N_BLOQUE;
	/* Resta en 64 bits: con g0 y g1 cerca de los extremos, g1 - g0 no cabe en int32. */
	r->inc = ((int64_t)g1 - g0) * (corta ? RECIPROCO_BAJADA : RECIPROCO_BLOQUE);
	r->acc = 0;
}

/* Valor de la muestra n; desde la L-ésima es exactamente g1 (sin error acumulado). */
static CONSOLA_EN_LINEA int32_t rampa_valor(struct rampa *r, uint32_t n)
{
	if (n + 1u >= r->largo) {
		return r->g1;
	}
	r->acc += r->inc;
	return r->g0 + (int32_t)(r->acc >> 32);
}

static CONSOLA_EN_LINEA int32_t desvanecer_paso(int32_t d, int bajar)
{
	if (bajar) {
		return (d > PASO_DESVANECER) ? d - PASO_DESVANECER : 0;
	}
	return (d < UNO - PASO_DESVANECER) ? d + PASO_DESVANECER : UNO;
}


void dsp_iniciar(struct dsp_estado *st)
{
	memset(st, 0, sizeof(*st));
	st->preamp_actual = CERO;
	st->volumen_actual = CERO;
	st->desvanecer = UNO;
	for (int c = 0; c < N_CANALES; c++) {
		st->ultima_entrada[c] = CERO;
	}
}

#define COEF_UNO DSP_Q30_UNO
CONSOLA_RUTA_DURA void dsp_procesar_bloque(struct dsp_estado *st, const struct dsp_banco *banco,
					   const uint8_t *entrada, int32_t *salida)
{
	struct rampa preamp;
	struct rampa volumen;
	const int vacio = (entrada == NULL);
	/* La rampa de silencio solo cuesta mientras está en marcha. */
	const int con_desvanecer = vacio || st->desvanecer != UNO;

	if (vacio) {
		st->bloques_vacios++;
	}
	/* La preamplificación baja rápido y sube despacio (CONSOLA_RAMPA_BAJADA_MUESTRAS);
	 * el volumen va después de la cadena y siempre usa todo el bloque. */
	rampa_iniciar(&preamp, st->preamp_actual, banco->preamp,
		      banco->preamp < st->preamp_actual);
	/* SILENCIO: el objetivo del volumen es 0 (sin escalón: misma rampa del bloque). */
	const dsp_ganancia_t vol_objetivo = st->silenciar ? CERO : banco->volumen;

	rampa_iniciar(&volumen, st->volumen_actual, vol_objetivo, 0);

	for (uint32_t n = 0; n < N_BLOQUE; n++) {
		dsp_ganancia_t g_pre = rampa_valor(&preamp, n);
		dsp_ganancia_t g_vol = rampa_valor(&volumen, n);

		if (con_desvanecer) {
			st->desvanecer = desvanecer_paso(st->desvanecer, vacio);
			g_vol = por_ganancia(g_vol, st->desvanecer);
		}
		for (uint32_t c = 0; c < N_CANALES; c++) {
			dsp_muestra_t x;

			if (vacio) {
				x = st->ultima_entrada[c];
			} else {
				x = entrada_a_muestra(&entrada[(n * N_CANALES + c) * CONSOLA_BYTES_POR_MUESTRA]);
				st->ultima_entrada[c] = x;
			}
			x = por_ganancia(x, g_pre);
			for (uint32_t b = 0; b < CONSOLA_NUM_BANDAS; b++) {
				x = biquad(banco->coef[b], banco->desplaz[b], x, &st->x1[b][c],
					   &st->x2[b][c], &st->y1[b][c], &st->y2[b][c],
					   &st->e1[b][c], &st->e2[b][c], &st->saturaciones);
			}
			salida[n * N_CANALES + c] = muestra_a_salida(por_ganancia(x, g_vol));
		}
	}
	st->preamp_actual = banco->preamp;
	st->volumen_actual = vol_objetivo;
}
