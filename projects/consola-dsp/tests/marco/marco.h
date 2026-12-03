/*
 * Marco de pruebas mínimo para el nivel gcc (PC, sin Zephyr).
 *
 * Por qué uno propio y no Unity: las baterías se escriben una sola vez con las macros
 * de comun/prueba.h y deben compilar también como suites ztest. Con un marco de un
 * archivo, las macros de los dos lados tienen la misma forma (PRUEBA(suite, caso))
 * y no hay dependencias externas que descargar.
 *
 * Cada PRUEBA se registra sola al cargar el programa (constructor de gcc) y el
 * ejecutable las corre todas; una verificación fallida corta el caso con longjmp y
 * se sigue con el siguiente. Sale con 1 si algo falla o si no se ejecutó ningún caso.
 */

#ifndef MARCO_H_
#define MARCO_H_

#include <stdint.h>

typedef void (*marco_caso_fn)(void);

void marco_registrar(const char *suite, const char *caso, marco_caso_fn fn);
void marco_fallo(const char *archivo, int linea, const char *expresion, const char *detalle);
void marco_verificar_igual(uintmax_t a, uintmax_t b, const char *texto_a, const char *texto_b,
			   const char *archivo, int linea);

#define MARCO_PRUEBA(suite, caso)                                                          \
	static void marco_caso_##suite##_##caso(void);                                    \
	__attribute__((constructor)) static void marco_registro_##suite##_##caso(void)    \
	{                                                                                  \
		marco_registrar(#suite, #caso, marco_caso_##suite##_##caso);                \
	}                                                                                  \
	static void marco_caso_##suite##_##caso(void)

#define MARCO_VERIFICAR(cond)                                                              \
	do {                                                                               \
		if (!(cond)) {                                                             \
			marco_fallo(__FILE__, __LINE__, #cond, "");                        \
		}                                                                          \
	} while (0)

#define MARCO_VERIFICAR_IGUAL(a, b)                                                        \
	marco_verificar_igual((uintmax_t)(a), (uintmax_t)(b), #a, #b, __FILE__, __LINE__)

#endif /* MARCO_H_ */
