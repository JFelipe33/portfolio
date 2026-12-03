/*
 * Despacho de tramas en la placa: audio al búfer, órdenes al adaptador, respuestas.
 * Ver despacho.h y protocolo.md §5 y §7.
 */

#include "protocolo/despacho.h"

#include <stddef.h>
#include <string.h>

void despacho_iniciar(struct despacho *d, struct consola_rb *rb, const struct despacho_ops *ops,
		      void *ctx)
{
	memset(d, 0, sizeof(*d));
	d->rb = rb;
	d->ops = ops;
	d->ctx = ctx;
}

static void responder(struct despacho *d, const struct proto_msg *m)
{
	if (d->ops != NULL && d->ops->responder != NULL) {
		d->ops->responder(d->ctx, m);
	}
}

static void ack(struct despacho *d, const struct proto_trama *t, uint8_t resultado)
{
	struct proto_msg r;

	memset(&r, 0, sizeof(r));
	r.tipo = PROTO_ACK;
	r.u.ack.seq = t->seq;
	r.u.ack.tipo = t->tipo;
	r.u.ack.resultado = resultado;
	if (resultado != PROTO_RES_OK) {
		d->cont.rechazadas++;
	}
	responder(d, &r);
}

/* Un bloque de AUDIO al búfer: se acepta entero o se descarta (no suma a `recibidos`). */
static void audio(struct despacho *d, const struct proto_msg *m)
{
	void *ranura = consola_rb_reservar(d->rb);

	if (ranura == NULL) {
		d->cont.audio_lleno++;
		return;
	}
	/* Del orden de bytes del enlace (little endian) al int16 nativo que lee el APPCPU. */
	proto_bytes_a_pcm(m->u.audio.pcm, (size_t)CONSOLA_MUESTRAS_POR_BLOQUE * CONSOLA_CANALES,
			  (int16_t *)ranura);
	(void)consola_rb_confirmar(d->rb);
	d->cont.audio_aceptado++;
}

static bool es_orden(uint8_t tipo)
{
	return tipo == PROTO_SET_BANDA || tipo == PROTO_SET_VOLUMEN || tipo == PROTO_SILENCIO ||
	       tipo == PROTO_PRESET;
}

void despacho_trama(struct despacho *d, const struct proto_trama *t)
{
	struct proto_msg m;
	const enum proto_resultado res = proto_decodificar(t, &m);

	d->cont.tramas++;

	if (res == PROTO_RES_DESCONOCIDO) {
		ack(d, t, PROTO_RES_DESCONOCIDO);
	} else if ((t->tipo & PROTO_TIPO_DE_PLACA) != 0u) {
		d->cont.ignoradas++; /* una trama de la placa no tiene sentido en este lado */
	} else if (t->tipo == PROTO_AUDIO) {
		if (res == PROTO_RES_OK) {
			audio(d, &m);
		} else {
			d->cont.audio_longitud++; /* AUDIO no se confirma: se descarta y se cuenta */
		}
	} else if (es_orden(t->tipo)) {
		int r = (int)res;

		if (res == PROTO_RES_OK) {
			r = (d->ops != NULL && d->ops->orden != NULL) ? d->ops->orden(d->ctx, &m)
								      : (int)PROTO_RES_FALLA;
		}
		if (r != DESPACHO_DIFERIDO) {
			ack(d, t, (uint8_t)r);
		}
	} else if (res != PROTO_RES_OK) {
		d->cont.ignoradas++; /* PING o CONECTAR con longitud o rango malos: sin respuesta */
	} else if (t->tipo == PROTO_PING) {
		struct proto_msg r;

		memset(&r, 0, sizeof(r));
		r.tipo = PROTO_PONG;
		r.u.pong.marca = m.u.ping.marca;
		responder(d, &r);
	} else if (t->tipo == PROTO_CONECTAR) {
		struct proto_msg r;

		d->sesion = m.u.conectar.sesion;
		memset(&r, 0, sizeof(r));
		r.tipo = PROTO_ESTADO;
		r.u.estado.sesion = d->sesion;
		responder(d, &r);
	}

	/* Toda trama del PC con CRC correcto cuenta como procesada (protocolo.md §7). */
	d->ultima_seq = t->seq;
}

void despacho_instantanea(const struct despacho *d, struct despacho_instantanea *i)
{
	i->sesion = d->sesion;
	i->ultima_seq = d->ultima_seq;
	i->escritos = consola_rb_total_escritos(d->rb);
}

void despacho_credito(const struct despacho_instantanea *i, const struct consola_rb *rb,
		      struct proto_credito *c)
{
	c->sesion = i->sesion;
	c->ultima_seq = i->ultima_seq;
	c->recibidos = i->escritos * rb->bytes_por_bloque;
	c->limite = (consola_rb_total_leidos(rb) + rb->capacidad) * rb->bytes_por_bloque;
}

/* ---- Ajustes ------------------------------------------------------------------------ */

enum proto_resultado despacho_aplicar(struct eq_ajustes *aj, uint8_t *preset,
				      const struct proto_msg *m,
				      const struct eq_banda *usuario)
{
	switch (m->tipo) {
	case PROTO_SET_BANDA: {
		const struct proto_set_banda *s = &m->u.set_banda;

		if (s->banda >= CONSOLA_NUM_BANDAS) {
			return PROTO_RES_RANGO;
		}
		aj->banda[s->banda].f0_hz = s->f0_hz;
		aj->banda[s->banda].ganancia_cdb = s->ganancia_cdb;
		aj->banda[s->banda].q_mil = s->q_mil;
		*preset = PROTO_PRESET_NINGUNO;
		return PROTO_RES_OK;
	}
	case PROTO_SET_VOLUMEN:
		if (m->u.set_volumen.volumen_pct > CONSOLA_VOLUMEN_MAX_PCT) {
			return PROTO_RES_RANGO;
		}
		aj->volumen_pct = m->u.set_volumen.volumen_pct;
		aj->bypass = m->u.set_volumen.bypass;
		return PROTO_RES_OK;
	case PROTO_SILENCIO:
		aj->silencio = m->u.silencio.activo;
		return PROTO_RES_OK;
	case PROTO_PRESET: {
		const unsigned int n = m->u.preset.numero;

		if (n >= PROTO_PRESETS_TOTAL) {
			return PROTO_RES_RANGO;
		}
		if (m->u.preset.operacion == PROTO_PRESET_GUARDAR) {
			return n >= CONSOLA_PRESETS_FABRICA ? PROTO_RES_OK : PROTO_RES_RANGO;
		}
		if (m->u.preset.operacion != PROTO_PRESET_CARGAR) {
			return PROTO_RES_RANGO;
		}
		if (n < CONSOLA_PRESETS_FABRICA) {
			(void)eq_preset_aplicar(n, aj);
		} else if (usuario != NULL) {
			memcpy(aj->banda, &usuario[(n - CONSOLA_PRESETS_FABRICA) * CONSOLA_NUM_BANDAS],
			       sizeof(aj->banda));
		} else {
			return PROTO_RES_FALLA;
		}
		*preset = (uint8_t)n;
		return PROTO_RES_OK;
	}
	default:
		return PROTO_RES_DESCONOCIDO;
	}
}

void despacho_estado(const struct eq_ajustes *aj, uint8_t preset, uint32_t sesion,
		     struct proto_estado *e)
{
	memset(e, 0, sizeof(*e));
	e->version = PROTO_VERSION;
	e->silencio = aj->silencio;
	e->bypass = aj->bypass;
	e->volumen_pct = aj->volumen_pct;
	e->preset = preset;
	e->sesion = sesion;
	e->fs_hz = CONSOLA_FS_HZ;
	e->bytes_por_bloque = CONSOLA_BYTES_POR_BLOQUE;
	e->capacidad_bytes = CONSOLA_BUFER_BYTES;
	e->arranque_bytes = CONSOLA_ARRANQUE_BLOQUES * CONSOLA_BYTES_POR_BLOQUE;
	e->n_bandas = CONSOLA_NUM_BANDAS;
	for (unsigned int b = 0; b < CONSOLA_NUM_BANDAS; b++) {
		e->banda[b].tipo = (uint8_t)consola_bandas[b].tipo;
		e->banda[b].f0_hz = (uint16_t)aj->banda[b].f0_hz;
		e->banda[b].ganancia_cdb = (int16_t)aj->banda[b].ganancia_cdb;
		e->banda[b].q_mil = (uint16_t)aj->banda[b].q_mil;
	}
}
