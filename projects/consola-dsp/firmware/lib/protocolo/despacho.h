/*
 * Despacho de las tramas recibidas en la placa (protocolo.md §5 y §7), sin Zephyr.
 *
 * El hilo que recibe (enlace_rx en el PROCPU) entrega cada trama con CRC correcto a
 * despacho_trama(), que:
 *   - escribe el AUDIO en el búfer circular compartido (es su único productor), en
 *     cualquier sesión, incluida la 0: la trama AUDIO no lleva sesión y filtrarla
 *     rompería la cuenta de `recibidos` (protocolo.md §7, "Reinicio de la placa");
 *   - valida las órdenes en el orden tipo, longitud, rangos, y llama al adaptador
 *     solo con órdenes válidas;
 *   - pide las respuestas (ACK, PONG, ESTADO) al adaptador;
 *   - lleva la sesión y la `seq` de la última trama procesada.
 *
 * Sesión, última `seq` y bloques escritos los escribe solo este hilo. El CREDITO se
 * arma con una instantánea de los tres tomada entre dos tramas (despacho_instantanea),
 * así `recibidos` cuenta exactamente el audio aceptado hasta `ultima_seq`; el límite
 * se lee después, porque los bloques consumidos solo crecen.
 *
 * Aquí vive también la parte portable de aplicar una orden a los ajustes y de llenar
 * el ESTADO, para que el firmware solo agregue candados, colas y flash.
 */

#ifndef CONSOLA_DESPACHO_H_
#define CONSOLA_DESPACHO_H_

#include <stdbool.h>
#include <stdint.h>

#include "config/consola_config.h"
#include "eq_coef/eq_coef.h"
#include "protocolo/protocolo.h"
#include "ringbuf/ringbuf.h"

/* Valor de despacho_ops.orden: el adaptador enviará el ACK más tarde (guardar en flash). */
#define DESPACHO_DIFERIDO (-1)

struct despacho_ops {
	/*
	 * Aplica una orden ya validada (SET_BANDA, SET_VOLUMEN, SILENCIO o PRESET).
	 * Devuelve un enum proto_resultado para el ACK, o DESPACHO_DIFERIDO.
	 */
	int (*orden)(void *ctx, const struct proto_msg *m);
	/*
	 * Respuesta para el PC. `m->tipo` es PROTO_ACK (completo), PROTO_PONG (sin el
	 * tiempo de la placa, que pone el adaptador) o PROTO_ESTADO (solo `sesion`; el
	 * resto lo llena el adaptador con sus ajustes vigentes).
	 */
	void (*responder)(void *ctx, const struct proto_msg *m);
};

/* Contadores de diagnóstico, monótonos. */
struct despacho_contadores {
	uint32_t tramas;          /* tramas despachadas (cualquier tipo) */
	uint32_t audio_aceptado;  /* tramas AUDIO escritas en el búfer */
	uint32_t audio_lleno;     /* AUDIO descartado: búfer lleno */
	uint32_t audio_longitud;  /* AUDIO descartado: longitud mala */
	uint32_t ignoradas;       /* tramas sin respuesta descartadas (de la placa, PING/CONECTAR malos) */
	uint32_t rechazadas;      /* órdenes con ACK distinto de OK */
};

struct despacho {
	struct consola_rb *rb;
	const struct despacho_ops *ops;
	void *ctx;
	uint32_t sesion;     /* la del último CONECTAR (0: ninguno desde el arranque) */
	uint16_t ultima_seq; /* `seq` de la última trama procesada */
	struct despacho_contadores cont;
};

/* Lo que necesita el CREDITO del lado del hilo que recibe (un par coherente). */
struct despacho_instantanea {
	uint32_t sesion;
	uint16_t ultima_seq;
	uint32_t escritos; /* bloques escritos en el búfer hasta `ultima_seq` inclusive */
};

void despacho_iniciar(struct despacho *d, struct consola_rb *rb, const struct despacho_ops *ops,
		      void *ctx);

/* Procesa una trama con CRC y longitud de trama correctos (salida del decodificador). */
void despacho_trama(struct despacho *d, const struct proto_trama *t);

/* Instantánea para el CREDITO. Llamarla desde el hilo que despacha, entre dos tramas. */
void despacho_instantanea(const struct despacho *d, struct despacho_instantanea *i);

/*
 * Arma el CREDITO desde otra tarea: sesión, `ultima_seq` y `recibidos` salen de la
 * instantánea; el límite, de los bloques consumidos ahora. Productos módulo 2^32.
 */
void despacho_credito(const struct despacho_instantanea *i, const struct consola_rb *rb,
		      struct proto_credito *c);

/* ---- Ajustes ------------------------------------------------------------------------ */

/*
 * Aplica a `aj` una orden ya validada por proto_decodificar y actualiza el preset
 * vigente (`*preset`, PROTO_PRESET_NINGUNO si las bandas ya no son las de un preset).
 * SET_BANDA, SET_VOLUMEN, SILENCIO y PRESET cargar cambian `aj`; PRESET guardar no
 * cambia nada (la flash es del adaptador). `usuario`: los presets del usuario seguidos,
 * CONSOLA_NUM_BANDAS bandas cada uno (el número CONSOLA_PRESETS_FABRICA + k empieza en
 * usuario[k * CONSOLA_NUM_BANDAS]); puede ser NULL si la orden no carga uno de ellos.
 * Devuelve PROTO_RES_OK, o PROTO_RES_RANGO sin tocar nada.
 */
enum proto_resultado despacho_aplicar(struct eq_ajustes *aj, uint8_t *preset,
				      const struct proto_msg *m,
				      const struct eq_banda *usuario);

/* Llena un ESTADO con los ajustes vigentes. */
void despacho_estado(const struct eq_ajustes *aj, uint8_t preset, uint32_t sesion,
		     struct proto_estado *e);

#endif /* CONSOLA_DESPACHO_H_ */
