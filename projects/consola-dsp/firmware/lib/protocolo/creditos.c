/*
 * Créditos acumulados (ver creditos.h y protocolo.md §7).
 */

#include "protocolo/creditos.h"

int32_t proto_cred_diferencia(uint32_t a, uint32_t b)
{
	const uint32_t d = a - b;

	/* Conversión explícita a complemento a dos, sin depender de la del compilador. */
	return (d >= 0x80000000u) ? -(int32_t)(~d) - 1 : (int32_t)d;
}

void proto_credito_placa(const struct consola_rb *rb, uint32_t sesion, uint16_t ultima_seq,
			 struct proto_credito *c)
{
	const uint32_t escritos = consola_rb_total_escritos(rb);
	const uint32_t leidos = consola_rb_total_leidos(rb);

	c->sesion = sesion;
	c->ultima_seq = ultima_seq;
	c->recibidos = escritos * rb->bytes_por_bloque;
	c->limite = (leidos + rb->capacidad) * rb->bytes_por_bloque;
}
