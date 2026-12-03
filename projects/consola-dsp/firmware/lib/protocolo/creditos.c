/*
 * Créditos acumulados (ver creditos.h y protocolo.md §7).
 */

#include "protocolo/creditos.h"

#include <string.h>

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

void proto_cred_pc_iniciar(struct proto_cred_pc *p, uint32_t sesion, uint32_t enviados_inicial)
{
	memset(p, 0, sizeof(*p));
	p->sesion = sesion;
	p->enviados = enviados_inicial;
}

void proto_cred_pc_enviada(struct proto_cred_pc *p, uint16_t seq, uint32_t bytes_audio)
{
	p->enviados += bytes_audio;
	p->hist[p->pos].seq = seq;
	p->hist[p->pos].enviados = p->enviados;
	p->pos = (p->pos + 1u) % PROTO_CRED_HISTORIA;
	if (p->n_hist < PROTO_CRED_HISTORIA) {
		p->n_hist++;
	}
}

bool proto_cred_pc_recibir(struct proto_cred_pc *p, const struct proto_credito *c)
{
	if (c->sesion != p->sesion) {
		p->sincronizado = false;
		return false;
	}
	/* De la más reciente a la más antigua: la secuencia no se repite en la historia. */
	for (uint32_t k = 0; k < p->n_hist; k++) {
		const uint32_t i = (p->pos + PROTO_CRED_HISTORIA - 1u - k) % PROTO_CRED_HISTORIA;

		if (p->hist[i].seq == c->ultima_seq) {
			/*
			 * Hasta esa trama la placa aceptó `recibidos` bytes y el PC había
			 * enviado hist[i].enviados: la diferencia traduce un contador al
			 * otro y descuenta el audio que se perdió en el camino.
			 */
			p->ajuste = c->recibidos - p->hist[i].enviados;
			p->limite = c->limite;
			p->sincronizado = true;
			return true;
		}
	}
	p->sincronizado = false;
	return false;
}

uint32_t proto_cred_pc_disponible(const struct proto_cred_pc *p)
{
	int32_t d;

	if (!p->sincronizado) {
		return 0u;
	}
	d = proto_cred_diferencia(p->limite, p->enviados + p->ajuste);
	return (d > 0) ? (uint32_t)d : 0u;
}
