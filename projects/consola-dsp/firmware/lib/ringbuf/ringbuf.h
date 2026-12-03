/*
 * Búfer circular de bloques con un solo escritor y un solo lector (SPSC), sin candados.
 *
 * Por qué así:
 * - Une los dos núcleos: el PROCPU escribe el audio que llega del PC y el APPCPU lo
 *   lee cada 10 ms. Un candado entre núcleos podría dejar al audio esperando al otro
 *   núcleo (inversión de prioridad); aquí ninguno espera nunca al otro.
 * - Granularidad de bloque, no de byte: cada trama AUDIO trae exactamente un bloque y
 *   el APPCPU consume bloques enteros. Con ranuras de un bloque, cada bloque queda
 *   contiguo en memoria (el APPCPU lo procesa en su sitio, sin copiarlo en dos
 *   trozos) y el lector nunca puede ver medio bloque. Los créditos del protocolo se
 *   expresan en bytes y salen de los contadores monótonos (protocolo/creditos.h):
 *   límite = (leídos + capacidad) × bytes por bloque.
 * - Un solo escritor por campo: `escritos` y `pos_escritura` solo los toca el
 *   productor; `leidos` y `pos_lectura`, solo el consumidor. Por eso basta con cargas
 *   y almacenamientos atómicos (sin lectura-modificación-escritura): el productor
 *   publica con `release` después de copiar el bloque y el consumidor lo ve con
 *   `acquire` antes de leerlo; al revés para liberar la ranura.
 * - Contadores monótonos de 32 bits que dan la vuelta: la ocupación es
 *   `escritos - leidos` en aritmética módulo 2^32, correcta aunque den la vuelta.
 *   La ranura no se saca del contador (25 no es potencia de dos y `contador % 25`
 *   salta al dar la vuelta); cada lado lleva su propia posición. Los contadores
 *   sirven además al supervisor para ver que el audio avanza.
 * - Memoria provista por quien llama, sin malloc: la estructura y los datos van en
 *   la región de SRAM compartida, que ven en la misma dirección los dos núcleos.
 *
 * C11 puro con <stdatomic.h>; sin Zephyr.
 */

#ifndef CONSOLA_RINGBUF_H_
#define CONSOLA_RINGBUF_H_

#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

/* Los índices compartidos deben ser atómicos sin candado, o no sirven entre núcleos. */
_Static_assert(ATOMIC_INT_LOCK_FREE == 2, "se necesitan atómicos de 32 bits sin candado");

struct consola_rb {
	/* Del productor. */
	_Atomic uint32_t escritos; /* bloques publicados desde el inicio (da la vuelta) */
	uint32_t pos_escritura;    /* ranura del próximo bloque a escribir */
	/* Del consumidor. */
	_Atomic uint32_t leidos;   /* bloques liberados desde el inicio (da la vuelta) */
	uint32_t pos_lectura;      /* ranura del próximo bloque a leer */
	/* Constantes desde consola_rb_iniciar(). */
	uint32_t capacidad;        /* en bloques */
	uint32_t bytes_por_bloque;
	uint8_t *datos;            /* capacidad × bytes_por_bloque bytes */
};

/* Capacidad máxima: la ocupación (diferencia de contadores) debe caber sin ambigüedad. */
#define CONSOLA_RB_CAPACIDAD_MAX 0x7FFFFFFFu

/*
 * Prepara el búfer vacío. `memoria` debe tener capacidad × bytes_por_bloque bytes y
 * vivir tanto como el búfer. Lo llama un solo lado, antes de que el otro lo use.
 * Devuelve 0, o -1 si algún argumento no es válido.
 */
int consola_rb_iniciar(struct consola_rb *rb, void *memoria, uint32_t capacidad,
		       uint32_t bytes_por_bloque);

/*
 * Igual que consola_rb_iniciar(), pero con los dos contadores en `contador_inicial`.
 * Existe para probar la vuelta de los contadores de 32 bits sin mover 2^32 bloques.
 */
int consola_rb_iniciar_en(struct consola_rb *rb, void *memoria, uint32_t capacidad,
			  uint32_t bytes_por_bloque, uint32_t contador_inicial);

/* ---- Consultas (desde cualquiera de los dos lados) ----------------------------- */

/*
 * Bloques escritos y aún no leídos. Exacto desde el productor o el consumidor; desde
 * un tercer hilo es una cota superior (nunca cuenta de menos, ver ringbuf.c).
 */
uint32_t consola_rb_ocupados(const struct consola_rb *rb);
/* Bloques que el productor puede escribir sin pisar nada (cota inferior si es un tercero). */
uint32_t consola_rb_libres(const struct consola_rb *rb);
/* Bytes libres ahora (diagnóstico). El CREDITO no usa esto: ignora los bytes en
 * tránsito; usa el límite acumulado de proto_credito_placa(). */
uint32_t consola_rb_bytes_libres(const struct consola_rb *rb);
/* Contadores monótonos (dan la vuelta en 2^32). */
uint32_t consola_rb_total_escritos(const struct consola_rb *rb);
uint32_t consola_rb_total_leidos(const struct consola_rb *rb);

/* ---- Productor --------------------------------------------------------------- */

/*
 * Sin copia: devuelve la ranura donde escribir el próximo bloque, o NULL si el búfer
 * está lleno. El bloque no es visible para el lector hasta consola_rb_confirmar().
 */
void *consola_rb_reservar(struct consola_rb *rb);
/* Publica el bloque reservado. Devuelve 0, o -1 si no había ranura libre. */
int consola_rb_confirmar(struct consola_rb *rb);
/*
 * Copia hasta `n` bloques contiguos de `bloques`. Devuelve cuántos copió: menos que
 * `n` si no había espacio para todos (escritura parcial).
 */
uint32_t consola_rb_escribir(struct consola_rb *rb, const void *bloques, uint32_t n);

/* ---- Consumidor -------------------------------------------------------------- */

/*
 * Sin copia: devuelve el bloque más antiguo, o NULL si el búfer está vacío. La ranura
 * sigue reservada para el lector hasta consola_rb_liberar().
 */
const void *consola_rb_mirar(struct consola_rb *rb);
/* Libera el bloque mirado. Devuelve 0, o -1 si el búfer estaba vacío. */
int consola_rb_liberar(struct consola_rb *rb);
/*
 * Copia hasta `n` bloques en `destino`. Devuelve cuántos copió: menos que `n` si no
 * había tantos (lectura parcial).
 */
uint32_t consola_rb_leer(struct consola_rb *rb, void *destino, uint32_t n);

#endif /* CONSOLA_RINGBUF_H_ */
