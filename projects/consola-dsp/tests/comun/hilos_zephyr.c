/*
 * comun/hilos.h sobre hilos de Zephyr (nivel ztest, native_sim).
 *
 * Todos los hilos tienen la misma prioridad expropiable, así k_yield() pasa el turno
 * al siguiente. En native_sim el tiempo solo avanza cuando el procesador está ocioso
 * y no hay expropiación en medio de un cálculo: un hilo solo cede donde llama a
 * prueba_ceder(). Por eso las pruebas ceden también cada pocos pasos (con una cuenta
 * pseudoaleatoria), no solo cuando están bloqueadas, para variar el entrelazado.
 * Este nivel comprueba lógica e integración con el kernel; las fallas de orden de
 * memoria entre núcleos las detecta el nivel gcc con ThreadSanitizer.
 */

#include "comun/hilos.h"

#include <zephyr/kernel.h>

#define PILA_HILO_PRUEBA 4096
#define PRIORIDAD_HILO_PRUEBA K_PRIO_PREEMPT(5)

K_THREAD_STACK_ARRAY_DEFINE(pilas, PRUEBA_HILOS_MAX, PILA_HILO_PRUEBA);
static struct k_thread hilos_k[PRUEBA_HILOS_MAX];

static void trampolin(void *p1, void *p2, void *p3)
{
	const struct prueba_hilo *h = p1;

	ARG_UNUSED(p2);
	ARG_UNUSED(p3);
	h->fn(h->arg);
}

void prueba_hilos(unsigned int n, const struct prueba_hilo hilos[])
{
	__ASSERT_NO_MSG(n > 0u && n <= PRUEBA_HILOS_MAX);
	for (unsigned int i = 0; i < n; i++) {
		k_thread_create(&hilos_k[i], pilas[i], K_THREAD_STACK_SIZEOF(pilas[i]), trampolin,
				(void *)&hilos[i], NULL, NULL, PRIORIDAD_HILO_PRUEBA, 0, K_NO_WAIT);
	}
	for (unsigned int i = 0; i < n; i++) {
		k_thread_join(&hilos_k[i], K_FOREVER);
	}
}

void prueba_ceder(void)
{
	k_yield();
}
