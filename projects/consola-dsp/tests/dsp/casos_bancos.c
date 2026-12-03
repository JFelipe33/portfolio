/*
 * Batería de la selección de bancos entre núcleos (firmware/lib/dsp/bancos.h, REQ-03).
 *
 * Un escritor (coef en el PROCPU) reescribe el banco libre con un patrón que depende
 * de su número de publicación y lo publica; un lector (audio en el APPCPU) toma un
 * banco y lo recorre entero, cediendo a la mitad para ensanchar la ventana. Si el
 * escritor tocara el banco en uso, el lector vería palabras de dos publicaciones
 * distintas (una mezcla de coeficientes). En el nivel gcc corre con hilos paralelos
 * y ThreadSanitizer (pruebas_lib_tsan), que además señala cualquier carrera de datos.
 */

#include "comun/hilos.h"
#include "comun/prueba.h"
#include "dsp/bancos.h"

#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

SUITE(bancos);

#ifndef PRUEBA_BANCOS_PUBLICACIONES
#define PRUEBA_BANCOS_PUBLICACIONES 100000u
#endif

#define PALABRAS 32u /* tamaño de un banco de prueba */

static uint32_t banco[BANCOS_N][PALABRAS];
static _Atomic uint32_t activo;
static _Atomic uint32_t visto;
static atomic_bool fin;
static uint32_t mezclas;   /* bancos con palabras de dos publicaciones */
static uint32_t retrocesos; /* el lector vio una publicación más vieja que la anterior */
static uint32_t lecturas;

static void escritor(void *arg)
{
	(void)arg;
	for (uint32_t k = 1u; k <= PRUEBA_BANCOS_PUBLICACIONES; k++) {
		const uint32_t libre = bancos_libre(&activo, &visto);

		for (uint32_t i = 0; i < PALABRAS; i++) {
			banco[libre][i] = k;
			if (i == PALABRAS / 2u && (k & 7u) == 0u) {
				prueba_ceder();
			}
		}
		bancos_publicar(&activo, libre);
	}
	atomic_store_explicit(&fin, true, memory_order_release);
}

static void lector(void *arg)
{
	(void)arg;
	uint32_t anterior = 0u;

	while (!atomic_load_explicit(&fin, memory_order_acquire)) {
		const uint32_t idx = bancos_tomar(&activo, &visto);
		const uint32_t k = banco[idx][0];

		for (uint32_t i = 1; i < PALABRAS; i++) {
			if (banco[idx][i] != k) {
				mezclas++;
				break;
			}
			if (i == PALABRAS / 2u && (lecturas & 3u) == 0u) {
				prueba_ceder();
			}
		}
		retrocesos += (k < anterior) ? 1u : 0u;
		anterior = k;
		lecturas++;
	}
}

PRUEBA(bancos, libre_nunca_es_el_activo_ni_el_visto)
{
	for (uint32_t a = 0; a < BANCOS_N; a++) {
		for (uint32_t v = 0; v < BANCOS_N; v++) {
			atomic_store(&activo, a);
			atomic_store(&visto, v);
			const uint32_t l = bancos_libre(&activo, &visto);

			VERIFICAR(l < BANCOS_N && l != a && l != v);
		}
	}
}

PRUEBA(bancos, dos_hilos_sin_mezcla)
{
	const struct prueba_hilo hilos[] = {{escritor, NULL}, {lector, NULL}};

	for (uint32_t b = 0; b < BANCOS_N; b++) {
		for (uint32_t i = 0; i < PALABRAS; i++) {
			banco[b][i] = 0u;
		}
	}
	atomic_store(&activo, 0u);
	atomic_store(&visto, 0u);
	atomic_store(&fin, false);
	mezclas = retrocesos = lecturas = 0u;

	prueba_hilos(2u, hilos);

	VERIFICAR_IGUAL(mezclas, 0u);
	VERIFICAR_IGUAL(retrocesos, 0u);
	VERIFICAR(lecturas > 0u);
	/* La última publicación queda activa y completa. */
	VERIFICAR_IGUAL(banco[atomic_load(&activo)][PALABRAS - 1u], PRUEBA_BANCOS_PUBLICACIONES);
}
