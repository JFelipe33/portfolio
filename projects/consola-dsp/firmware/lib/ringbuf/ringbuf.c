/*
 * Búfer circular SPSC de bloques (ver ringbuf.h para el porqué del diseño).
 *
 * Orden de memoria, en resumen:
 *   productor: copia el bloque → store-release(escritos)  … lo ve el consumidor
 *   consumidor: load-acquire(escritos) → lee el bloque → store-release(leidos)
 *   productor: load-acquire(leidos) antes de reutilizar una ranura
 * Cada lado lee su propio contador con `relaxed`: nadie más lo escribe.
 */

#include "config/consola_config.h"
#include "ringbuf/ringbuf.h"

#include <stddef.h>
#include <string.h>

static int iniciar(struct consola_rb *rb, void *memoria, uint32_t capacidad,
		   uint32_t bytes_por_bloque, uint32_t contador_inicial)
{
	if (rb == NULL || memoria == NULL || capacidad == 0u ||
	    capacidad > CONSOLA_RB_CAPACIDAD_MAX || bytes_por_bloque == 0u) {
		return -1;
	}
	rb->capacidad = capacidad;
	rb->bytes_por_bloque = bytes_por_bloque;
	rb->datos = memoria;
	rb->pos_escritura = 0u;
	rb->pos_lectura = 0u;
	atomic_init(&rb->escritos, contador_inicial);
	atomic_init(&rb->leidos, contador_inicial);
	/* El otro núcleo empezará a usarlo después: que vea todo lo anterior. */
	atomic_thread_fence(memory_order_release);
	return 0;
}

int consola_rb_iniciar(struct consola_rb *rb, void *memoria, uint32_t capacidad,
		       uint32_t bytes_por_bloque)
{
	return iniciar(rb, memoria, capacidad, bytes_por_bloque, 0u);
}

int consola_rb_iniciar_en(struct consola_rb *rb, void *memoria, uint32_t capacidad,
			  uint32_t bytes_por_bloque, uint32_t contador_inicial)
{
	return iniciar(rb, memoria, capacidad, bytes_por_bloque, contador_inicial);
}

/*
 * Ocupación vista desde cualquier hilo, también un tercero que no es ni productor ni
 * consumidor (p. ej. el hilo que envía los créditos). Los dos contadores se leen en
 * momentos distintos; se lee primero `leidos` para que el error, si lo hay, sea
 * contar de más (un `leidos` viejo) y nunca de menos. Contar de más solo hace que
 * los créditos se queden cortos, que es el lado seguro: el PC nunca desborda el búfer.
 * Desde el productor o el consumidor, su propio contador no cambia y el valor es exacto.
 */
CONSOLA_RUTA_DURA uint32_t consola_rb_ocupados(const struct consola_rb *rb)
{
	uint32_t l = atomic_load_explicit(&rb->leidos, memory_order_acquire);
	uint32_t e = atomic_load_explicit(&rb->escritos, memory_order_acquire);
	/* Resta módulo 2^32: correcta aunque `e` ya haya dado la vuelta y `l` no. */
	uint32_t ocupados = e - l;

	/* Con un `leidos` viejo la diferencia puede pasar de la capacidad. */
	return (ocupados > rb->capacidad) ? rb->capacidad : ocupados;
}

uint32_t consola_rb_libres(const struct consola_rb *rb)
{
	return rb->capacidad - consola_rb_ocupados(rb);
}

uint32_t consola_rb_bytes_libres(const struct consola_rb *rb)
{
	return consola_rb_libres(rb) * rb->bytes_por_bloque;
}

uint32_t consola_rb_total_escritos(const struct consola_rb *rb)
{
	return atomic_load_explicit(&rb->escritos, memory_order_acquire);
}

uint32_t consola_rb_total_leidos(const struct consola_rb *rb)
{
	return atomic_load_explicit(&rb->leidos, memory_order_acquire);
}

static CONSOLA_EN_LINEA uint8_t *ranura(const struct consola_rb *rb, uint32_t pos)
{
	return rb->datos + (size_t)pos * rb->bytes_por_bloque;
}

static CONSOLA_EN_LINEA uint32_t siguiente(const struct consola_rb *rb, uint32_t pos)
{
	return (pos + 1u == rb->capacidad) ? 0u : pos + 1u;
}

/* ---- Productor ------------------------------------------------------------------ */

static bool hay_espacio(const struct consola_rb *rb)
{
	uint32_t e = atomic_load_explicit(&rb->escritos, memory_order_relaxed);
	/* acquire: el lector terminó de leer la ranura antes de que la reutilicemos. */
	uint32_t l = atomic_load_explicit(&rb->leidos, memory_order_acquire);

	return (e - l) < rb->capacidad;
}

void *consola_rb_reservar(struct consola_rb *rb)
{
	return hay_espacio(rb) ? ranura(rb, rb->pos_escritura) : NULL;
}

int consola_rb_confirmar(struct consola_rb *rb)
{
	if (!hay_espacio(rb)) {
		return -1;
	}
	uint32_t e = atomic_load_explicit(&rb->escritos, memory_order_relaxed);

	rb->pos_escritura = siguiente(rb, rb->pos_escritura);
	/* release: el contenido del bloque queda visible antes que el nuevo contador. */
	atomic_store_explicit(&rb->escritos, e + 1u, memory_order_release);
	return 0;
}

uint32_t consola_rb_escribir(struct consola_rb *rb, const void *bloques, uint32_t n)
{
	const uint8_t *origen = bloques;
	uint32_t hechos = 0u;

	while (hechos < n) {
		void *destino = consola_rb_reservar(rb);

		if (destino == NULL) {
			break;
		}
		memcpy(destino, origen + (size_t)hechos * rb->bytes_por_bloque,
		       rb->bytes_por_bloque);
		(void)consola_rb_confirmar(rb);
		hechos++;
	}
	return hechos;
}

/* ---- Consumidor ------------------------------------------------------------------ */

CONSOLA_RUTA_DURA static bool hay_datos(const struct consola_rb *rb)
{
	uint32_t l = atomic_load_explicit(&rb->leidos, memory_order_relaxed);
	/* acquire: si vemos el contador nuevo, vemos también el bloque que publica. */
	uint32_t e = atomic_load_explicit(&rb->escritos, memory_order_acquire);

	return e != l;
}

CONSOLA_RUTA_DURA const void *consola_rb_mirar(struct consola_rb *rb)
{
	return hay_datos(rb) ? ranura(rb, rb->pos_lectura) : NULL;
}

CONSOLA_RUTA_DURA int consola_rb_liberar(struct consola_rb *rb)
{
	if (!hay_datos(rb)) {
		return -1;
	}
	uint32_t l = atomic_load_explicit(&rb->leidos, memory_order_relaxed);

	rb->pos_lectura = siguiente(rb, rb->pos_lectura);
	/* release: terminamos de leer la ranura antes de devolverla al productor. */
	atomic_store_explicit(&rb->leidos, l + 1u, memory_order_release);
	return 0;
}

uint32_t consola_rb_leer(struct consola_rb *rb, void *destino, uint32_t n)
{
	uint8_t *dst = destino;
	uint32_t hechos = 0u;

	while (hechos < n) {
		const void *origen = consola_rb_mirar(rb);

		if (origen == NULL) {
			break;
		}
		memcpy(dst + (size_t)hechos * rb->bytes_por_bloque, origen,
		       rb->bytes_por_bloque);
		(void)consola_rb_liberar(rb);
		hechos++;
	}
	return hechos;
}
