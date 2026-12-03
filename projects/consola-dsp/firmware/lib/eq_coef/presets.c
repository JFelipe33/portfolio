/*
 * Presets de fábrica: el único lugar donde se definen (diseno.md §6). Los cuatro
 * del usuario se guardan en la flash con settings (S4).
 *
 * Cómo se eligieron (criterios usuales de ecualización, sin pretensión de "sonido"):
 *   Plano      todo a 0 dB en las frecuencias por omisión: la cadena es la identidad.
 *   Voz        quita graves que no aportan a la voz (−6 dB bajo 80 Hz, −2 dB en
 *              250 Hz) y sube la presencia, donde está la inteligibilidad (+2 dB en
 *              1 kHz, +4 dB en 3 kHz).
 *   Graves+    +6 dB de shelf bajo en 80 Hz y +2 dB en 250 Hz con Q ancha.
 *   Brillante  +2 dB en 4 kHz y +6 dB de shelf alto en 10 kHz.
 * Todos los valores están dentro de los rangos de la tabla de bandas y en pasos de 0,5 dB.
 */

#include "eq_coef/eq_coef.h"

#include <stddef.h>

/* Frecuencia, ganancia en centésimas de dB, Q en milésimas. */
#define BANDA(f, g, q) {(f), (g), (q)}
#define SHELF CONSOLA_Q_SHELF_MIL
#define Q1 CONSOLA_Q_PICO_DEF_MIL

const struct eq_preset eq_presets[EQ_NUM_PRESETS] = {
	{"Plano",
	 {BANDA(80, 0, SHELF), BANDA(250, 0, Q1), BANDA(1000, 0, Q1), BANDA(4000, 0, Q1),
	  BANDA(10000, 0, SHELF)}},
	{"Voz",
	 {BANDA(80, -600, SHELF), BANDA(250, -200, Q1), BANDA(1000, 200, Q1),
	  BANDA(3000, 400, Q1), BANDA(10000, 0, SHELF)}},
	{"Graves+",
	 {BANDA(80, 600, SHELF), BANDA(250, 200, 700), BANDA(1000, 0, Q1), BANDA(4000, 0, Q1),
	  BANDA(10000, 0, SHELF)}},
	{"Brillante",
	 {BANDA(80, 0, SHELF), BANDA(250, 0, Q1), BANDA(1000, 0, Q1), BANDA(4000, 200, Q1),
	  BANDA(10000, 600, SHELF)}},
};

int eq_preset_aplicar(unsigned int i, struct eq_ajustes *aj)
{
	if (i >= EQ_NUM_PRESETS) {
		return -1;
	}
	for (unsigned int b = 0; b < CONSOLA_NUM_BANDAS; b++) {
		aj->banda[b] = eq_presets[i].banda[b];
	}
	return 0;
}
