/* Decisiones por bloque del hilo de audio (ver ciclo.h). */

#include "dsp/ciclo.h"

void ciclo_iniciar(struct ciclo *c)
{
	c->estado = CICLO_ESPERANDO;
	c->sanos = 0;
	c->xsmt = false;
	c->vacios = 0;
}

CONSOLA_RUTA_DURA struct ciclo_paso ciclo_bloque(struct ciclo *c, uint32_t ocupados,
						  bool generador)
{
	struct ciclo_paso p = {false, false};

	if (generador) {
		return p; /* el tono no usa el búfer: ni lo consume ni cuenta vacíos */
	}
	if (c->estado != CICLO_SONANDO) {
		if (ocupados >= CONSOLA_ARRANQUE_BLOQUES) {
			c->estado = CICLO_SONANDO;
			p.consumir = true;
		}
		return p;
	}
	if (ocupados > 0u) {
		p.consumir = true;
	} else {
		p.vacio = true;
		c->vacios++;
		c->estado = CICLO_ESPERANDO;
	}
	return p;
}

CONSOLA_RUTA_DURA bool ciclo_xsmt(struct ciclo *c, bool sano, bool silencio, uint32_t umbral)
{
	if (silencio || !sano) {
		c->sanos = 0;
		c->xsmt = false;
	} else {
		if (c->sanos < umbral) {
			c->sanos++;
		}
		c->xsmt = c->sanos >= umbral;
	}
	return c->xsmt;
}
