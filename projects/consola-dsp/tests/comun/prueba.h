/*
 * Macros comunes de las baterías de prueba: la misma batería compila en dos niveles.
 *
 *   - Nivel gcc (PC): marco propio de tests/marco, ejecutado por CTest.
 *   - Nivel ztest (native_sim): ZTEST de Zephyr, ejecutado por west twister.
 *
 * Una batería solo usa SUITE, PRUEBA, VERIFICAR y VERIFICAR_IGUAL (y comun/hilos.h si
 * necesita dos hilos); así no hay dos copias de los casos que puedan divergir.
 * Zephyr define __ZEPHYR__ al compilar sus aplicaciones.
 */

#ifndef PRUEBA_H_
#define PRUEBA_H_

#if defined(__ZEPHYR__)

#include <zephyr/ztest.h>

#define SUITE(suite) ZTEST_SUITE(suite, NULL, NULL, NULL, NULL, NULL)
#define PRUEBA(suite, caso) ZTEST(suite, caso)
#define VERIFICAR(cond) zassert_true((cond), "%s", #cond)
/*
 * Cada operando se evalúa una sola vez: muchos casos verifican llamadas con efectos
 * (consola_rb_escribir, consola_rb_confirmar) y repetirlas en el mensaje las haría dos veces.
 */
#define VERIFICAR_IGUAL(a, b)                                                              \
	do {                                                                               \
		uintmax_t prueba_a_ = (uintmax_t)(a);                                      \
		uintmax_t prueba_b_ = (uintmax_t)(b);                                      \
		zassert_equal(prueba_a_, prueba_b_, "%s == %s (%ju != %ju)", #a, #b,         \
			      prueba_a_, prueba_b_);                                       \
	} while (0)

#else

#include "marco/marco.h"

/* El marco registra cada caso por sí solo; la suite no necesita declararse. */
#define SUITE(suite) _Static_assert(1, #suite)
#define PRUEBA(suite, caso) MARCO_PRUEBA(suite, caso)
#define VERIFICAR(cond) MARCO_VERIFICAR(cond)
#define VERIFICAR_IGUAL(a, b) MARCO_VERIFICAR_IGUAL(a, b)

#endif

#endif /* PRUEBA_H_ */
