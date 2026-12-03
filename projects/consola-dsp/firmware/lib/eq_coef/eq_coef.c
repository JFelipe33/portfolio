/*
 * Coeficientes del ecualizador (ver eq_coef.h). Corre en el PROCPU y en el PC; usa
 * double y libm, que la ruta dura del APPCPU no usa.
 */

#include "eq_coef/eq_coef.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

#define PI 3.14159265358979323846

/* ---- Ajustes --------------------------------------------------------------------- */

void eq_ajustes_por_omision(struct eq_ajustes *aj)
{
	memset(aj, 0, sizeof(*aj));
	(void)eq_preset_aplicar(0u, aj);
	aj->volumen_pct = CONSOLA_VOLUMEN_DEF_PCT;
}

static uint32_t limitar_u32(uint32_t v, uint32_t min, uint32_t max, unsigned int *corregidos)
{
	if (v < min) {
		(*corregidos)++;
		return min;
	}
	if (v > max) {
		(*corregidos)++;
		return max;
	}
	return v;
}

unsigned int eq_ajustes_limitar(struct eq_ajustes *aj)
{
	unsigned int corregidos = 0u;

	for (unsigned int i = 0; i < CONSOLA_NUM_BANDAS; i++) {
		const struct consola_banda_def *def = &consola_bandas[i];
		struct eq_banda *b = &aj->banda[i];
		int32_t g = b->ganancia_cdb;

		b->f0_hz = limitar_u32(b->f0_hz, def->f0_min_hz, def->f0_max_hz, &corregidos);
		b->q_mil = limitar_u32(b->q_mil, def->q_min_mil, def->q_max_mil, &corregidos);
		if (g > CONSOLA_GANANCIA_MAX_CDB) {
			g = CONSOLA_GANANCIA_MAX_CDB;
		} else if (g < -CONSOLA_GANANCIA_MAX_CDB) {
			g = -CONSOLA_GANANCIA_MAX_CDB;
		}
		/* Al paso más cercano (simétrico para negativos). */
		int32_t medio = CONSOLA_GANANCIA_PASO_CDB / 2;
		int32_t pasos = (g >= 0) ? (g + medio) / CONSOLA_GANANCIA_PASO_CDB
					 : -((-g + medio) / CONSOLA_GANANCIA_PASO_CDB);

		g = pasos * CONSOLA_GANANCIA_PASO_CDB;
		if (g != b->ganancia_cdb) {
			corregidos++;
			b->ganancia_cdb = g;
		}
	}
	if (aj->volumen_pct > CONSOLA_VOLUMEN_MAX_PCT) {
		aj->volumen_pct = CONSOLA_VOLUMEN_MAX_PCT;
		corregidos++;
	}
	return corregidos;
}

/* ---- Fórmulas RBJ ------------------------------------------------------------------ */

void eq_rbj(enum consola_tipo_banda tipo, double f0_hz, double ganancia_db, double q,
	    double fs_hz, struct eq_biquad *out)
{
	const double A = pow(10.0, ganancia_db / 40.0);
	const double w0 = 2.0 * PI * f0_hz / fs_hz;
	const double cw = cos(w0);
	const double alfa = sin(w0) / (2.0 * q);
	double b0, b1, b2, a0, a1, a2;

	switch (tipo) {
	case CONSOLA_BANDA_SHELF_BAJO: {
		const double k = 2.0 * sqrt(A) * alfa;

		b0 = A * ((A + 1.0) - (A - 1.0) * cw + k);
		b1 = 2.0 * A * ((A - 1.0) - (A + 1.0) * cw);
		b2 = A * ((A + 1.0) - (A - 1.0) * cw - k);
		a0 = (A + 1.0) + (A - 1.0) * cw + k;
		a1 = -2.0 * ((A - 1.0) + (A + 1.0) * cw);
		a2 = (A + 1.0) + (A - 1.0) * cw - k;
		break;
	}
	case CONSOLA_BANDA_SHELF_ALTO: {
		const double k = 2.0 * sqrt(A) * alfa;

		b0 = A * ((A + 1.0) + (A - 1.0) * cw + k);
		b1 = -2.0 * A * ((A - 1.0) + (A + 1.0) * cw);
		b2 = A * ((A + 1.0) + (A - 1.0) * cw - k);
		a0 = (A + 1.0) - (A - 1.0) * cw + k;
		a1 = 2.0 * ((A - 1.0) - (A + 1.0) * cw);
		a2 = (A + 1.0) - (A - 1.0) * cw - k;
		break;
	}
	case CONSOLA_BANDA_PICO:
	default:
		b0 = 1.0 + alfa * A;
		b1 = -2.0 * cw;
		b2 = 1.0 - alfa * A;
		a0 = 1.0 + alfa / A;
		a1 = -2.0 * cw;
		a2 = 1.0 - alfa / A;
		break;
	}
	out->b0 = b0 / a0;
	out->b1 = b1 / a0;
	out->b2 = b2 / a0;
	out->a1 = a1 / a0;
	out->a2 = a2 / a0;
}

/* ---- Cuantización ----------------------------------------------------------------- */

/* round(v · 2^bits) si cabe en int32. */
static int a_fijo(double v, int bits, int32_t *out)
{
	double r = nearbyint(ldexp(v, bits));

	if (r > (double)INT32_MAX || r < (double)INT32_MIN) {
		return -1;
	}
	*out = (int32_t)r;
	return 0;
}

int eq_cuantizar(const struct eq_biquad *d, int32_t q[DSP_NUM_COEF], uint8_t *desplaz)
{
	/* Cota del acumulador del APPCPU (ver dsp.h): con esta suma no puede desbordar. */
	double suma = fabs(d->b0) + fabs(d->b1) + fabs(d->b2) + fabs(d->a1) + fabs(d->a2);

	if (suma >= (double)(1 << (DSP_GUARDA + 2))) {
		return -1;
	}
	if (a_fijo(d->a1, 30, &q[DSP_A1]) != 0 || a_fijo(d->a2, 30, &q[DSP_A2]) != 0) {
		return -1;
	}
	for (int s = 0; s <= DSP_DESPLAZ_MAX; s++) {
		if (a_fijo(d->b0, 30 - s, &q[DSP_B0]) == 0 &&
		    a_fijo(d->b1, 30 - s, &q[DSP_B1]) == 0 &&
		    a_fijo(d->b2, 30 - s, &q[DSP_B2]) == 0) {
			*desplaz = (uint8_t)s;
			return 0;
		}
	}
	return -1;
}

/* ---- Preamplificación ------------------------------------------------------------- */

/*
 * Por qué así (S6, RTA): en el PROCPU el double es emulado y la versión con cos() y
 * exp() por punto costaba unos 22 ms estimados, más que el plazo de coef. Ahora:
 *  - la respuesta se escribe en φ = sin²(ω/2) (Audio EQ Cookbook):
 *        |H|² = (S_b² − 4·P_b·φ + 16·b0·b2·φ²) / (S_a² − 4·P_a·φ + 16·a2·φ²)
 *    con S = suma de coeficientes y P = c0·c1 + 4·c0·c2 + c1·c2, así que no hace falta
 *    ninguna función trascendente por punto;
 *  - φ de la rejilla fija se calcula una vez por fs (eq_preamp_preparar);
 *  - cada punto se evalúa en float, con la FPU del PROCPU. Los coeficientes de los
 *    polinomios se calculan en double: S y P se cancelan casi del todo en graves y
 *    en float se perdería esa diferencia; el polinomio ya no cancela.
 *  - la sección áurea busca en φ, que es monótona en f: converge al mismo máximo.
 * Los coeficientes RBJ siguen en double (pocas operaciones, ≤ 1 LSB de Q2.30).
 */
struct poli_h2 {
	float n0, n1, n2, d0, d1, d2;
};

static void poli_de_biquad(const struct eq_biquad *d, struct poli_h2 *p)
{
	const double sb = d->b0 + d->b1 + d->b2;
	const double sa = 1.0 + d->a1 + d->a2;

	p->n0 = (float)(sb * sb);
	p->n1 = (float)(-4.0 * (d->b0 * d->b1 + 4.0 * d->b0 * d->b2 + d->b1 * d->b2));
	p->n2 = (float)(16.0 * d->b0 * d->b2);
	p->d0 = (float)(sa * sa);
	p->d1 = (float)(-4.0 * (d->a1 + 4.0 * d->a2 + d->a1 * d->a2));
	p->d2 = (float)(16.0 * d->a2);
}

/*
 * M(φ): el mayor |H|² entre los tramos de la cadena (tras la banda 1, tras la 2, …),
 * y nunca menos que 1 (la entrada misma).
 */
static float max_tramos2(const struct poli_h2 p[], unsigned int n, float phi)
{
	float acumulada = 1.0f;
	float m = 1.0f;

	for (unsigned int b = 0; b < n; b++) {
		acumulada *= (p[b].n0 + phi * (p[b].n1 + phi * p[b].n2)) /
			     (p[b].d0 + phi * (p[b].d1 + phi * p[b].d2));
		if (acumulada > m) {
			m = acumulada;
		}
	}
	return m;
}

/* Máximo de M entre φ_a y φ_b (φ_a < φ_b) por sección áurea. */
static float refinar(const struct poli_h2 p[], unsigned int n, float a, float b)
{
	const float phi_aurea = 0.618034f; /* (√5 − 1)/2 */
	float x1 = b - phi_aurea * (b - a);
	float x2 = a + phi_aurea * (b - a);
	float m1 = max_tramos2(p, n, x1);
	float m2 = max_tramos2(p, n, x2);

	for (int i = 0; i < CONSOLA_PREAMP_ITERACIONES; i++) {
		if (m1 < m2) {
			a = x1;
			x1 = x2;
			m1 = m2;
			x2 = a + phi_aurea * (b - a);
			m2 = max_tramos2(p, n, x2);
		} else {
			b = x2;
			x2 = x1;
			m2 = m1;
			x1 = b - phi_aurea * (b - a);
			m1 = max_tramos2(p, n, x1);
		}
	}
	return (m1 > m2) ? m1 : m2;
}

static double sin2_medio(double f, double fs)
{
	const double s = sin(PI * f / fs);

	return s * s;
}

/* φ de la rejilla fija, para la fs con que se preparó (un solo hilo la usa: coef). */
static float rejilla_phi[CONSOLA_PREAMP_PUNTOS];
static double rejilla_fs;

void eq_preamp_preparar(double fs_hz)
{
	const double f_min = CONSOLA_PREAMP_F_MIN_HZ;
	const double f_max = 0.5 * fs_hz;
	const double r = pow(f_max / f_min, 1.0 / (CONSOLA_PREAMP_PUNTOS - 1));
	double f = f_min;

	for (unsigned int k = 0; k + 1u < CONSOLA_PREAMP_PUNTOS; k++) {
		rejilla_phi[k] = (float)sin2_medio(f, fs_hz);
		f *= r;
	}
	/* El último punto es Nyquist exacto (φ = 1), sin el redondeo de los productos. */
	rejilla_phi[CONSOLA_PREAMP_PUNTOS - 1] = 1.0f;
	rejilla_fs = fs_hz;
}

double eq_ganancia_cadena_max(const struct eq_biquad bandas[], const double f0_hz[],
			      unsigned int n, double fs_hz)
{
	/*
	 * 1. Rejilla logarítmica de CONSOLA_PREAMP_PUNTOS frecuencias (de f_min a Nyquist,
	 *    ω = π, incluido: un shelf alto reforzado sigue subiendo hasta Nyquist y con
	 *    0,49·fs se perdían 0,034 dB) más la f0 de cada banda indicada: un pico angosto
	 *    (Q = 4) cae entre dos puntos de la rejilla y se perdían hasta 3,9 dB.
	 * 2. Los CONSOLA_PREAMP_REFINAR mayores máximos locales se refinan por sección
	 *    áurea entre sus vecinos: con bandas vecinas el máximo puede no estar en
	 *    ninguna f0, y el más alto en la rejilla no siempre es el más alto de verdad.
	 */
	float phi[CONSOLA_PREAMP_PUNTOS + CONSOLA_NUM_BANDAS];
	float m[CONSOLA_PREAMP_PUNTOS + CONSOLA_NUM_BANDAS];
	struct poli_h2 p[CONSOLA_NUM_BANDAS];
	unsigned int total = CONSOLA_PREAMP_PUNTOS;
	float max2 = 1.0f;

	if (n > CONSOLA_NUM_BANDAS) {
		n = CONSOLA_NUM_BANDAS;
	}
	if (rejilla_fs != fs_hz) {
		eq_preamp_preparar(fs_hz);
	}
	for (unsigned int b = 0; b < n; b++) {
		poli_de_biquad(&bandas[b], &p[b]);
	}
	memcpy(phi, rejilla_phi, sizeof(rejilla_phi));
	/* Inserta cada f0 en su lugar (φ crece con f; son a lo sumo CONSOLA_NUM_BANDAS). */
	for (unsigned int b = 0; f0_hz != NULL && b < n; b++) {
		const double g = f0_hz[b];
		unsigned int i = total;

		if (g <= CONSOLA_PREAMP_F_MIN_HZ || g >= 0.5 * fs_hz) {
			continue;
		}
		const float pg = (float)sin2_medio(g, fs_hz);

		while (i > 0u && phi[i - 1] > pg) {
			phi[i] = phi[i - 1];
			i--;
		}
		phi[i] = pg;
		total++;
	}
	for (unsigned int k = 0; k < total; k++) {
		m[k] = max_tramos2(p, n, phi[k]);
		if (m[k] > max2) {
			max2 = m[k];
		}
	}
	/* Refina los mayores máximos locales, de mayor a menor. */
	for (int ronda = 0; ronda < CONSOLA_PREAMP_REFINAR; ronda++) {
		int mejor = -1;

		for (unsigned int k = 0; k < total; k++) {
			const bool izq = (k == 0u) || m[k] >= m[k - 1];
			const bool der = (k + 1u == total) || m[k] >= m[k + 1];

			if (izq && der && m[k] > 1.0f && (mejor < 0 || m[k] > m[mejor])) {
				mejor = (int)k;
			}
		}
		if (mejor < 0) {
			break;
		}
		const unsigned int i = (unsigned int)mejor;
		const float r_max = refinar(p, n, phi[(i > 0u) ? i - 1u : 0u],
					    phi[(i + 1u < total) ? i + 1u : i]);

		if (r_max > max2) {
			max2 = r_max;
		}
		m[i] = 0.0f; /* ya refinado: la ronda siguiente toma el próximo */
	}
	return sqrt((double)max2);
}

double eq_preamp_lineal(double ganancia_max)
{
	/*
	 * Cualquier filtro, aunque solo atenúe, sobrepasa un poco su régimen estable cuando
	 * un seno empieza de golpe, y la música real llega a 0 dBFS: el margen se aplica
	 * siempre, también a la identidad, para que el nivel no salte al pasar de plano a
	 * no plano (CONSOLA_PREAMP_MARGEN_CDB).
	 */
	if (ganancia_max < 1.0) {
		ganancia_max = 1.0;
	}
	return 1.0 / (ganancia_max * pow(10.0, CONSOLA_PREAMP_MARGEN_CDB / 2000.0));
}

double eq_volumen_lineal(uint8_t pct)
{
	if (pct == 0u) {
		return 0.0;
	}
	if (pct > CONSOLA_VOLUMEN_MAX_PCT) {
		pct = CONSOLA_VOLUMEN_MAX_PCT;
	}
	double db = (CONSOLA_VOLUMEN_MIN_CDB / 100.0) * (double)(CONSOLA_VOLUMEN_MAX_PCT - pct) /
		    (double)(CONSOLA_VOLUMEN_MAX_PCT - 1);

	return pow(10.0, db / 20.0);
}

/* ---- Banco ----------------------------------------------------------------------- */

static dsp_ganancia_t ganancia_a_banco(double g)
{
#if CONSOLA_DSP_FLOAT
	return (float)g;
#else
	double r = nearbyint(ldexp(g, 31));

	return (r >= (double)DSP_Q31_UNO) ? DSP_Q31_UNO : (r <= 0.0 ? 0 : (int32_t)r);
#endif
}

int eq_banco_construir(const struct eq_ajustes *aj_entrada, struct dsp_banco *banco)
{
	struct eq_ajustes aj = *aj_entrada;
	struct eq_biquad d[CONSOLA_NUM_BANDAS];
	double f0[CONSOLA_NUM_BANDAS]; /* f0 de las bandas no planas (0 = no evaluar) */

	(void)eq_ajustes_limitar(&aj);
	for (unsigned int i = 0; i < CONSOLA_NUM_BANDAS; i++) {
		const bool plana = aj.bypass || aj.banda[i].ganancia_cdb == 0;

		f0[i] = plana ? 0.0 : (double)aj.banda[i].f0_hz;
		/*
		 * Una banda a 0 dB es la identidad exacta (1, 0, 0, 0, 0) y no la fórmula RBJ
		 * con b = a, que es la identidad solo en teoría: con polos casi sobre la unidad
		 * (graves) el redondeo de float32 se amplificaba unas 7700 veces en continua y
		 * con la entrada a escala completa saturaba. La respuesta es la misma, y como
		 * los estados del DF-I son la historia de la señal, cambiar luego a otros
		 * coeficientes no produce ningún salto adicional.
		 */
		if (plana) {
			d[i] = (struct eq_biquad){1.0, 0.0, 0.0, 0.0, 0.0};
		} else {
			eq_rbj(consola_bandas[i].tipo, (double)aj.banda[i].f0_hz,
			       aj.banda[i].ganancia_cdb / 100.0, aj.banda[i].q_mil / 1000.0,
			       (double)CONSOLA_FS_HZ, &d[i]);
		}
#if CONSOLA_DSP_FLOAT
		banco->coef[i][DSP_B0] = (float)d[i].b0;
		banco->coef[i][DSP_B1] = (float)d[i].b1;
		banco->coef[i][DSP_B2] = (float)d[i].b2;
		banco->coef[i][DSP_A1] = (float)d[i].a1;
		banco->coef[i][DSP_A2] = (float)d[i].a2;
		banco->desplaz[i] = 0u;
#else
		if (eq_cuantizar(&d[i], banco->coef[i], &banco->desplaz[i]) != 0) {
			return -1;
		}
#endif
	}
	banco->preamp = ganancia_a_banco(
		eq_preamp_lineal(eq_ganancia_cadena_max(d, f0, CONSOLA_NUM_BANDAS, CONSOLA_FS_HZ)));
	banco->volumen = aj.silencio ? ganancia_a_banco(0.0)
				     : ganancia_a_banco(eq_volumen_lineal(aj.volumen_pct));
	return 0;
}
