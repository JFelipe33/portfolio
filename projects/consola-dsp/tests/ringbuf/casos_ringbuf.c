/*
 * Batería del búfer circular SPSC (firmware/lib/ringbuf).
 *
 * Casos de un hilo: vacío, lleno, orden, envoltura de la posición, envoltura de los
 * contadores de 32 bits, escritura y lectura parciales, API sin copia y créditos.
 * Caso concurrente: un productor y un consumidor mueven PRUEBA_HILOS_BLOQUES bloques
 * (10^6 por omisión), cada uno con su número de secuencia al principio y al final, y
 * el consumidor verifica que llegan todos, en orden, sin repetirse ni mezclarse; un
 * tercer hilo observa las consultas (ocupados, libres, contadores) mientras tanto.
 *
 * Cada bloque de prueba se rellena con un patrón que depende de su número, así que un
 * bloque leído a medio escribir o de la ranura equivocada no pasa la verificación.
 */

#include "comun/hilos.h"
#include "comun/prueba.h"
#include "config/consola_config.h"
#include "ringbuf/ringbuf.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#ifndef PRUEBA_HILOS_BLOQUES
#define PRUEBA_HILOS_BLOQUES 1000000u
#endif

/* Búfer pequeño para los casos de un hilo: fáciles de razonar a mano. */
#define CAP_CHICA 5u
#define BLOQUE_CHICO 16u

/* Lote máximo del productor en la prueba de dos hilos (escrituras de 1 a 4 bloques). */
#define LOTE_MAX 4u

SUITE(ringbuf);

static struct consola_rb rb;
static uint8_t memoria[CONSOLA_BUFER_BYTES];
static uint8_t temporal[LOTE_MAX * CONSOLA_BYTES_POR_BLOQUE];

/* Patrón del bloque `seq`: el número al principio y al final, relleno en medio. */
static void llenar(uint8_t *bloque, uint32_t bytes, uint32_t seq)
{
	memset(bloque, (int)(uint8_t)(seq * 31u + 7u), bytes);
	memcpy(bloque, &seq, sizeof(seq));
	memcpy(bloque + bytes - sizeof(seq), &seq, sizeof(seq));
}

static bool es_bloque(const uint8_t *bloque, uint32_t bytes, uint32_t seq)
{
	uint32_t inicio;
	uint32_t fin;

	memcpy(&inicio, bloque, sizeof(inicio));
	memcpy(&fin, bloque + bytes - sizeof(fin), sizeof(fin));
	return inicio == seq && fin == seq && bloque[bytes / 2u] == (uint8_t)(seq * 31u + 7u);
}

static void iniciar_chico(uint32_t contador_inicial)
{
	VERIFICAR_IGUAL(consola_rb_iniciar_en(&rb, memoria, CAP_CHICA, BLOQUE_CHICO,
					      contador_inicial),
			0);
}

/* Escribe un bloque con el patrón `seq` usando la API con copia. */
static void meter(uint32_t seq)
{
	uint8_t b[BLOQUE_CHICO];

	llenar(b, BLOQUE_CHICO, seq);
	VERIFICAR_IGUAL(consola_rb_escribir(&rb, b, 1u), 1u);
}

/* Lee un bloque y comprueba que es `seq`. */
static void sacar(uint32_t seq)
{
	uint8_t b[BLOQUE_CHICO];

	VERIFICAR_IGUAL(consola_rb_leer(&rb, b, 1u), 1u);
	VERIFICAR(es_bloque(b, BLOQUE_CHICO, seq));
}

PRUEBA(ringbuf, argumentos_invalidos)
{
	VERIFICAR_IGUAL(consola_rb_iniciar(NULL, memoria, 4u, 4u), -1);
	VERIFICAR_IGUAL(consola_rb_iniciar(&rb, NULL, 4u, 4u), -1);
	VERIFICAR_IGUAL(consola_rb_iniciar(&rb, memoria, 0u, 4u), -1);
	VERIFICAR_IGUAL(consola_rb_iniciar(&rb, memoria, 4u, 0u), -1);
	VERIFICAR_IGUAL(consola_rb_iniciar(&rb, memoria, CONSOLA_RB_CAPACIDAD_MAX + 1u, 4u),
			-1);
	VERIFICAR_IGUAL(consola_rb_iniciar(&rb, memoria, 4u, 4u), 0);
}

PRUEBA(ringbuf, vacio)
{
	uint8_t b[BLOQUE_CHICO];

	iniciar_chico(0u);
	VERIFICAR_IGUAL(consola_rb_ocupados(&rb), 0u);
	VERIFICAR_IGUAL(consola_rb_libres(&rb), CAP_CHICA);
	VERIFICAR(consola_rb_mirar(&rb) == NULL);
	VERIFICAR_IGUAL(consola_rb_liberar(&rb), -1);
	VERIFICAR_IGUAL(consola_rb_leer(&rb, b, 1u), 0u);
	/* Un intento fallido no mueve nada. */
	VERIFICAR_IGUAL(consola_rb_total_leidos(&rb), 0u);
	VERIFICAR_IGUAL(consola_rb_ocupados(&rb), 0u);
}

PRUEBA(ringbuf, lleno)
{
	uint8_t b[BLOQUE_CHICO];

	iniciar_chico(0u);
	for (uint32_t i = 0; i < CAP_CHICA; i++) {
		meter(i);
	}
	VERIFICAR_IGUAL(consola_rb_ocupados(&rb), CAP_CHICA);
	VERIFICAR_IGUAL(consola_rb_libres(&rb), 0u);
	VERIFICAR_IGUAL(consola_rb_bytes_libres(&rb), 0u);
	VERIFICAR(consola_rb_reservar(&rb) == NULL);
	VERIFICAR_IGUAL(consola_rb_confirmar(&rb), -1);
	llenar(b, BLOQUE_CHICO, 99u);
	VERIFICAR_IGUAL(consola_rb_escribir(&rb, b, 1u), 0u);
	/* Lo rechazado no pisó nada: salen los cinco originales. */
	for (uint32_t i = 0; i < CAP_CHICA; i++) {
		sacar(i);
	}
	VERIFICAR_IGUAL(consola_rb_ocupados(&rb), 0u);
}

PRUEBA(ringbuf, envoltura_de_la_posicion)
{
	/*
	 * Muchas vueltas con distintas ocupaciones: la posición de cada lado pasa por la
	 * última ranura y vuelve a la 0 con el búfer vacío, a medias y casi lleno.
	 */
	uint32_t escritos = 0u;
	uint32_t leidos = 0u;

	iniciar_chico(0u);
	for (uint32_t vuelta = 0; vuelta < 7u * CAP_CHICA; vuelta++) {
		uint32_t meta = vuelta % CAP_CHICA; /* ocupación a la que se lleva el búfer */

		while (consola_rb_ocupados(&rb) <= meta && consola_rb_libres(&rb) > 0u) {
			meter(escritos++);
		}
		while (consola_rb_ocupados(&rb) > meta) {
			sacar(leidos++);
		}
	}
	while (leidos < escritos) {
		sacar(leidos++);
	}
	VERIFICAR(escritos > 3u * CAP_CHICA);
	VERIFICAR_IGUAL(consola_rb_total_escritos(&rb), escritos);
	VERIFICAR_IGUAL(consola_rb_total_leidos(&rb), leidos);
	VERIFICAR_IGUAL(consola_rb_ocupados(&rb), 0u);
}

PRUEBA(ringbuf, envoltura_del_contador_de_32_bits)
{
	/* Los contadores empiezan a 3 bloques de dar la vuelta. */
	const uint32_t inicio = UINT32_MAX - 2u;

	iniciar_chico(inicio);
	for (uint32_t i = 0; i < CAP_CHICA; i++) {
		meter(i);
	}
	/* `escritos` ya dio la vuelta (vale 2) y `leidos` no: la ocupación sigue bien. */
	VERIFICAR_IGUAL(consola_rb_total_escritos(&rb), (uint32_t)(inicio + CAP_CHICA));
	VERIFICAR(consola_rb_total_escritos(&rb) < consola_rb_total_leidos(&rb));
	VERIFICAR_IGUAL(consola_rb_ocupados(&rb), CAP_CHICA);
	VERIFICAR_IGUAL(consola_rb_libres(&rb), 0u);
	VERIFICAR(consola_rb_reservar(&rb) == NULL);

	/* Se drena y rellena cruzando también `leidos` por la vuelta. */
	uint32_t siguiente_leer = 0u;
	uint32_t siguiente_meter = CAP_CHICA;

	for (uint32_t i = 0; i < 3u * CAP_CHICA; i++) {
		sacar(siguiente_leer++);
		VERIFICAR_IGUAL(consola_rb_ocupados(&rb), CAP_CHICA - 1u);
		meter(siguiente_meter++);
		VERIFICAR_IGUAL(consola_rb_ocupados(&rb), CAP_CHICA);
	}
	VERIFICAR_IGUAL(consola_rb_total_leidos(&rb), (uint32_t)(inicio + 3u * CAP_CHICA));
	VERIFICAR(consola_rb_total_leidos(&rb) < 100u);
}

PRUEBA(ringbuf, escritura_parcial)
{
	uint8_t lote[4u * BLOQUE_CHICO];

	iniciar_chico(0u);
	for (uint32_t i = 0; i < 3u; i++) {
		meter(i);
	}
	for (uint32_t i = 0; i < 4u; i++) {
		llenar(lote + i * BLOQUE_CHICO, BLOQUE_CHICO, 10u + i);
	}
	/* Caben 2 de los 4: se copian los 2 primeros del lote y se informa 2. */
	VERIFICAR_IGUAL(consola_rb_escribir(&rb, lote, 4u), 2u);
	VERIFICAR_IGUAL(consola_rb_libres(&rb), 0u);
	sacar(0u);
	sacar(1u);
	sacar(2u);
	sacar(10u);
	sacar(11u);
	/* Escribir 0 bloques no hace nada. */
	VERIFICAR_IGUAL(consola_rb_escribir(&rb, lote, 0u), 0u);
	VERIFICAR_IGUAL(consola_rb_ocupados(&rb), 0u);
}

PRUEBA(ringbuf, lectura_parcial)
{
	uint8_t lote[CAP_CHICA * BLOQUE_CHICO];

	iniciar_chico(0u);
	for (uint32_t i = 0; i < 3u; i++) {
		meter(i);
	}
	/* Se piden 5 y solo hay 3. */
	VERIFICAR_IGUAL(consola_rb_leer(&rb, lote, CAP_CHICA), 3u);
	for (uint32_t i = 0; i < 3u; i++) {
		VERIFICAR(es_bloque(lote + i * BLOQUE_CHICO, BLOQUE_CHICO, i));
	}
	VERIFICAR_IGUAL(consola_rb_leer(&rb, lote, CAP_CHICA), 0u);
	VERIFICAR_IGUAL(consola_rb_libres(&rb), CAP_CHICA);
}

PRUEBA(ringbuf, sin_copia_reservar_y_mirar)
{
	iniciar_chico(0u);

	uint8_t *r1 = consola_rb_reservar(&rb);
	uint8_t *r2 = consola_rb_reservar(&rb);

	VERIFICAR(r1 != NULL);
	/* Reservar dos veces sin confirmar entrega la misma ranura. */
	VERIFICAR(r1 == r2);
	llenar(r1, BLOQUE_CHICO, 42u);
	/* Hasta confirmar, el lector no ve nada. */
	VERIFICAR_IGUAL(consola_rb_ocupados(&rb), 0u);
	VERIFICAR(consola_rb_mirar(&rb) == NULL);
	VERIFICAR_IGUAL(consola_rb_confirmar(&rb), 0);
	VERIFICAR_IGUAL(consola_rb_ocupados(&rb), 1u);

	const uint8_t *m1 = consola_rb_mirar(&rb);
	const uint8_t *m2 = consola_rb_mirar(&rb);

	/* El lector trabaja en la misma memoria, sin copia, y mirar no consume. */
	VERIFICAR(m1 == r1);
	VERIFICAR(m1 == m2);
	VERIFICAR(es_bloque(m1, BLOQUE_CHICO, 42u));
	VERIFICAR_IGUAL(consola_rb_liberar(&rb), 0);
	VERIFICAR(consola_rb_mirar(&rb) == NULL);
	/* La ranura siguiente es contigua a la anterior. */
	VERIFICAR(consola_rb_reservar(&rb) == r1 + BLOQUE_CHICO);
}

PRUEBA(ringbuf, creditos_con_la_configuracion_real)
{
	VERIFICAR_IGUAL(consola_rb_iniciar(&rb, memoria, CONSOLA_BUFER_BLOQUES,
					   CONSOLA_BYTES_POR_BLOQUE),
			0);
	/* Vacío: los créditos son el búfer entero (250 ms de audio con el diseño). */
	VERIFICAR_IGUAL(consola_rb_bytes_libres(&rb), CONSOLA_BUFER_BYTES);
	for (uint32_t i = 0; i < CONSOLA_ARRANQUE_BLOQUES; i++) {
		void *ranura = consola_rb_reservar(&rb);

		VERIFICAR(ranura != NULL);
		llenar(ranura, CONSOLA_BYTES_POR_BLOQUE, i);
		VERIFICAR_IGUAL(consola_rb_confirmar(&rb), 0);
		VERIFICAR_IGUAL(consola_rb_bytes_libres(&rb),
				(CONSOLA_BUFER_BLOQUES - i - 1u) * CONSOLA_BYTES_POR_BLOQUE);
	}
	/* Los créditos siempre son bloques enteros: el PC envía tramas de un bloque. */
	VERIFICAR_IGUAL(consola_rb_bytes_libres(&rb) % CONSOLA_BYTES_POR_BLOQUE, 0u);
	for (uint32_t i = 0; i < CONSOLA_ARRANQUE_BLOQUES; i++) {
		const uint8_t *b = consola_rb_mirar(&rb);

		VERIFICAR(b != NULL);
		VERIFICAR(es_bloque(b, CONSOLA_BYTES_POR_BLOQUE, i));
		VERIFICAR_IGUAL(consola_rb_liberar(&rb), 0);
	}
	VERIFICAR_IGUAL(consola_rb_bytes_libres(&rb), CONSOLA_BUFER_BYTES);
}

/* ---- Hilos concurrentes ------------------------------------------------------------- */

/*
 * Qué comprueba cada nivel: en native_sim (ztest) los hilos se alternan solo donde
 * ceden, así que ese nivel prueba la lógica y la integración con el kernel; las
 * fallas de orden de memoria (barreras que faltan) solo aparecen con hilos realmente
 * paralelos y las detecta el nivel gcc con ThreadSanitizer.
 *
 * Para variar el entrelazado, productor, consumidor y observador ceden también tras
 * un número pseudoaleatorio de pasos (1 a 7, generador congruencial con semilla fija:
 * la prueba es reproducible), no solo cuando el búfer está lleno o vacío.
 */

#define CEDER_CADA_MAX 7u

struct resultado_hilos {
	uint32_t recibidos;
	uint32_t errores;
	uint32_t primer_error_esperado;
	uint32_t esperas_productor;
	uint32_t esperas_consumidor;
	/* Del observador. */
	uint32_t observaciones;
	uint32_t violaciones;      /* ocupados/libres fuera de rango o contadores al revés */
	uint32_t recortes_vistos;  /* veces que la diferencia cruda superó la capacidad */
};

static struct resultado_hilos res;
static atomic_bool terminado;

/* Cuenta pseudoaleatoria de 1 a CEDER_CADA_MAX (LCG de Numerical Recipes). */
static uint32_t siguiente_cuenta(uint32_t *estado)
{
	*estado = *estado * 1664525u + 1013904223u;
	return (*estado >> 16) % CEDER_CADA_MAX + 1u;
}

/* Cede cuando se agota la cuenta y sortea la siguiente. */
static void tal_vez_ceder(uint32_t *cuenta, uint32_t *estado)
{
	if (--*cuenta == 0u) {
		prueba_ceder();
		*cuenta = siguiente_cuenta(estado);
	}
}

/* Productor (PROCPU): lotes de 1 a 4 bloques con la API con copia; acepta parciales. */
static void productor(void *arg)
{
	(void)arg;
	uint32_t seq = 0u;
	uint32_t lcg = 12345u;
	uint32_t cuenta = siguiente_cuenta(&lcg);

	while (seq < PRUEBA_HILOS_BLOQUES) {
		uint32_t lote = seq % LOTE_MAX + 1u;

		if (lote > PRUEBA_HILOS_BLOQUES - seq) {
			lote = PRUEBA_HILOS_BLOQUES - seq;
		}
		for (uint32_t i = 0; i < lote; i++) {
			llenar(temporal + i * CONSOLA_BYTES_POR_BLOQUE, CONSOLA_BYTES_POR_BLOQUE,
			       seq + i);
		}
		uint32_t enviados = 0u;

		while (enviados < lote) {
			uint32_t n = consola_rb_escribir(
				&rb, temporal + enviados * CONSOLA_BYTES_POR_BLOQUE, lote - enviados);

			enviados += n;
			if (n == 0u) {
				res.esperas_productor++;
				prueba_ceder();
			}
		}
		seq += lote;
		tal_vez_ceder(&cuenta, &lcg);
	}
}

/* Consumidor (APPCPU): bloque a bloque, sin copia, como el hilo de audio. */
static void consumidor(void *arg)
{
	(void)arg;
	uint32_t esperado = 0u;
	uint32_t lcg = 67890u;
	uint32_t cuenta = siguiente_cuenta(&lcg);

	while (esperado < PRUEBA_HILOS_BLOQUES) {
		const uint8_t *b = consola_rb_mirar(&rb);

		if (b == NULL) {
			res.esperas_consumidor++;
			prueba_ceder();
			continue;
		}
		if (!es_bloque(b, CONSOLA_BYTES_POR_BLOQUE, esperado)) {
			if (res.errores == 0u) {
				res.primer_error_esperado = esperado;
			}
			res.errores++;
		}
		(void)consola_rb_liberar(&rb);
		res.recibidos++;
		esperado++;
		tal_vez_ceder(&cuenta, &lcg);
	}
	atomic_store_explicit(&terminado, true, memory_order_release);
}

/*
 * Observador: un tercer hilo que solo consulta, como hará el hilo de créditos del
 * PROCPU (que no es el escritor). No llama a VERIFICAR: cuenta las violaciones y el
 * caso las verifica al final.
 *
 * Lo que debe valer en todo instante para un tercero:
 *   - ocupados() y libres() dentro de [0, capacidad];
 *   - leyendo `leidos` y luego `escritos`, la diferencia cruda nunca es "negativa"
 *     (el lector nunca adelanta al escritor);
 *   - ningún contador retrocede entre una observación y la siguiente.
 * La suma libres() + ocupados() == capacidad con dos llamadas separadas NO es un
 * invariante con los otros hilos en marcha (cada llamada lee en otro instante); se
 * verifica con los hilos detenidos, al final del caso.
 */
static void observador(void *arg)
{
	(void)arg;
	uint32_t lcg = 24680u;
	uint32_t cuenta = siguiente_cuenta(&lcg);
	uint32_t l_prev = consola_rb_total_leidos(&rb);
	uint32_t e_prev = consola_rb_total_escritos(&rb);

	while (!atomic_load_explicit(&terminado, memory_order_acquire)) {
		uint32_t o = consola_rb_ocupados(&rb);
		uint32_t lib = consola_rb_libres(&rb);
		uint32_t l = consola_rb_total_leidos(&rb);
		uint32_t e = consola_rb_total_escritos(&rb);
		uint32_t cruda = e - l;

		if (o > CONSOLA_BUFER_BLOQUES || lib > CONSOLA_BUFER_BLOQUES ||
		    cruda > 0x80000000u ||                      /* negativa: lector adelantado */
		    (uint32_t)(l - l_prev) > 0x80000000u ||     /* `leidos` retrocedió */
		    (uint32_t)(e - e_prev) > 0x80000000u) {     /* `escritos` retrocedió */
			res.violaciones++;
		}
		if (cruda > CONSOLA_BUFER_BLOQUES && cruda <= 0x80000000u) {
			res.recortes_vistos++;
		}
		l_prev = l;
		e_prev = e;
		res.observaciones++;
		tal_vez_ceder(&cuenta, &lcg);
	}
}

PRUEBA(ringbuf, dos_hilos_un_millon_de_bloques)
{
	/* Cerca de la vuelta de 32 bits: los contadores la cruzan con los hilos activos. */
	const uint32_t inicio = UINT32_MAX - 1000u;
	const struct prueba_hilo hilos[] = {
		{productor, NULL},
		{consumidor, NULL},
		{observador, NULL},
	};

	memset(&res, 0, sizeof(res));
	atomic_store(&terminado, false);
	VERIFICAR_IGUAL(consola_rb_iniciar_en(&rb, memoria, CONSOLA_BUFER_BLOQUES,
					      CONSOLA_BYTES_POR_BLOQUE, inicio),
			0);
	prueba_hilos(3u, hilos);

	VERIFICAR_IGUAL(res.violaciones, 0u);
	VERIFICAR(res.observaciones > 0u);
	/* Con los hilos detenidos, la suma sí es exacta. */
	VERIFICAR_IGUAL(consola_rb_libres(&rb) + consola_rb_ocupados(&rb), CONSOLA_BUFER_BLOQUES);
	VERIFICAR_IGUAL(res.errores, 0u);
	VERIFICAR_IGUAL(res.recibidos, PRUEBA_HILOS_BLOQUES);
	VERIFICAR_IGUAL(consola_rb_ocupados(&rb), 0u);
	VERIFICAR_IGUAL((uint32_t)(consola_rb_total_escritos(&rb) - inicio), PRUEBA_HILOS_BLOQUES);
	VERIFICAR_IGUAL((uint32_t)(consola_rb_total_leidos(&rb) - inicio), PRUEBA_HILOS_BLOQUES);
	/* La prueba solo vale si el búfer se llenó y se vació de verdad muchas veces. */
	VERIFICAR(res.esperas_productor > 0u);
	VERIFICAR(res.esperas_consumidor > 0u);
}
