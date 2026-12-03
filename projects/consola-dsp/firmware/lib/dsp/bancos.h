/*
 * bancos: qué banco de coeficientes usa el APPCPU y cuál puede reescribir el PROCPU
 * (REQ-03, diseno.md §6, firmware/common/compartida.h).
 *
 * Hay BANCOS_N = 3 bancos: el activo (lo último publicado), el visto (el que usa el
 * bloque en curso) y uno libre, el único que se reescribe. Es un patrón de Dekker con
 * seq_cst (memw en Xtensa): el lector publica `visto` y vuelve a leer `activo`; el
 * escritor publica `activo` y después lee `visto`. Así el escritor nunca elige el
 * banco que el lector confirmó y ningún bloque mezcla coeficientes.
 *
 * Por qué está en la biblioteca y no en audio.c / coef.c: para probarlo en el PC con
 * hilos realmente paralelos y ThreadSanitizer (tests/dsp/casos_bancos.c).
 */
#ifndef BANCOS_H_
#define BANCOS_H_

#include <stdatomic.h>
#include <stdint.h>

#include "config/consola_config.h"

#define BANCOS_N 3u

/* Lector (APPCPU, al empezar cada bloque): índice del banco que puede usar entero. */
static CONSOLA_EN_LINEA uint32_t bancos_tomar(_Atomic uint32_t *activo, _Atomic uint32_t *visto)
{
	uint32_t idx;

	/* Si el escritor publicó otro banco entre medias, el leído podría estar
	 * reescribiéndose: se toma el nuevo. En la práctica no da más de una vuelta.
	 */
	do {
		idx = atomic_load_explicit(activo, memory_order_seq_cst);
		atomic_store_explicit(visto, idx, memory_order_seq_cst);
	} while (atomic_load_explicit(activo, memory_order_seq_cst) != idx);
	return idx;
}

/* Escritor (único escritor de `activo`): banco que no es ni el activo ni el visto. */
static CONSOLA_EN_LINEA uint32_t bancos_libre(_Atomic uint32_t *activo, _Atomic uint32_t *visto)
{
	const uint32_t a = atomic_load_explicit(activo, memory_order_relaxed);
	const uint32_t v = atomic_load_explicit(visto, memory_order_seq_cst);
	uint32_t i = 0u;

	while (i == a || i == v) {
		i++;
	}
	return i; /* < BANCOS_N: excluye a lo sumo dos de tres */
}

/*
 * Escritor: publica el banco ya escrito. seq_cst y no solo release: además de dejar
 * el banco completo visible antes que el índice, ordena esta escritura antes de la
 * próxima lectura de `visto` en bancos_libre (la otra mitad del Dekker).
 */
static CONSOLA_EN_LINEA void bancos_publicar(_Atomic uint32_t *activo, uint32_t banco)
{
	atomic_store_explicit(activo, banco, memory_order_seq_cst);
}

#endif /* BANCOS_H_ */
