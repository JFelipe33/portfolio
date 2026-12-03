/*
 * Ejecutor del marco de pruebas del nivel gcc (ver marco.h).
 *
 * Uso: ./pruebas_lib [filtro]   corre los casos cuyo "suite.caso" contiene el filtro.
 */

#include "marco/marco.h"

#include <inttypes.h>
#include <setjmp.h>
#include <stdio.h>
#include <string.h>

#define MARCO_MAX_CASOS 256

struct marco_caso {
	const char *suite;
	const char *caso;
	marco_caso_fn fn;
};

static struct marco_caso casos[MARCO_MAX_CASOS];
static int num_casos;
static int desbordado;
static jmp_buf salto;

void marco_registrar(const char *suite, const char *caso, marco_caso_fn fn)
{
	if (num_casos == MARCO_MAX_CASOS) {
		desbordado = 1;
		return;
	}
	casos[num_casos++] = (struct marco_caso){suite, caso, fn};
}

void marco_fallo(const char *archivo, int linea, const char *expresion, const char *detalle)
{
	printf("    %s:%d: falló: %s %s\n", archivo, linea, expresion, detalle);
	longjmp(salto, 1);
}

void marco_verificar_igual(uintmax_t a, uintmax_t b, const char *texto_a, const char *texto_b,
			   const char *archivo, int linea)
{
	if (a != b) {
		char detalle[128];
		char expresion[256];

		snprintf(expresion, sizeof(expresion), "%s == %s", texto_a, texto_b);
		snprintf(detalle, sizeof(detalle), "(%" PRIuMAX " != %" PRIuMAX ")", a, b);
		marco_fallo(archivo, linea, expresion, detalle);
	}
}

/*
 * Corre un caso y devuelve 1 si falló. setjmp vive aquí, sin variables locales que
 * sobrevivan al longjmp, para no depender de `volatile` en el bucle principal.
 */
static int correr_caso(marco_caso_fn fn)
{
	if (setjmp(salto) != 0) {
		return 1;
	}
	fn();
	return 0;
}

int main(int argc, char **argv)
{
	const char *filtro = (argc > 1) ? argv[1] : "";
	int ejecutados = 0;
	int fallidos = 0;

	if (desbordado) {
		printf("hay más de %d casos: amplía MARCO_MAX_CASOS\n", MARCO_MAX_CASOS);
		return 1;
	}
	for (int i = 0; i < num_casos; i++) {
		char nombre[128];

		snprintf(nombre, sizeof(nombre), "%s.%s", casos[i].suite, casos[i].caso);
		if (strstr(nombre, filtro) == NULL) {
			continue;
		}
		ejecutados++;
		int fallo = correr_caso(casos[i].fn);

		fallidos += fallo;
		printf("[%s] %s\n", fallo ? "FALLA" : " OK  ", nombre);
		fflush(stdout);
	}
	printf("%d casos, %d pasan, %d fallan\n", ejecutados, ejecutados - fallidos, fallidos);
	if (ejecutados == 0) {
		printf("ningún caso coincide con el filtro '%s'\n", filtro);
		return 1;
	}
	return fallidos ? 1 : 0;
}
