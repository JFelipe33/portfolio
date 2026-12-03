/*
 * Exporta lo que calcula la biblioteca (coeficientes y bloques procesados) para que
 * tests/ref/ lo compare contra una referencia independiente en Python (scipy).
 *
 * Uso: exportar_dsp <archivo.json>
 *
 * Por qué así y no al revés (Python genera, C compara): la referencia debe ser
 * independiente del código probado. Aquí C solo declara las entradas (parámetros,
 * tonos, ruido de un generador congruencial con semilla fija) y escribe sus salidas;
 * Python recalcula desde las mismas entradas con sus propias fórmulas y decide. El
 * archivo es reproducible: las mismas fuentes dan el mismo JSON.
 *
 * Contenido:
 *   coeficientes  cada banda en todo su rango (f0 × ganancia × Q) por la ruta real
 *                 (eq_banco_construir), con el desplazamiento de los numeradores
 *   barrido       por preset, 9 tonos de 50 Hz a 16 kHz a −6 dBFS, el tramo estable
 *   ruido         ruido blanco por los dos canales con varias configuraciones
 *   cambio_banco  ruido con un cambio de banco a mitad (estados conservados)
 */

#include "config/consola_config.h"
#include "dsp/dsp.h"
#include "eq_coef/eq_coef.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define N CONSOLA_MUESTRAS_POR_BLOQUE
#define C CONSOLA_CANALES
#define PI 3.14159265358979323846

/* Rejilla de coeficientes. */
#define PUNTOS_F0 25
static const uint32_t q_picos_mil[] = {500, 700, 1000, 1400, 2000, 2800, 3500, 4000};

/* Barrido: 9 tonos de 50 Hz a 16 kHz, 50 bloques (0,5 s), se exportan los 10 últimos. */
#define TONOS 9
#define BLOQUES_TONO 50
#define BLOQUES_EXPORTADOS 10
#define AMPLITUD_TONO 16384 /* −6 dBFS */

/* Ruido: 50 bloques por configuración. */
#define BLOQUES_RUIDO 50
#define AMPLITUD_RUIDO 16384

/* Cambio de banco: 40 bloques, cambio al empezar el 20. */
#define BLOQUES_CAMBIO 40
#define BLOQUE_DEL_CAMBIO 20

static FILE *f;
static struct dsp_estado st;
static struct dsp_banco banco;
static int16_t entrada[N * C];
static int32_t salida[N * C];

static void escribir_coef(dsp_coef_t c)
{
#if CONSOLA_DSP_FLOAT
	fprintf(f, "%.9g", (double)c);
#else
	fprintf(f, "%ld", (long)c);
#endif
}

static double ganancia_real(dsp_ganancia_t g)
{
#if CONSOLA_DSP_FLOAT
	return (double)g;
#else
	return ldexp((double)g, -31);
#endif
}

static void construir(const struct eq_ajustes *aj)
{
	if (eq_banco_construir(aj, &banco) != 0) {
		fprintf(stderr, "eq_banco_construir falló\n");
		exit(1);
	}
}

/* Estado inicial con las ganancias del banco ya puestas: sin la rampa de arranque, el
 * sistema es lineal e invariante desde la primera muestra (fácil de comparar). */
static void arrancar(void)
{
	dsp_iniciar(&st);
	st.preamp_actual = banco.preamp;
	st.volumen_actual = banco.volumen;
}

static void escribir_ajustes(const struct eq_ajustes *aj)
{
	fprintf(f, "[");
	for (unsigned int b = 0; b < CONSOLA_NUM_BANDAS; b++) {
		fprintf(f, "%s[%lu, %ld, %lu]", b ? ", " : "", (unsigned long)aj->banda[b].f0_hz,
			(long)aj->banda[b].ganancia_cdb, (unsigned long)aj->banda[b].q_mil);
	}
	fprintf(f, "]");
}

static void escribir_lista_i32(const int32_t *v, size_t n, size_t paso)
{
	fprintf(f, "[");
	for (size_t i = 0; i < n; i++) {
		fprintf(f, "%s%ld", i ? "," : "", (long)v[i * paso]);
	}
	fprintf(f, "]");
}

static void escribir_lista_i16(const int16_t *v, size_t n, size_t paso)
{
	fprintf(f, "[");
	for (size_t i = 0; i < n; i++) {
		fprintf(f, "%s%d", i ? "," : "", v[i * paso]);
	}
	fprintf(f, "]");
}

/* ---- Coeficientes ------------------------------------------------------------------- */

static void exportar_coeficientes(void)
{
	struct eq_ajustes aj;
	int primero = 1;

	fprintf(f, "\"coeficientes\": [\n");
	for (unsigned int b = 0; b < CONSOLA_NUM_BANDAS; b++) {
		const struct consola_banda_def *def = &consola_bandas[b];
		unsigned int nq = (def->tipo == CONSOLA_BANDA_PICO)
					  ? (unsigned int)(sizeof(q_picos_mil) / sizeof(q_picos_mil[0]))
					  : 1u;

		for (int k = 0; k < PUNTOS_F0; k++) {
			uint32_t f0 = (uint32_t)lround(
				def->f0_min_hz *
				pow((double)def->f0_max_hz / def->f0_min_hz, k / (PUNTOS_F0 - 1.0)));

			for (int32_t g = -CONSOLA_GANANCIA_MAX_CDB; g <= CONSOLA_GANANCIA_MAX_CDB;
			     g += CONSOLA_GANANCIA_PASO_CDB) {
				for (unsigned int iq = 0; iq < nq; iq++) {
					uint32_t q = (def->tipo == CONSOLA_BANDA_PICO)
							     ? q_picos_mil[iq]
							     : CONSOLA_Q_SHELF_MIL;

					eq_ajustes_por_omision(&aj);
					aj.banda[b] = (struct eq_banda){f0, g, q};
					construir(&aj);
					fprintf(f, "%s{\"banda\": %u, \"f0\": %lu, \"g\": %ld, \"q\": %lu, "
						   "\"desplaz\": %u, \"c\": [",
						primero ? "" : ",\n", b, (unsigned long)f0, (long)g,
						(unsigned long)q, banco.desplaz[b]);
					for (int i = 0; i < DSP_NUM_COEF; i++) {
						if (i) {
							fprintf(f, ", ");
						}
						escribir_coef(banco.coef[b][i]);
					}
					fprintf(f, "]}");
					primero = 0;
				}
			}
		}
	}
	fprintf(f, "\n],\n");
}

/* ---- Barrido de tonos por preset ------------------------------------------------- */

static void exportar_barrido(void)
{
	struct eq_ajustes aj;

	fprintf(f, "\"barrido\": [\n");
	for (unsigned int p = 0; p < EQ_NUM_PRESETS; p++) {
		eq_ajustes_por_omision(&aj);
		(void)eq_preset_aplicar(p, &aj);
		aj.volumen_pct = 100u;
		construir(&aj);
		fprintf(f, "%s{\"nombre\": \"%s\", \"ajustes\": ", p ? ",\n" : "",
			eq_presets[p].nombre);
		escribir_ajustes(&aj);
		fprintf(f, ", \"preamp\": %.17g, \"volumen\": %.17g, \"amplitud\": %d, \"tonos\": [",
			ganancia_real(banco.preamp), ganancia_real(banco.volumen), AMPLITUD_TONO);
		for (int t = 0; t < TONOS; t++) {
			double ft = 50.0 * pow(16000.0 / 50.0, t / (TONOS - 1.0));
			static int32_t tramo[BLOQUES_EXPORTADOS * N];

			arrancar();
			for (int blq = 0; blq < BLOQUES_TONO; blq++) {
				for (unsigned int n = 0; n < N; n++) {
					double fase = 2.0 * PI * ft * (double)(blq * N + n) / CONSOLA_FS_HZ;
					int16_t s = (int16_t)lround(AMPLITUD_TONO * sin(fase));

					for (unsigned int c = 0; c < C; c++) {
						entrada[n * C + c] = s;
					}
				}
				dsp_procesar_bloque(&st, &banco, entrada, salida);
				int k = blq - (BLOQUES_TONO - BLOQUES_EXPORTADOS);

				if (k >= 0) {
					for (unsigned int n = 0; n < N; n++) {
						tramo[k * N + n] = salida[n * C];
					}
				}
			}
			fprintf(f, "%s{\"f\": %.17g, \"inicio\": %d, \"saturaciones\": %lu, \"salida\": ",
				t ? ",\n  " : "\n  ", ft, (BLOQUES_TONO - BLOQUES_EXPORTADOS) * N,
				(unsigned long)st.saturaciones);
			escribir_lista_i32(tramo, BLOQUES_EXPORTADOS * N, 1);
			fprintf(f, "}");
		}
		fprintf(f, "]}");
	}
	fprintf(f, "\n],\n");
}

/* ---- Ruido -------------------------------------------------------------------------- */

static uint32_t lcg = 1u;

static int16_t ruido(void)
{
	lcg = lcg * 1664525u + 1013904223u;
	/* 16 bits altos, uniformes en [−AMPLITUD, AMPLITUD). */
	return (int16_t)(((int32_t)(lcg >> 16) - 32768) * AMPLITUD_RUIDO / 32768);
}

static void exportar_ruido_config(const char *nombre, const struct eq_ajustes *aj, int coma)
{
	static int16_t ent[BLOQUES_RUIDO * N * C];
	static int32_t sal[BLOQUES_RUIDO * N * C];

	construir(aj);
	arrancar();
	for (int blq = 0; blq < BLOQUES_RUIDO; blq++) {
		for (unsigned int i = 0; i < N * C; i++) {
			ent[blq * N * C + i] = ruido();
		}
		dsp_procesar_bloque(&st, &banco, &ent[blq * N * C], &sal[blq * N * C]);
	}
	fprintf(f, "%s{\"nombre\": \"%s\", \"ajustes\": ", coma ? ",\n" : "", nombre);
	escribir_ajustes(aj);
	fprintf(f, ", \"preamp\": %.17g, \"volumen\": %.17g, \"saturaciones\": %lu",
		ganancia_real(banco.preamp), ganancia_real(banco.volumen),
		(unsigned long)st.saturaciones);
	for (unsigned int c = 0; c < C; c++) {
		fprintf(f, ",\n  \"entrada_%u\": ", c);
		escribir_lista_i16(&ent[c], BLOQUES_RUIDO * N, C);
		fprintf(f, ",\n  \"salida_%u\": ", c);
		escribir_lista_i32(&sal[c], BLOQUES_RUIDO * N, C);
	}
	fprintf(f, "}");
}

static void exportar_ruido(void)
{
	struct eq_ajustes aj;

	fprintf(f, "\"ruido\": [\n");
	for (unsigned int p = 0; p < EQ_NUM_PRESETS; p++) {
		eq_ajustes_por_omision(&aj);
		(void)eq_preset_aplicar(p, &aj);
		aj.volumen_pct = 100u;
		exportar_ruido_config(eq_presets[p].nombre, &aj, p != 0u);
	}
	/* Extremos: todo al máximo con Q mínima, todo al mínimo con Q máxima, y la banda de
	 * graves en su frecuencia más baja (polos casi sobre la unidad: el peor caso
	 * numérico de un DF-I). Volumen a mitad para probar también la ganancia. */
	eq_ajustes_por_omision(&aj);
	for (unsigned int b = 0; b < CONSOLA_NUM_BANDAS; b++) {
		aj.banda[b].ganancia_cdb = CONSOLA_GANANCIA_MAX_CDB;
		aj.banda[b].q_mil = consola_bandas[b].q_min_mil;
	}
	aj.volumen_pct = 100u;
	exportar_ruido_config("todo_+12", &aj, 1);
	for (unsigned int b = 0; b < CONSOLA_NUM_BANDAS; b++) {
		aj.banda[b].ganancia_cdb = -CONSOLA_GANANCIA_MAX_CDB;
		aj.banda[b].q_mil = consola_bandas[b].q_max_mil;
	}
	aj.volumen_pct = 50u;
	exportar_ruido_config("todo_-12", &aj, 1);
	eq_ajustes_por_omision(&aj);
	aj.banda[0] = (struct eq_banda){consola_bandas[0].f0_min_hz, CONSOLA_GANANCIA_MAX_CDB,
					CONSOLA_Q_SHELF_MIL};
	aj.volumen_pct = 100u;
	exportar_ruido_config("graves_en_f0_minima", &aj, 1);
	fprintf(f, "\n],\n");
}

/* ---- Muestreo de la preamplificación ---------------------------------------------- */

/* Frecuencias donde la rejilla logarítmica sola quedaba más lejos del pico (revisión S2). */
static const uint32_t f0_dificiles[] = {63, 7963, 15525, 16000};

static void escribir_preamp(const struct eq_ajustes *aj, int *primero)
{
	construir(aj);
	fprintf(f, "%s{\"ajustes\": ", *primero ? "" : ",\n");
	escribir_ajustes(aj);
	fprintf(f, ", \"preamp\": %.17g}", ganancia_real(banco.preamp));
	*primero = 0;
}

/*
 * Ajustes y la preamplificación que eligió C, para que Python la compare con el
 * máximo verdadero de la curva (rejilla densa):
 *   - cada banda sola a +12 dB, en PUNTOS_F0 frecuencias de su rango más las difíciles
 *     que caigan en él, con Q mínima, por omisión y máxima (los shelf, Q fija);
 *   - 60 combinaciones pseudoaleatorias de las 5 bandas (ganancia, f0 y Q en rango).
 */
static void exportar_preamp_muestreo(void)
{
	struct eq_ajustes aj;
	int primero = 1;

	fprintf(f, "\"preamp_muestreo\": [\n");
	for (unsigned int b = 0; b < CONSOLA_NUM_BANDAS; b++) {
		const struct consola_banda_def *def = &consola_bandas[b];
		const uint32_t qs[] = {def->q_min_mil, def->q_def_mil, def->q_max_mil};
		const unsigned int nq = (def->tipo == CONSOLA_BANDA_PICO) ? 3u : 1u;
		const unsigned int nf =
			PUNTOS_F0 + (unsigned int)(sizeof(f0_dificiles) / sizeof(f0_dificiles[0]));

		for (unsigned int k = 0; k < nf; k++) {
			uint32_t f0;

			if (k < PUNTOS_F0) {
				f0 = (uint32_t)lround(def->f0_min_hz *
						      pow((double)def->f0_max_hz / def->f0_min_hz,
							  k / (PUNTOS_F0 - 1.0)));
			} else {
				f0 = f0_dificiles[k - PUNTOS_F0];
				if (f0 < def->f0_min_hz || f0 > def->f0_max_hz) {
					continue;
				}
			}
			for (unsigned int iq = 0; iq < nq; iq++) {
				eq_ajustes_por_omision(&aj);
				aj.banda[b] = (struct eq_banda){f0, CONSOLA_GANANCIA_MAX_CDB, qs[iq]};
				escribir_preamp(&aj, &primero);
			}
		}
	}
	lcg = 4242u;
	for (int k = 0; k < 60; k++) {
		eq_ajustes_por_omision(&aj);
		for (unsigned int b = 0; b < CONSOLA_NUM_BANDAS; b++) {
			const struct consola_banda_def *def = &consola_bandas[b];
			/* Tres sorteos uniformes en [0, 1) a partir del generador del ruido. */
			double u1 = (ruido() + AMPLITUD_RUIDO) / (2.0 * AMPLITUD_RUIDO);
			double u2 = (ruido() + AMPLITUD_RUIDO) / (2.0 * AMPLITUD_RUIDO);
			double u3 = (ruido() + AMPLITUD_RUIDO) / (2.0 * AMPLITUD_RUIDO);
			int32_t pasos = 2 * CONSOLA_GANANCIA_MAX_CDB / CONSOLA_GANANCIA_PASO_CDB;

			aj.banda[b].ganancia_cdb = -CONSOLA_GANANCIA_MAX_CDB +
						   CONSOLA_GANANCIA_PASO_CDB * (int32_t)(u1 * (pasos + 1));
			aj.banda[b].f0_hz = (uint32_t)lround(
				def->f0_min_hz * pow((double)def->f0_max_hz / def->f0_min_hz, u2));
			aj.banda[b].q_mil = (uint32_t)lround(
				def->q_min_mil * pow((double)def->q_max_mil / def->q_min_mil, u3));
		}
		escribir_preamp(&aj, &primero);
	}
	fprintf(f, "\n],\n");
}

/* ---- Cambio de banco a mitad --------------------------------------------------------- */

static void exportar_cambio_banco(void)
{
	static int16_t ent[BLOQUES_CAMBIO * N * C];
	static int32_t sal[BLOQUES_CAMBIO * N * C];
	struct eq_ajustes aj_a;
	struct eq_ajustes aj_b;
	struct dsp_banco banco_a;
	struct dsp_banco banco_b;

	eq_ajustes_por_omision(&aj_a);
	(void)eq_preset_aplicar(2u, &aj_a); /* Graves+ */
	aj_a.volumen_pct = 100u;
	aj_b = aj_a;
	(void)eq_preset_aplicar(3u, &aj_b); /* Brillante, y volumen distinto */
	aj_b.volumen_pct = 80u;
	construir(&aj_a);
	banco_a = banco;
	construir(&aj_b);
	banco_b = banco;

	banco = banco_a;
	arrancar();
	lcg = 777u;
	for (int blq = 0; blq < BLOQUES_CAMBIO; blq++) {
		const struct dsp_banco *bk = (blq < BLOQUE_DEL_CAMBIO) ? &banco_a : &banco_b;

		for (unsigned int i = 0; i < N * C; i++) {
			ent[blq * N * C + i] = ruido();
		}
		dsp_procesar_bloque(&st, bk, &ent[blq * N * C], &sal[blq * N * C]);
	}
	fprintf(f, "\"cambio_banco\": {\"bloque_del_cambio\": %d, \"ajustes_a\": ",
		BLOQUE_DEL_CAMBIO);
	escribir_ajustes(&aj_a);
	fprintf(f, ", \"ajustes_b\": ");
	escribir_ajustes(&aj_b);
	fprintf(f, ",\n \"preamp_a\": %.17g, \"volumen_a\": %.17g, \"preamp_b\": %.17g, "
		   "\"volumen_b\": %.17g, \"saturaciones\": %lu,\n \"entrada\": ",
		ganancia_real(banco_a.preamp), ganancia_real(banco_a.volumen),
		ganancia_real(banco_b.preamp), ganancia_real(banco_b.volumen),
		(unsigned long)st.saturaciones);
	escribir_lista_i16(ent, BLOQUES_CAMBIO * N, C);
	fprintf(f, ",\n \"salida\": ");
	escribir_lista_i32(sal, BLOQUES_CAMBIO * N, C);
	fprintf(f, "}\n");
}

int main(int argc, char **argv)
{
	if (argc != 2) {
		fprintf(stderr, "uso: %s <archivo.json>\n", argv[0]);
		return 2;
	}
	f = fopen(argv[1], "w");
	if (f == NULL) {
		perror(argv[1]);
		return 1;
	}
	fprintf(f, "{\"variante\": \"%s\", \"fs\": %d, \"n_bloque\": %d,\n",
		CONSOLA_DSP_FLOAT ? "float" : "q31", CONSOLA_FS_HZ, N);
	fprintf(f, "\"preamp_puntos\": %d, \"preamp_f_min\": %d, \"preamp_margen_cdb\": %d,\n",
		CONSOLA_PREAMP_PUNTOS, CONSOLA_PREAMP_F_MIN_HZ, CONSOLA_PREAMP_MARGEN_CDB);
	fprintf(f, "\"rampa_bajada\": %d,\n", CONSOLA_RAMPA_BAJADA_MUESTRAS);
	fprintf(f, "\"preamp_refinar\": %d, \"preamp_iteraciones\": %d,\n", CONSOLA_PREAMP_REFINAR,
		CONSOLA_PREAMP_ITERACIONES);
	fprintf(f, "\"tipos\": [");
	for (unsigned int b = 0; b < CONSOLA_NUM_BANDAS; b++) {
		fprintf(f, "%s%d", b ? ", " : "", (int)consola_bandas[b].tipo);
	}
	fprintf(f, "],\n");
	exportar_coeficientes();
	exportar_barrido();
	exportar_ruido();
	exportar_preamp_muestreo();
	exportar_cambio_banco();
	fprintf(f, "}\n");
	if (fclose(f) != 0) {
		perror(argv[1]);
		return 1;
	}
	return 0;
}
