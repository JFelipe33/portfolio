/*
 * Coeficientes del ecualizador: de los ajustes del usuario a un banco listo para el
 * APPCPU (struct dsp_banco).
 *
 * Por qué aquí y no en el APPCPU: las fórmulas usan seno, coseno, potencias y raíces
 * en doble precisión, demasiado caras para la ruta dura. Las calcula el PROCPU una vez
 * por cambio (la aplicación limita los cambios a 50 por segundo por control).
 *
 * - Fórmulas del Audio EQ Cookbook de Robert Bristow-Johnson (shelf bajo, pico, shelf
 *   alto), en double, normalizadas con a0 = 1.
 * - Cuantización a Q2.30 con redondeo al más cercano. Si un numerador no cabe
 *   (|b| ≥ 2, refuerzos grandes), los tres numeradores de esa banda se guardan
 *   divididos por 2^desplaz, con desplaz ≤ DSP_DESPLAZ_MAX = 2 (hasta 4; un shelf
 *   alto de +12 dB en 2 kHz tiene b1 ≈ −5,9). Ver dsp.h.
 * - Preamplificación automática: la mayor ganancia de la cadena, no solo la mayor
 *   ganancia de una banda. Se evalúa la respuesta acumulada tras cada banda en una
 *   rejilla logarítmica más la f0 de cada banda, se refinan los mayores máximos locales
 *   y se atenúa a la entrada lo que pase de 0 dB más un margen, para que ningún
 *   filtro intermedio sature. Con bandas vecinas
 *   reforzadas a la vez la curva sube más que cualquier banda sola: restar solo la
 *   mayor ganancia de una banda no bastaría. El margen se aplica a todo lo que no sea
 *   la identidad, porque hasta un filtro que solo atenúa sobrepasa un poco su régimen
 *   estable cuando un seno a escala completa empieza de golpe.
 * - Los ajustes que llegan del PC se limitan siempre a los rangos de la tabla de
 *   bandas (consola_config.h): el PROCPU no confía en el otro extremo.
 */

#ifndef CONSOLA_EQ_COEF_H_
#define CONSOLA_EQ_COEF_H_

#include <stdbool.h>
#include <stdint.h>

#include "config/consola_config.h"
#include "dsp/dsp.h"

/* Ajuste de una banda, en las unidades del protocolo. */
struct eq_banda {
	uint32_t f0_hz;
	int32_t ganancia_cdb; /* centésimas de dB */
	uint32_t q_mil;       /* milésimas */
};

/* Todo lo que el usuario controla. */
struct eq_ajustes {
	struct eq_banda banda[CONSOLA_NUM_BANDAS];
	uint8_t volumen_pct; /* 0–100 */
	bool silencio;
	bool bypass; /* ecualizador desactivado: la cadena es la identidad */
};

/* Biquad en doble precisión, normalizado (a0 = 1). */
struct eq_biquad {
	double b0, b1, b2, a1, a2;
};

/* Ajustes por omisión: preset Plano y CONSOLA_VOLUMEN_DEF_PCT. */
void eq_ajustes_por_omision(struct eq_ajustes *aj);

/*
 * Lleva cada valor a su rango (tabla de bandas) y redondea la ganancia al paso de
 * CONSOLA_GANANCIA_PASO_CDB. Devuelve cuántos campos tuvo que corregir.
 */
unsigned int eq_ajustes_limitar(struct eq_ajustes *aj);

/* Coeficientes RBJ de una banda. `q` adimensional (0,707 en los shelf). */
void eq_rbj(enum consola_tipo_banda tipo, double f0_hz, double ganancia_db, double q,
	    double fs_hz, struct eq_biquad *out);

/*
 * Cuantiza a Q2.30. Devuelve 0, o −1 si no cabe ni con desplaz = DSP_DESPLAZ_MAX
 * (no pasa dentro de los rangos de la tabla de bandas).
 */
int eq_cuantizar(const struct eq_biquad *d, int32_t q[DSP_NUM_COEF], uint8_t *desplaz);

/*
 * Mayor ganancia lineal de la cadena: máximo, sobre las frecuencias y sobre cada tramo
 * (tras la banda 1, tras la 2, …), de la respuesta acumulada. Se evalúa una rejilla
 * logarítmica de CONSOLA_PREAMP_PUNTOS más f0_hz[b] de cada banda (0 = no añadir;
 * f0_hz puede ser NULL), y los CONSOLA_PREAMP_REFINAR mayores máximos locales se
 * refinan por sección áurea (CONSOLA_PREAMP_ITERACIONES) entre sus vecinos.
 */
double eq_ganancia_cadena_max(const struct eq_biquad bandas[], const double f0_hz[],
			      unsigned int n, double fs_hz);

/*
 * Calcula una vez la rejilla fija de eq_ganancia_cadena_max para fs_hz (la llama sola
 * si cambia fs; coef la llama al arrancar, así ninguna orden paga ese costo).
 * No es reentrante: la usa un solo hilo.
 */
void eq_preamp_preparar(double fs_hz);

/*
 * Preamplificación lineal (< 1) para una ganancia máxima de la cadena:
 * 1 / (max(ganancia_max, 1) · margen). El margen se aplica siempre, también a la
 * identidad (plano o bypass): ver CONSOLA_PREAMP_MARGEN_CDB.
 */
double eq_preamp_lineal(double ganancia_max);

/* Volumen lineal: 0 % → 0; 1–100 % → −60 dB … 0 dB en línea recta en dB. */
double eq_volumen_lineal(uint8_t pct);

/* Ganancia de volumen en Q31 para el banco (0 si silencio o 0 %). */
dsp_ganancia_t eq_volumen_ganancia(uint8_t pct, bool silencio);

/*
 * Construye el banco completo a partir de los ajustes (que se limitan en una copia).
 * No toca banco->secuencia: la administran los tres bancos (lib/dsp/bancos.h).
 * Devuelve 0, o −1 si algún coeficiente no se pudo cuantizar.
 */
int eq_banco_construir(const struct eq_ajustes *aj, struct dsp_banco *banco);

/* ---- Presets de fábrica (presets.c) ------------------------------------------------ */

#define EQ_NUM_PRESETS CONSOLA_PRESETS_FABRICA

struct eq_preset {
	const char *nombre;
	struct eq_banda banda[CONSOLA_NUM_BANDAS];
};

extern const struct eq_preset eq_presets[EQ_NUM_PRESETS];

/* Copia las bandas del preset `i` en los ajustes; volumen, silencio y bypass no cambian. */
int eq_preset_aplicar(unsigned int i, struct eq_ajustes *aj);

#endif /* CONSOLA_EQ_COEF_H_ */
