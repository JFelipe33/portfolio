/*
 * Tramas y mensajes del enlace con el PC (ver protocolo.h y protocolo.md).
 *
 * Toda lectura y escritura de campos pasa por las funciones poner_... y leer_..., byte
 * a byte en little endian: el resultado no depende ni del compilador ni del orden de
 * bytes de la CPU.
 */

#include "protocolo/protocolo.h"

#include "protocolo/crc16.h"

#include <string.h>

/* ---- Campos little endian -------------------------------------------------------- */

static void poner_u16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)(v & 0xFFu);
	p[1] = (uint8_t)(v >> 8);
}

static void poner_u32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v & 0xFFu);
	p[1] = (uint8_t)((v >> 8) & 0xFFu);
	p[2] = (uint8_t)((v >> 16) & 0xFFu);
	p[3] = (uint8_t)(v >> 24);
}

static uint16_t leer_u16(const uint8_t *p)
{
	return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t leer_u32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
	       ((uint32_t)p[3] << 24);
}

/* int16 en complemento a dos, sin depender de cómo convierte el compilador. */
static void poner_i16(uint8_t *p, int16_t v)
{
	poner_u16(p, (uint16_t)v);
}

static int16_t leer_i16(const uint8_t *p)
{
	const uint16_t u = leer_u16(p);

	return (u >= 0x8000u) ? (int16_t)((int32_t)u - 0x10000) : (int16_t)u;
}

void proto_pcm_a_bytes(const int32_t *muestras, size_t n, uint8_t *bytes)
{
	for (size_t i = 0; i < n; i++) {
		const uint32_t u = (uint32_t)muestras[i];

		bytes[3u * i] = (uint8_t)u;
		bytes[3u * i + 1u] = (uint8_t)(u >> 8);
		bytes[3u * i + 2u] = (uint8_t)(u >> 16);
	}
}

void proto_bytes_a_pcm(const uint8_t *bytes, size_t n, int32_t *muestras)
{
	for (size_t i = 0; i < n; i++) {
		const uint32_t u = (uint32_t)bytes[3u * i] | ((uint32_t)bytes[3u * i + 1u] << 8) |
				   ((uint32_t)bytes[3u * i + 2u] << 16);

		/* Extensión de signo desde el bit 23. */
		muestras[i] = (int32_t)(u ^ 0x800000u) - 0x800000;
	}
}

/* ---- Tipos -------------------------------------------------------------------------- */

long proto_carga_bytes(uint8_t tipo)
{
	switch (tipo) {
	case PROTO_AUDIO:
		return (long)CONSOLA_BYTES_POR_BLOQUE;
	case PROTO_SET_BANDA:
		return PROTO_CARGA_SET_BANDA;
	case PROTO_SET_VOLUMEN:
		return PROTO_CARGA_SET_VOLUMEN;
	case PROTO_SILENCIO:
		return PROTO_CARGA_SILENCIO;
	case PROTO_PRESET:
		return PROTO_CARGA_PRESET;
	case PROTO_PING:
		return PROTO_CARGA_PING;
	case PROTO_CONECTAR:
		return PROTO_CARGA_CONECTAR;
	case PROTO_PONG:
		return PROTO_CARGA_PONG;
	case PROTO_CREDITO:
		return PROTO_CARGA_CREDITO;
	case PROTO_ESTADO:
		return PROTO_CARGA_ESTADO;
	case PROTO_ALARMA:
		return PROTO_CARGA_ALARMA;
	case PROTO_ACK:
		return PROTO_CARGA_ACK;
	default:
		return -1;
	}
}

bool proto_tipo_conocido(uint8_t tipo)
{
	return proto_carga_bytes(tipo) >= 0;
}

/* ---- Codificación -------------------------------------------------------------- */

size_t proto_trama_codificar(uint8_t tipo, uint16_t seq, const uint8_t *carga, size_t n,
			     uint8_t *salida, size_t cap)
{
	uint8_t cabecera[PROTO_CABECERA_BYTES];
	uint8_t crc_le[PROTO_CRC_BYTES];
	struct proto_cobs_cod c;
	uint16_t crc;
	size_t total;

	if (n > PROTO_CARGA_MAX || (n > 0u && carga == NULL)) {
		return 0u;
	}
	cabecera[0] = tipo;
	poner_u16(&cabecera[1], seq);
	poner_u16(&cabecera[3], (uint16_t)n);
	crc = proto_crc16_actualizar(PROTO_CRC16_INICIAL, cabecera, sizeof(cabecera));
	crc = proto_crc16_actualizar(crc, carga, n);
	poner_u16(crc_le, crc);

	proto_cobs_cod_iniciar(&c, salida, cap);
	proto_cobs_cod_agregar(&c, cabecera, sizeof(cabecera));
	proto_cobs_cod_agregar(&c, carga, n);
	proto_cobs_cod_agregar(&c, crc_le, sizeof(crc_le));
	total = proto_cobs_cod_terminar(&c);
	if (total == 0u || total >= cap) {
		return 0u; /* sin lugar para el 0x00 final */
	}
	salida[total] = PROTO_DELIMITADOR;
	return total + 1u;
}

static void poner_banda(uint8_t *p, uint8_t tipo, uint16_t f0, int16_t g, uint16_t q)
{
	p[0] = tipo;
	poner_u16(&p[1], f0);
	poner_i16(&p[3], g);
	poner_u16(&p[5], q);
}

size_t proto_codificar(const struct proto_msg *m, uint8_t *salida, size_t cap)
{
	uint8_t c[PROTO_CARGA_CONTROL_MAX];
	const long n = proto_carga_bytes(m->tipo);

	if (n < 0) {
		return 0u;
	}
	memset(c, 0, sizeof(c));
	switch (m->tipo) {
	case PROTO_AUDIO:
		/* La única carga grande: va directo del bloque al codificador, sin copia. */
		return proto_trama_codificar(m->tipo, m->seq, m->u.audio.pcm, (size_t)n, salida,
					     cap);
	case PROTO_SET_BANDA: {
		const struct proto_set_banda *s = &m->u.set_banda;

		c[0] = s->banda;
		poner_banda(&c[1], s->tipo, s->f0_hz, s->ganancia_cdb, s->q_mil);
		break;
	}
	case PROTO_SET_VOLUMEN:
		c[0] = m->u.set_volumen.volumen_pct;
		c[1] = m->u.set_volumen.bypass ? 1u : 0u;
		break;
	case PROTO_SILENCIO:
		c[0] = m->u.silencio.activo ? 1u : 0u;
		break;
	case PROTO_PRESET:
		c[0] = m->u.preset.operacion;
		c[1] = m->u.preset.numero;
		break;
	case PROTO_PING:
		poner_u32(&c[0], m->u.ping.marca);
		break;
	case PROTO_CONECTAR:
		poner_u32(&c[0], m->u.conectar.sesion);
		break;
	case PROTO_PONG:
		poner_u32(&c[0], m->u.pong.marca);
		poner_u32(&c[4], m->u.pong.tiempo_placa_us);
		break;
	case PROTO_CREDITO:
		poner_u32(&c[0], m->u.credito.sesion);
		poner_u32(&c[4], m->u.credito.limite);
		poner_u32(&c[8], m->u.credito.recibidos);
		poner_u16(&c[12], m->u.credito.ultima_seq);
		break;
	case PROTO_ESTADO: {
		const struct proto_estado *e = &m->u.estado;

		c[0] = e->version;
		c[1] = (uint8_t)((e->silencio ? PROTO_ESTADO_SILENCIO : 0u) |
				 (e->bypass ? PROTO_ESTADO_BYPASS : 0u));
		c[2] = e->volumen_pct;
		c[3] = e->preset;
		poner_u32(&c[4], e->sesion);
		poner_u32(&c[8], e->fs_hz);
		poner_u16(&c[12], e->bytes_por_bloque);
		poner_u32(&c[14], e->capacidad_bytes);
		poner_u32(&c[18], e->arranque_bytes);
		c[22] = e->n_bandas;
		for (unsigned int b = 0; b < CONSOLA_NUM_BANDAS; b++) {
			const struct proto_banda_estado *x = &e->banda[b];

			poner_banda(&c[23u + b * PROTO_BANDA_ESTADO_BYTES], x->tipo, x->f0_hz,
				    x->ganancia_cdb, x->q_mil);
		}
		break;
	}
	case PROTO_ALARMA:
		c[0] = m->u.alarma.codigo;
		poner_u32(&c[1], m->u.alarma.contador);
		break;
	case PROTO_ACK:
		poner_u16(&c[0], m->u.ack.seq);
		c[2] = m->u.ack.tipo;
		c[3] = m->u.ack.resultado;
		break;
	default:
		return 0u;
	}
	return proto_trama_codificar(m->tipo, m->seq, c, (size_t)n, salida, cap);
}

/* ---- Decodificador por flujo ------------------------------------------------------ */

static void reiniciar_trama(struct proto_decodificador *d)
{
	d->n = 0u;
	d->restante = 0u;
	d->grupo_largo = false;
	d->hay_grupo = false;
	d->descartando = false;
}

int proto_dec_iniciar(struct proto_decodificador *d, uint8_t *buf, size_t cap)
{
	if (d == NULL || buf == NULL || cap < PROTO_SOBRECARGA_BYTES) {
		return -1;
	}
	memset(d, 0, sizeof(*d));
	d->buf = buf;
	d->cap = cap;
	reiniciar_trama(d);
	return 0;
}

static void guardar(struct proto_decodificador *d, uint8_t b)
{
	if (d->n >= d->cap) {
		d->descartando = true; /* sobredimensionada: se cuenta al llegar el 0x00 */
		return;
	}
	d->buf[d->n++] = b;
}

/* Valida la trama que cerró un 0x00 (orden de las comprobaciones: protocolo.md §6). */
static bool cerrar(struct proto_decodificador *d, struct proto_trama *t)
{
	size_t largo;
	uint16_t crc;

	if (!d->hay_grupo) {
		return false; /* 0x00 repetidos: trama vacía, no es error */
	}
	if (d->descartando) {
		d->errores.longitud++;
		return false;
	}
	if (d->restante != 0u) {
		d->errores.cobs++;
		return false;
	}
	if (d->n < PROTO_SOBRECARGA_BYTES) {
		d->errores.longitud++;
		return false;
	}
	largo = d->n - PROTO_SOBRECARGA_BYTES;
	crc = proto_crc16(d->buf, d->n - PROTO_CRC_BYTES);
	if (crc != leer_u16(&d->buf[d->n - PROTO_CRC_BYTES])) {
		d->errores.crc++;
		return false;
	}
	if (leer_u16(&d->buf[3]) != largo) {
		d->errores.longitud++;
		return false;
	}
	if (!proto_tipo_conocido(d->buf[0])) {
		d->errores.desconocido++;
	}
	t->tipo = d->buf[0];
	t->seq = leer_u16(&d->buf[1]);
	t->longitud = (uint16_t)largo;
	t->carga = &d->buf[PROTO_CABECERA_BYTES];
	d->tramas++;
	return true;
}

bool proto_dec_byte(struct proto_decodificador *d, uint8_t b, struct proto_trama *t)
{
	if (b == PROTO_DELIMITADOR) {
		const bool ok = cerrar(d, t);

		reiniciar_trama(d);
		return ok;
	}
	if (d->descartando) {
		return false;
	}
	if (d->restante == 0u) {
		/* Byte de código: abre un grupo. El grupo anterior, si era corto y no era el
		 * último, aportaba un cero implícito. */
		if (d->hay_grupo && !d->grupo_largo) {
			guardar(d, 0u);
		}
		d->hay_grupo = true;
		d->grupo_largo = (b == 0xFFu);
		d->restante = (uint8_t)(b - 1u);
		return false;
	}
	guardar(d, b);
	d->restante--;
	return false;
}

size_t proto_dec_alimentar(struct proto_decodificador *d, const uint8_t *datos, size_t n,
			   struct proto_trama *t, bool *hay)
{
	size_t i = 0;

	*hay = false;
	while (i < n) {
		/*
		 * Camino rápido, con el mismo resultado que proto_dec_byte byte a byte: a 96 kHz
		 * llegan 580 kB/s y byte a byte enlace_rx usaba el 18 % del PROCPU.
		 *  - Trama descartada: salto hasta el próximo 0x00.
		 *  - Dentro de un grupo COBS: los bytes de datos se copian de una vez, hasta el
		 *    final del grupo o hasta un 0x00 (que cierra la trama y va por el camino lento).
		 */
		if (d->descartando) {
			const uint8_t *cero = memchr(&datos[i], 0, n - i);

			if (cero == NULL) {
				return n;
			}
			i = (size_t)(cero - datos);
		} else if (d->restante > 0u) {
			size_t k = n - i < d->restante ? n - i : d->restante;
			const uint8_t *cero = memchr(&datos[i], 0, k);

			if (cero != NULL) {
				k = (size_t)(cero - &datos[i]);
			}
			if (k > 0u && d->n + k <= d->cap) {
				memcpy(&d->buf[d->n], &datos[i], k);
				d->n += k;
				d->restante = (uint8_t)(d->restante - k);
				i += k;
				continue;
			}
		}
		if (proto_dec_byte(d, datos[i++], t)) {
			*hay = true;
			return i;
		}
	}
	return n;
}

/* ---- Interpretación de las cargas ------------------------------------------------- */

static bool es_bool(uint8_t v)
{
	return v <= 1u;
}

/* Rangos de una banda (diseno.md §6, consola_config.h). */
static bool banda_valida(unsigned int banda, uint8_t tipo, uint16_t f0, int16_t g, uint16_t q)
{
	const struct consola_banda_def *def;

	if (banda >= CONSOLA_NUM_BANDAS) {
		return false;
	}
	def = &consola_bandas[banda];
	return tipo == (uint8_t)def->tipo && f0 >= def->f0_min_hz && f0 <= def->f0_max_hz &&
	       g >= -CONSOLA_GANANCIA_MAX_CDB && g <= CONSOLA_GANANCIA_MAX_CDB &&
	       (g % CONSOLA_GANANCIA_PASO_CDB) == 0 && q >= def->q_min_mil && q <= def->q_max_mil;
}

static void leer_banda(const uint8_t *p, struct proto_banda_estado *x)
{
	x->tipo = p[0];
	x->f0_hz = leer_u16(&p[1]);
	x->ganancia_cdb = leer_i16(&p[3]);
	x->q_mil = leer_u16(&p[5]);
}

enum proto_resultado proto_decodificar(const struct proto_trama *t, struct proto_msg *m)
{
	const uint8_t *c = t->carga;
	const long n = proto_carga_bytes(t->tipo);
	bool ok = true;

	memset(m, 0, sizeof(*m));
	m->tipo = t->tipo;
	m->seq = t->seq;
	if (n < 0) {
		return PROTO_RES_DESCONOCIDO;
	}
	if ((long)t->longitud != n) {
		return PROTO_RES_LONGITUD;
	}
	switch (t->tipo) {
	case PROTO_AUDIO:
		m->u.audio.pcm = c;
		break;
	case PROTO_SET_BANDA: {
		struct proto_set_banda *s = &m->u.set_banda;
		struct proto_banda_estado x;

		s->banda = c[0];
		leer_banda(&c[1], &x);
		s->tipo = x.tipo;
		s->f0_hz = x.f0_hz;
		s->ganancia_cdb = x.ganancia_cdb;
		s->q_mil = x.q_mil;
		ok = banda_valida(s->banda, s->tipo, s->f0_hz, s->ganancia_cdb, s->q_mil);
		break;
	}
	case PROTO_SET_VOLUMEN:
		m->u.set_volumen.volumen_pct = c[0];
		m->u.set_volumen.bypass = (c[1] == 1u);
		ok = c[0] <= CONSOLA_VOLUMEN_MAX_PCT && es_bool(c[1]);
		break;
	case PROTO_SILENCIO:
		m->u.silencio.activo = (c[0] == 1u);
		ok = es_bool(c[0]);
		break;
	case PROTO_PRESET:
		m->u.preset.operacion = c[0];
		m->u.preset.numero = c[1];
		if (c[0] == PROTO_PRESET_CARGAR) {
			ok = c[1] < PROTO_PRESETS_TOTAL;
		} else if (c[0] == PROTO_PRESET_GUARDAR) {
			/* Solo se guardan los del usuario: los de fábrica no se pisan. */
			ok = c[1] >= CONSOLA_PRESETS_FABRICA && c[1] < PROTO_PRESETS_TOTAL;
		} else {
			ok = false;
		}
		break;
	case PROTO_PING:
		m->u.ping.marca = leer_u32(&c[0]);
		break;
	case PROTO_CONECTAR:
		m->u.conectar.sesion = leer_u32(&c[0]);
		ok = m->u.conectar.sesion != 0u; /* 0 significa "sin sesión" en CREDITO */
		break;
	case PROTO_PONG:
		m->u.pong.marca = leer_u32(&c[0]);
		m->u.pong.tiempo_placa_us = leer_u32(&c[4]);
		break;
	case PROTO_CREDITO:
		m->u.credito.sesion = leer_u32(&c[0]);
		m->u.credito.limite = leer_u32(&c[4]);
		m->u.credito.recibidos = leer_u32(&c[8]);
		m->u.credito.ultima_seq = leer_u16(&c[12]);
		break;
	case PROTO_ESTADO: {
		struct proto_estado *e = &m->u.estado;

		e->version = c[0];
		e->silencio = (c[1] & PROTO_ESTADO_SILENCIO) != 0u;
		e->bypass = (c[1] & PROTO_ESTADO_BYPASS) != 0u;
		e->volumen_pct = c[2];
		e->preset = c[3];
		e->sesion = leer_u32(&c[4]);
		e->fs_hz = leer_u32(&c[8]);
		e->bytes_por_bloque = leer_u16(&c[12]);
		e->capacidad_bytes = leer_u32(&c[14]);
		e->arranque_bytes = leer_u32(&c[18]);
		e->n_bandas = c[22];
		ok = e->version == PROTO_VERSION &&
		     (c[1] & (uint8_t)~(PROTO_ESTADO_SILENCIO | PROTO_ESTADO_BYPASS)) == 0u &&
		     e->volumen_pct <= CONSOLA_VOLUMEN_MAX_PCT &&
		     (e->preset < PROTO_PRESETS_TOTAL || e->preset == PROTO_PRESET_NINGUNO) &&
		     e->n_bandas == CONSOLA_NUM_BANDAS;
		for (unsigned int b = 0; b < CONSOLA_NUM_BANDAS; b++) {
			struct proto_banda_estado *x = &e->banda[b];

			leer_banda(&c[23u + b * PROTO_BANDA_ESTADO_BYTES], x);
			ok = ok && banda_valida(b, x->tipo, x->f0_hz, x->ganancia_cdb, x->q_mil);
		}
		break;
	}
	case PROTO_ALARMA:
		m->u.alarma.codigo = c[0];
		m->u.alarma.contador = leer_u32(&c[1]);
		ok = c[0] == PROTO_ALARMA_BUFER_VACIO || c[0] == PROTO_ALARMA_AUDIO_DETENIDO;
		break;
	case PROTO_ACK:
		m->u.ack.seq = leer_u16(&c[0]);
		m->u.ack.tipo = c[2];
		m->u.ack.resultado = c[3];
		ok = c[3] <= PROTO_RES_MAX;
		break;
	default:
		return PROTO_RES_DESCONOCIDO;
	}
	return ok ? PROTO_RES_OK : PROTO_RES_RANGO;
}
