/*
 * COBS: codificación por partes y decodificación de bloque (ver cobs.h).
 */

#include "protocolo/cobs.h"

/* Un grupo lleva como mucho 254 bytes sin ceros; su código vale entonces 0xFF. */
#define COBS_CODIGO_MAX 0xFFu

/* Reserva el lugar del código de un grupo nuevo. */
static void abrir_grupo(struct proto_cobs_cod *c)
{
	if (c->pos >= c->cap) {
		c->desborde = true;
		return;
	}
	c->pos_codigo = c->pos++;
	c->codigo = 1u;
	c->abierto = true;
}

static void cerrar_grupo(struct proto_cobs_cod *c)
{
	if (!c->desborde) {
		c->salida[c->pos_codigo] = c->codigo;
	}
	c->abierto = false;
}

void proto_cobs_cod_iniciar(struct proto_cobs_cod *c, uint8_t *salida, size_t cap)
{
	c->salida = salida;
	c->cap = cap;
	c->pos = 0u;
	c->pos_codigo = 0u;
	c->codigo = 1u;
	c->abierto = false;
	c->desborde = false;
	/* Siempre hay al menos un grupo: la entrada vacía se codifica como 0x01. */
	abrir_grupo(c);
}

void proto_cobs_cod_agregar(struct proto_cobs_cod *c, const uint8_t *datos, size_t n)
{
	for (size_t i = 0; i < n && !c->desborde; i++) {
		/* Tras un grupo de 254 bytes el siguiente se abre solo si llega otro byte. */
		if (!c->abierto) {
			abrir_grupo(c);
			if (c->desborde) {
				return;
			}
		}
		if (datos[i] == 0u) {
			/* El cero lo representa el fin del grupo; el que sigue existe siempre,
			 * aunque quede vacío (el cero final de la entrada se codifica así). */
			cerrar_grupo(c);
			abrir_grupo(c);
			continue;
		}
		if (c->pos >= c->cap) {
			c->desborde = true;
			return;
		}
		c->salida[c->pos++] = datos[i];
		c->codigo++;
		if (c->codigo == COBS_CODIGO_MAX) {
			cerrar_grupo(c);
		}
	}
}

size_t proto_cobs_cod_terminar(struct proto_cobs_cod *c)
{
	if (c->abierto) {
		cerrar_grupo(c);
	}
	return c->desborde ? 0u : c->pos;
}

size_t proto_cobs_codificar(const uint8_t *entrada, size_t n, uint8_t *salida, size_t cap)
{
	struct proto_cobs_cod c;

	proto_cobs_cod_iniciar(&c, salida, cap);
	proto_cobs_cod_agregar(&c, entrada, n);
	return proto_cobs_cod_terminar(&c);
}

long proto_cobs_decodificar(const uint8_t *entrada, size_t n, uint8_t *salida, size_t cap)
{
	size_t i = 0;
	size_t pos = 0;

	if (n == 0u) {
		return -1;
	}
	while (i < n) {
		const uint8_t codigo = entrada[i++];

		if (codigo == 0u) {
			return -1;
		}
		for (uint8_t k = 1u; k < codigo; k++) {
			if (i >= n || entrada[i] == 0u || pos >= cap) {
				return -1;
			}
			salida[pos++] = entrada[i++];
		}
		/* Cero implícito al final de cada grupo corto, salvo el último. */
		if (codigo < COBS_CODIGO_MAX && i < n) {
			if (pos >= cap) {
				return -1;
			}
			salida[pos++] = 0u;
		}
	}
	return (long)pos;
}
