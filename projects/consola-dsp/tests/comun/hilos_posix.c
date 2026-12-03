/*
 * comun/hilos.h sobre pthreads (nivel gcc, PC).
 */

#define _POSIX_C_SOURCE 200809L

#include "comun/hilos.h"

#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>

static void *trampolin(void *p)
{
	const struct prueba_hilo *h = p;

	h->fn(h->arg);
	return NULL;
}

void prueba_hilos(unsigned int n, const struct prueba_hilo hilos[])
{
	pthread_t id[PRUEBA_HILOS_MAX];

	if (n == 0u || n > PRUEBA_HILOS_MAX) {
		fprintf(stderr, "prueba_hilos: %u hilos fuera de rango\n", n);
		abort();
	}
	for (unsigned int i = 0; i < n; i++) {
		/* El cast quita const solo para pasar por la firma de pthread; no se escribe. */
		if (pthread_create(&id[i], NULL, trampolin, (void *)&hilos[i]) != 0) {
			/* Sin hilos la prueba no tiene sentido: se aborta en vez de dar un verde falso. */
			fprintf(stderr, "no se pudieron crear los hilos de prueba\n");
			abort();
		}
	}
	for (unsigned int i = 0; i < n; i++) {
		pthread_join(id[i], NULL);
	}
}

void prueba_ceder(void)
{
	sched_yield();
}
