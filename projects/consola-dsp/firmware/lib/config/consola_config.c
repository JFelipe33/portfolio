/*
 * Tabla de bandas del ecualizador: la única definición de CONSOLA_BANDAS_INIT.
 * Vive en un .c (y no como static const en el encabezado) para que haya una sola
 * copia en memoria y para comprobar aquí que la tabla tiene exactamente
 * CONSOLA_NUM_BANDAS filas: con una fila de más no compila por exceso de
 * inicializadores, y con una de menos la detiene la comprobación de abajo.
 */

#include "config/consola_config.h"

_Static_assert(sizeof((struct consola_banda_def[])CONSOLA_BANDAS_INIT) /
			       sizeof(struct consola_banda_def) ==
		       CONSOLA_NUM_BANDAS,
	       "CONSOLA_BANDAS_INIT no tiene CONSOLA_NUM_BANDAS filas");

const struct consola_banda_def consola_bandas[CONSOLA_NUM_BANDAS] = CONSOLA_BANDAS_INIT;
