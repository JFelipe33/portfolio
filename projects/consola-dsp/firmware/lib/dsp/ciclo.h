/*
 * Decisiones por bloque del hilo de audio del APPCPU (diseno.md §5 y §9), sin
 * Zephyr para probarlas en el PC:
 *
 *   Arranque y vacíos. Espera a que el búfer tenga CONSOLA_ARRANQUE_BLOQUES (130 ms)
 *   antes de sonar. Sonando, toma un bloque por periodo; si no hay, entrega la rampa
 *   a silencio (dsp con entrada NULL), cuenta un vacío y vuelve a esperar el arranque,
 *   para no sonar a tirones con un búfer casi vacío. Con el generador no usa el búfer.
 *
 *   XSMT. Sube solo tras `umbral` bloques sanos seguidos sin SILENCIO; un SILENCIO o un
 *   bloque no sano lo baja en el acto y reinicia la cuenta. Estado seguro = bajo.
 */

#ifndef CONSOLA_CICLO_H_
#define CONSOLA_CICLO_H_

#include <stdbool.h>
#include <stdint.h>

#include "config/consola_config.h"

/* Mismos valores que enum consola_audio_estado (common/compartida.h lo comprueba). */
enum ciclo_estado {
	CICLO_INICIO = 0,
	CICLO_ESPERANDO = 1,
	CICLO_SONANDO = 2,
};

struct ciclo {
	uint32_t estado; /* enum ciclo_estado */
	uint32_t sanos;  /* bloques sanos seguidos sin SILENCIO */
	bool xsmt;       /* nivel pedido para XSMT (true = suena) */
	uint32_t vacios; /* vacíos contados */
};

struct ciclo_paso {
	bool consumir; /* tomar un bloque del búfer en este periodo */
	bool vacio;    /* este periodo es un vacío (contarlo, pulsar su pin) */
};

void ciclo_iniciar(struct ciclo *c);

/* Al empezar el bloque, con los bloques que hay en el búfer. */
struct ciclo_paso ciclo_bloque(struct ciclo *c, uint32_t ocupados, bool generador);

/* Al terminar el bloque. Devuelve el nivel de XSMT. */
bool ciclo_xsmt(struct ciclo *c, bool sano, bool silencio, uint32_t umbral);

#endif /* CONSOLA_CICLO_H_ */
