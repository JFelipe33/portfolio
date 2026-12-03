/*
 * Batería del protocolo contra los vectores dorados (los JSON de tests/vectores, generados
 * por la referencia independiente en Python, tests/ref_protocolo).
 *
 * - CRC y COBS: el C da exactamente los mismos bytes.
 * - Mensajes válidos: el C arma, a partir de los campos del JSON, la misma trama byte a
 *   byte; y al decodificar la trama del JSON obtiene los mismos campos. Se comprueba
 *   que se compararon todos los campos del tipo, no solo los que aparecen.
 * - Mensajes inválidos: el C los rechaza con el mismo resultado de ACK.
 * - Flujos con basura y errores: el decodificador entrega las mismas tramas y cuenta
 *   los mismos errores, alimentado de una vez, byte a byte y en trozos.
 * - Créditos: el algoritmo del PC da el mismo estado tras cada evento.
 */

#include "comun/prueba.h"
#include "protocolo/cobs.h"
#include "protocolo/crc16.h"
#include "protocolo/creditos.h"
#include "protocolo/protocolo.h"
#include "protocolo/vectores.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "vectores_protocolo.inc"

#define N_ELEM(a) (sizeof(a) / sizeof((a)[0]))

SUITE(protocolo_vectores);

static uint8_t buf_trama[PROTO_TRAMA_MAX];
static uint8_t salida[PROTO_LINEA_MAX + 64];
static int16_t muestras[CONSOLA_MUESTRAS_POR_BLOQUE * CONSOLA_CANALES];

/* ---- Campos por nombre ------------------------------------------------------------ */

enum clase { U8, U16, I16, U32, BOOL };

struct desc {
	uint8_t tipo;
	const char *nombre;
	size_t off;
	enum clase clase;
};

#define D(t, n, miembro, k) {t, n, offsetof(struct proto_msg, u.miembro), k}
#define BANDA(k)                                                                           \
	D(PROTO_ESTADO, "bandas." #k ".tipo", estado.banda[k].tipo, U8),                    \
	D(PROTO_ESTADO, "bandas." #k ".f0_hz", estado.banda[k].f0_hz, U16),                  \
	D(PROTO_ESTADO, "bandas." #k ".ganancia_cdb", estado.banda[k].ganancia_cdb, I16),    \
	D(PROTO_ESTADO, "bandas." #k ".q_mil", estado.banda[k].q_mil, U16)

_Static_assert(CONSOLA_NUM_BANDAS == 5, "la tabla de campos de ESTADO lista 5 bandas");

/* Nombres de protocolo.md §4 → miembros de struct proto_msg. */
static const struct desc campos[] = {
	D(PROTO_SET_BANDA, "banda", set_banda.banda, U8),
	D(PROTO_SET_BANDA, "tipo", set_banda.tipo, U8),
	D(PROTO_SET_BANDA, "f0_hz", set_banda.f0_hz, U16),
	D(PROTO_SET_BANDA, "ganancia_cdb", set_banda.ganancia_cdb, I16),
	D(PROTO_SET_BANDA, "q_mil", set_banda.q_mil, U16),
	D(PROTO_SET_VOLUMEN, "volumen_pct", set_volumen.volumen_pct, U8),
	D(PROTO_SET_VOLUMEN, "bypass", set_volumen.bypass, BOOL),
	D(PROTO_SILENCIO, "activo", silencio.activo, BOOL),
	D(PROTO_PRESET, "operacion", preset.operacion, U8),
	D(PROTO_PRESET, "numero", preset.numero, U8),
	D(PROTO_PING, "marca", ping.marca, U32),
	D(PROTO_CONECTAR, "sesion", conectar.sesion, U32),
	D(PROTO_PONG, "marca", pong.marca, U32),
	D(PROTO_PONG, "tiempo_placa_us", pong.tiempo_placa_us, U32),
	D(PROTO_CREDITO, "sesion", credito.sesion, U32),
	D(PROTO_CREDITO, "limite", credito.limite, U32),
	D(PROTO_CREDITO, "recibidos", credito.recibidos, U32),
	D(PROTO_CREDITO, "ultima_seq", credito.ultima_seq, U16),
	D(PROTO_ESTADO, "version", estado.version, U8),
	D(PROTO_ESTADO, "silencio", estado.silencio, BOOL),
	D(PROTO_ESTADO, "bypass", estado.bypass, BOOL),
	D(PROTO_ESTADO, "volumen_pct", estado.volumen_pct, U8),
	D(PROTO_ESTADO, "preset", estado.preset, U8),
	D(PROTO_ESTADO, "sesion", estado.sesion, U32),
	D(PROTO_ESTADO, "fs_hz", estado.fs_hz, U32),
	D(PROTO_ESTADO, "bytes_por_bloque", estado.bytes_por_bloque, U16),
	D(PROTO_ESTADO, "capacidad_bytes", estado.capacidad_bytes, U32),
	D(PROTO_ESTADO, "arranque_bytes", estado.arranque_bytes, U32),
	D(PROTO_ESTADO, "n_bandas", estado.n_bandas, U8),
	BANDA(0),
	BANDA(1),
	BANDA(2),
	BANDA(3),
	BANDA(4),
	D(PROTO_ALARMA, "codigo", alarma.codigo, U8),
	D(PROTO_ALARMA, "contador", alarma.contador, U32),
	D(PROTO_ACK, "seq", ack.seq, U16),
	D(PROTO_ACK, "tipo", ack.tipo, U8),
	D(PROTO_ACK, "resultado", ack.resultado, U8),
};

static const struct desc *buscar(uint8_t tipo, const char *nombre)
{
	for (size_t i = 0; i < N_ELEM(campos); i++) {
		if (campos[i].tipo == tipo && strcmp(campos[i].nombre, nombre) == 0) {
			return &campos[i];
		}
	}
	return NULL;
}

static unsigned int campos_del_tipo(uint8_t tipo)
{
	unsigned int n = 0;

	for (size_t i = 0; i < N_ELEM(campos); i++) {
		n += (campos[i].tipo == tipo) ? 1u : 0u;
	}
	return n;
}

static void poner(struct proto_msg *m, const struct desc *d, int64_t v)
{
	uint8_t *p = (uint8_t *)m + d->off;

	switch (d->clase) {
	case U8: {
		uint8_t x = (uint8_t)v;
		memcpy(p, &x, sizeof(x));
		break;
	}
	case U16: {
		uint16_t x = (uint16_t)v;
		memcpy(p, &x, sizeof(x));
		break;
	}
	case I16: {
		int16_t x = (int16_t)v;
		memcpy(p, &x, sizeof(x));
		break;
	}
	case U32: {
		uint32_t x = (uint32_t)v;
		memcpy(p, &x, sizeof(x));
		break;
	}
	case BOOL: {
		bool x = (v != 0);
		memcpy(p, &x, sizeof(x));
		break;
	}
	}
}

static int64_t leer(const struct proto_msg *m, const struct desc *d)
{
	const uint8_t *p = (const uint8_t *)m + d->off;

	switch (d->clase) {
	case U8: {
		uint8_t x;
		memcpy(&x, p, sizeof(x));
		return x;
	}
	case U16: {
		uint16_t x;
		memcpy(&x, p, sizeof(x));
		return x;
	}
	case I16: {
		int16_t x;
		memcpy(&x, p, sizeof(x));
		return x;
	}
	case U32: {
		uint32_t x;
		memcpy(&x, p, sizeof(x));
		return x;
	}
	case BOOL: {
		bool x;
		memcpy(&x, p, sizeof(x));
		return x ? 1 : 0;
	}
	}
	return -1;
}

/* Decodifica una trama completa del enlace; devuelve true si salió exactamente una. */
static bool una_trama(struct proto_decodificador *d, const uint8_t *bytes, size_t n,
		      struct proto_trama *t)
{
	unsigned int tramas = 0;

	VERIFICAR_IGUAL(proto_dec_iniciar(d, buf_trama, sizeof(buf_trama)), 0);
	for (size_t i = 0; i < n; i++) {
		if (proto_dec_byte(d, bytes[i], t)) {
			tramas++;
			VERIFICAR_IGUAL(i, n - 1u); /* la trama termina en su único 0x00 */
		}
	}
	return tramas == 1u;
}

/* ---- CRC y COBS ------------------------------------------------------------------- */

PRUEBA(protocolo_vectores, crc16)
{
	VERIFICAR(N_ELEM(vec_crcs) > 0u);
	for (size_t i = 0; i < N_ELEM(vec_crcs); i++) {
		const struct vec_crc *v = &vec_crcs[i];
		const size_t mitad = v->n / 2u;
		uint16_t crc;

		VERIFICAR_IGUAL(proto_crc16(v->datos, v->n), v->crc);
		/* Por partes da lo mismo. */
		crc = proto_crc16_actualizar(PROTO_CRC16_INICIAL, v->datos, mitad);
		VERIFICAR_IGUAL(proto_crc16_actualizar(crc, v->datos + mitad, v->n - mitad), v->crc);
	}
}

PRUEBA(protocolo_vectores, cobs)
{
	static uint8_t dec[2048];

	VERIFICAR(N_ELEM(vec_cobs_casos) > 0u);
	for (size_t i = 0; i < N_ELEM(vec_cobs_casos); i++) {
		const struct vec_cobs *v = &vec_cobs_casos[i];
		uint8_t *justo;

		VERIFICAR(v->n_salida <= sizeof(salida) && v->n_entrada <= sizeof(dec));
		if (v->n_salida > sizeof(salida) || v->n_entrada > sizeof(dec)) {
			continue;
		}
		/* Capacidad exacta, al final del arreglo: ASan vería un byte de más. */
		justo = salida + sizeof(salida) - v->n_salida;
		VERIFICAR_IGUAL(proto_cobs_codificar(v->entrada, v->n_entrada, justo, v->n_salida),
				v->n_salida);
		VERIFICAR(memcmp(justo, v->salida, v->n_salida) == 0);
		VERIFICAR_IGUAL(proto_cobs_codificar(v->entrada, v->n_entrada, justo + 1,
						     v->n_salida - 1u),
				0u);
		VERIFICAR_IGUAL(proto_cobs_decodificar(v->salida, v->n_salida,
						       dec + sizeof(dec) - v->n_entrada, v->n_entrada),
				v->n_entrada);
		VERIFICAR(memcmp(dec + sizeof(dec) - v->n_entrada, v->entrada, v->n_entrada) == 0);
		if (v->n_entrada > 0u) {
			VERIFICAR_IGUAL(proto_cobs_decodificar(v->salida, v->n_salida,
							       dec + sizeof(dec) - v->n_entrada + 1u,
							       v->n_entrada - 1u),
					-1);
		}
	}
}

/* ---- Mensajes --------------------------------------------------------------------- */

PRUEBA(protocolo_vectores, mensajes_validos_codificar)
{
	static struct proto_msg m;

	VERIFICAR(N_ELEM(vec_validos) > 0u);
	for (size_t i = 0; i < N_ELEM(vec_validos); i++) {
		const struct vec_mensaje *v = &vec_validos[i];
		static uint8_t pcm[CONSOLA_BYTES_POR_BLOQUE];
		uint8_t *justo = salida + sizeof(salida) - v->n_trama;

		memset(&m, 0, sizeof(m));
		m.tipo = v->codigo;
		m.seq = v->seq;
		for (size_t k = 0; k < v->n_campos; k++) {
			const struct desc *d = buscar(v->codigo, v->campos[k].nombre);

			VERIFICAR(d != NULL);
			if (d != NULL) {
				poner(&m, d, v->campos[k].valor);
			}
		}
		VERIFICAR_IGUAL(v->n_campos, campos_del_tipo(v->codigo));
		if (v->codigo == PROTO_AUDIO) {
			VERIFICAR_IGUAL(v->n_muestras, N_ELEM(muestras));
			proto_pcm_a_bytes(v->muestras, v->n_muestras, pcm);
			m.u.audio.pcm = pcm;
		}
		VERIFICAR_IGUAL(proto_codificar(&m, justo, v->n_trama), v->n_trama);
		VERIFICAR(memcmp(justo, v->trama, v->n_trama) == 0);
		/* Un byte menos de capacidad: no cabe y lo dice. */
		VERIFICAR_IGUAL(proto_codificar(&m, justo + 1, v->n_trama - 1u), 0u);
	}
}

PRUEBA(protocolo_vectores, mensajes_validos_decodificar)
{
	static struct proto_decodificador d;
	static struct proto_msg m;
	struct proto_trama t = {0};

	for (size_t i = 0; i < N_ELEM(vec_validos); i++) {
		const struct vec_mensaje *v = &vec_validos[i];

		VERIFICAR(una_trama(&d, v->trama, v->n_trama, &t));
		VERIFICAR_IGUAL(t.tipo, v->codigo);
		VERIFICAR_IGUAL(t.seq, v->seq);
		VERIFICAR_IGUAL(t.longitud, v->n_carga);
		VERIFICAR(memcmp(t.carga, v->carga, v->n_carga) == 0);
		VERIFICAR_IGUAL(proto_decodificar(&t, &m), PROTO_RES_OK);
		VERIFICAR_IGUAL(m.tipo, v->codigo);
		VERIFICAR_IGUAL(m.seq, v->seq);
		for (size_t k = 0; k < v->n_campos; k++) {
			const struct desc *c = buscar(v->codigo, v->campos[k].nombre);

			VERIFICAR(c != NULL);
			if (c != NULL) {
				VERIFICAR_IGUAL(leer(&m, c), v->campos[k].valor);
			}
		}
		if (v->codigo == PROTO_AUDIO) {
			proto_bytes_a_pcm(m.u.audio.pcm, N_ELEM(muestras), muestras);
			VERIFICAR(memcmp(muestras, v->muestras, sizeof(muestras)) == 0);
		}
		VERIFICAR_IGUAL(d.errores.cobs + d.errores.crc + d.errores.longitud +
					d.errores.desconocido,
				0u);
	}
}

static enum proto_resultado resultado(const char *nombre)
{
	if (strcmp(nombre, "rango") == 0) {
		return PROTO_RES_RANGO;
	}
	if (strcmp(nombre, "longitud") == 0) {
		return PROTO_RES_LONGITUD;
	}
	if (strcmp(nombre, "desconocido") == 0) {
		return PROTO_RES_DESCONOCIDO;
	}
	return PROTO_RES_OK; /* no debe pasar: haría fallar la comparación */
}

PRUEBA(protocolo_vectores, mensajes_invalidos)
{
	static struct proto_decodificador d;
	static struct proto_msg m;
	struct proto_trama t = {0};

	VERIFICAR(N_ELEM(vec_invalidos) > 0u);
	for (size_t i = 0; i < N_ELEM(vec_invalidos); i++) {
		const struct vec_mensaje *v = &vec_invalidos[i];
		const enum proto_resultado esperado = resultado(v->resultado);

		VERIFICAR(esperado != PROTO_RES_OK);
		/* La trama en sí está bien formada: se entrega y la rechaza la interpretación. */
		VERIFICAR(una_trama(&d, v->trama, v->n_trama, &t));
		VERIFICAR_IGUAL(d.errores.desconocido, (esperado == PROTO_RES_DESCONOCIDO) ? 1u : 0u);
		VERIFICAR_IGUAL(proto_decodificar(&t, &m), esperado);
		VERIFICAR_IGUAL(m.seq, v->seq);
	}
}

/* ---- Flujos ---------------------------------------------------------------------- */

static void comprobar_flujo(const struct vec_flujo *f, unsigned int modo)
{
	static struct proto_decodificador d;
	struct proto_trama t = {0};
	size_t entregadas = 0;
	size_t pos = 0;
	size_t trozo = 1;

	VERIFICAR_IGUAL(proto_dec_iniciar(&d, buf_trama, VEC_FLUJO_CAPACIDAD), 0);
	while (pos < f->n) {
		/* modo 0: todo de una vez; 1: byte a byte; 2: trozos de 1, 2, 3, ..., 97. */
		size_t pedir = (modo == 0u) ? f->n - pos : (modo == 1u) ? 1u : trozo;
		size_t k;
		bool hay;

		if (pedir > f->n - pos) {
			pedir = f->n - pos;
		}
		k = proto_dec_alimentar(&d, f->bytes + pos, pedir, &t, &hay);
		VERIFICAR(k >= 1u && k <= pedir);
		pos += k;
		trozo = (trozo % 97u) + 1u;
		if (!hay) {
			continue;
		}
		VERIFICAR(entregadas < f->n_tramas);
		if (entregadas < f->n_tramas) {
			const struct vec_trama *e = &f->tramas[entregadas];

			VERIFICAR_IGUAL(PROTO_SOBRECARGA_BYTES + t.longitud, e->n);
			VERIFICAR(memcmp(d.buf, e->crudo, e->n) == 0);
			VERIFICAR(t.carga == d.buf + PROTO_CABECERA_BYTES);
		}
		entregadas++;
	}
	VERIFICAR_IGUAL(entregadas, f->n_tramas);
	VERIFICAR_IGUAL(d.tramas, f->n_tramas);
	VERIFICAR_IGUAL(d.errores.cobs, f->err_cobs);
	VERIFICAR_IGUAL(d.errores.longitud, f->err_longitud);
	VERIFICAR_IGUAL(d.errores.crc, f->err_crc);
	VERIFICAR_IGUAL(d.errores.desconocido, f->err_desconocido);
}

PRUEBA(protocolo_vectores, flujos)
{
	VERIFICAR(N_ELEM(vec_flujos) > 0u);
	VERIFICAR_IGUAL(VEC_FLUJO_CAPACIDAD, PROTO_TRAMA_MAX);
	for (size_t i = 0; i < N_ELEM(vec_flujos); i++) {
		for (unsigned int modo = 0; modo < 3u; modo++) {
			comprobar_flujo(&vec_flujos[i], modo);
		}
	}
}

/* ---- Créditos ---------------------------------------------------------------------- */

PRUEBA(protocolo_vectores, creditos)
{
	static struct proto_cred_pc pc;

	VERIFICAR_IGUAL(VEC_CRED_BYTES_AUDIO, CONSOLA_BYTES_POR_BLOQUE);
	VERIFICAR_IGUAL(VEC_CRED_HISTORIA, PROTO_CRED_HISTORIA);
	VERIFICAR(N_ELEM(vec_creditos) > 0u);
	for (size_t i = 0; i < N_ELEM(vec_creditos); i++) {
		const struct vec_cred_escenario *e = &vec_creditos[i];

		for (size_t k = 0; k < e->n; k++) {
			const struct vec_cred_evento *ev = &e->eventos[k];
			struct proto_credito c;

			switch (ev->op) {
			case VEC_INICIAR:
				proto_cred_pc_iniciar(&pc, ev->a, ev->b);
				break;
			case VEC_ENVIADA:
				proto_cred_pc_enviada(&pc, (uint16_t)ev->a, ev->b);
				break;
			case VEC_CREDITO:
				c.sesion = ev->a;
				c.limite = ev->b;
				c.recibidos = ev->c;
				c.ultima_seq = (uint16_t)ev->d;
				VERIFICAR_IGUAL(proto_cred_pc_recibir(&pc, &c), ev->sincronizado != 0);
				break;
			}
			VERIFICAR_IGUAL(pc.sincronizado, ev->sincronizado != 0);
			VERIFICAR_IGUAL(proto_cred_pc_disponible(&pc), ev->disponible);
		}
	}
}
