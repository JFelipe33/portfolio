/*
 * Procesamiento de un bloque (ver dsp.h para el porqué del diseño).
 *
 * El bucle del bloque es uno solo; lo que cambia entre Q31 y float son las
 * primitivas de abajo (multiplicar por una ganancia, un paso de biquad, las
 * conversiones y el paso de las rampas). Las constantes que necesitarían una división
 * (1/N del bloque, el paso de la rampa de silencio) se calculan en compilación.
 */

#include "dsp/dsp.h"

#include <stddef.h>
#include <string.h>

#define N_BLOQUE CONSOLA_MUESTRAS_POR_BLOQUE
#define N_CANALES CONSOLA_CANALES

#if !CONSOLA_DSP_FLOAT
/* ===================================== Q31 ======================================== */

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
 */
static CONSOLA_EN_LINEA int32_t biquad(const int32_t *c, uint8_t s, int32_t x, int32_t *x1, int32_t *x2,
			     int32_t *y1, int32_t *y2, uint32_t *saturaciones)
{
	int64_t num = (((int64_t)c[DSP_B0] * x) >> DSP_GUARDA) +
		      (((int64_t)c[DSP_B1] * *x1) >> DSP_GUARDA) +
		      (((int64_t)c[DSP_B2] * *x2) >> DSP_GUARDA);
	int64_t acc = num * ((int64_t)1 << s) -
		      (((int64_t)c[DSP_A1] * *y1) >> DSP_GUARDA) -
		      (((int64_t)c[DSP_A2] * *y2) >> DSP_GUARDA);
	/* De Q(61 − guarda) a Q31, redondeando al más cercano. */
	const int desplazar = 30 - DSP_GUARDA;
	int32_t y = saturar((acc + ((int64_t)1 << (desplazar - 1))) >> desplazar, saturaciones);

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

#else
/* ===================================== float ====================================== */

#define UNO 1.0f
#define CERO 0.0f
#define INVERSO_BLOQUE (1.0f / (float)N_BLOQUE)
#define INVERSO_BAJADA (1.0f / (float)CONSOLA_RAMPA_BAJADA_MUESTRAS)
#define PASO_DESVANECER (1.0f / (float)CONSOLA_RAMPA_SILENCIO_MUESTRAS)
/* Mayor float menor que 1: el mismo techo que Q31. */
#define CASI_UNO 0.99999994f

static CONSOLA_EN_LINEA float saturar(float v, uint32_t *saturaciones)
{
	if (v > CASI_UNO) {
		(*saturaciones)++;
		return CASI_UNO;
	}
	if (v < -1.0f) {
		(*saturaciones)++;
		return -1.0f;
	}
	return v;
}

static CONSOLA_EN_LINEA float por_ganancia(float x, float g)
{
	return x * g;
}

static CONSOLA_EN_LINEA float biquad(const float *c, uint8_t s, float x, float *x1, float *x2, float *y1,
			   float *y2, uint32_t *saturaciones)
{
	(void)s;
	float y = saturar(c[DSP_B0] * x + c[DSP_B1] * *x1 + c[DSP_B2] * *x2 -
				  c[DSP_A1] * *y1 - c[DSP_A2] * *y2,
			  saturaciones);

	*x2 = *x1;
	*x1 = x;
	*y2 = *y1;
	*y1 = y;
	return y;
}

static CONSOLA_EN_LINEA float entrada_a_muestra(const uint8_t *p)
{
	/* 24 bits caben exactos en la mantisa de un float. */
	return (float)dsp_s24_a_q31(p) * (1.0f / 2147483648.0f);
}

static CONSOLA_EN_LINEA int32_t muestra_a_salida(float y)
{
	float v = y * 2147483648.0f;

	/* y ya está saturada a [-1, CASI_UNO]; el producto cabe en int32. */
	return (v >= 2147483647.0f) ? INT32_MAX : (int32_t)v;
}

struct rampa {
	float g0;
	float g1;
	float inc;
	uint32_t largo;
};

static CONSOLA_EN_LINEA void rampa_iniciar(struct rampa *r, float g0, float g1, int corta)
{
	r->g0 = g0;
	r->g1 = g1;
	r->largo = corta ? CONSOLA_RAMPA_BAJADA_MUESTRAS : N_BLOQUE;
	r->inc = (g1 - g0) * (corta ? INVERSO_BAJADA : INVERSO_BLOQUE);
}

static CONSOLA_EN_LINEA float rampa_valor(struct rampa *r, uint32_t n)
{
	return (n + 1u >= r->largo) ? r->g1 : r->g0 + r->inc * (float)(n + 1u);
}

/* Con float, 104 restas de 1/104 no dejan exactamente 0 (redondeo); se corta a medio
 * paso del extremo para llegar en el mismo número de muestras que la variante Q31. */
static CONSOLA_EN_LINEA float desvanecer_paso(float d, int bajar)
{
	if (bajar) {
		return (d > 1.5f * PASO_DESVANECER) ? d - PASO_DESVANECER : 0.0f;
	}
	return (d < UNO - 1.5f * PASO_DESVANECER) ? d + PASO_DESVANECER : UNO;
}

#endif

/* ================================ Común a los dos ================================== */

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

#if CONSOLA_DSP_FLOAT
#define COEF_UNO 1.0f
#else
#define COEF_UNO DSP_Q30_UNO
#endif
/* Biquad identidad (b0 = 1): las bandas de medición más allá de las del banco. */
/* Sin const a propósito: en RAM, no en la flash (ruta dura del APPCPU). */
static dsp_coef_t identidad[DSP_NUM_COEF] = {COEF_UNO, 0, 0, 0, 0};

void dsp_procesar_bloque(struct dsp_estado *st, const struct dsp_banco *banco,
			 const uint8_t *entrada, int32_t *salida)
{
	dsp_procesar_bloque_n(st, banco, entrada, salida, CONSOLA_NUM_BANDAS);
}

CONSOLA_RUTA_DURA void dsp_procesar_bloque_n(struct dsp_estado *st,
					     const struct dsp_banco *banco,
					     const uint8_t *entrada, int32_t *salida,
					     uint32_t n_bandas)
{
	const uint32_t n_total = n_bandas < DSP_BANDAS_MAX ? n_bandas : DSP_BANDAS_MAX;
	const uint32_t n_banco = n_total < CONSOLA_NUM_BANDAS ? n_total : CONSOLA_NUM_BANDAS;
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
	rampa_iniciar(&volumen, st->volumen_actual, banco->volumen, 0);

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
			for (uint32_t b = 0; b < n_banco; b++) {
				x = biquad(banco->coef[b], banco->desplaz[b], x, &st->x1[b][c],
					   &st->x2[b][c], &st->y1[b][c], &st->y2[b][c],
					   &st->saturaciones);
			}
			for (uint32_t b = n_banco; b < n_total; b++) {
				x = biquad(identidad, 0, x, &st->x1[b][c], &st->x2[b][c],
					   &st->y1[b][c], &st->y2[b][c], &st->saturaciones);
			}
			salida[n * N_CANALES + c] = muestra_a_salida(por_ganancia(x, g_vol));
		}
	}
	st->preamp_actual = banco->preamp;
	st->volumen_actual = banco->volumen;
}
