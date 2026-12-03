/*
 * Batería propia del protocolo (firmware/lib/protocolo), sin referencia externa; la
 * comparación con la referencia en Python está en casos_vectores.c.
 *
 * - CRC: valor de comprobación y la forma sin tabla frente a la de bit a bit.
 * - COBS: ida y vuelta, sin ceros en la salida, cota de tamaño, capacidad exacta y
 *   entradas inválidas.
 * - Ida y vuelta de todos los mensajes con bordes de rango y valores al azar.
 * - Trama partida en cualquier punto y varias tramas seguidas en trozos al azar.
 * - Fuzz: PRUEBA_FUZZ_TRAMAS (10^5) tramas con bits invertidos, truncadas,
 *   concatenadas y con basura; las sanas que empiezan tras un 0x00 llegan intactas y
 *   nada lee ni escribe fuera de los búferes (la variante _asan lo vigila). También
 *   cargas al azar directo a proto_decodificar, y bloques al azar al decodificador COBS.
 * - Créditos: diferencia con signo, límite de la placa con contadores que dan la
 *   vuelta y un modelo PC ↔ placa con el búfer circular real, retrasos y pérdidas: el
 *   PC que respeta el límite nunca lo desborda; el que suma "bytes libres", sí.
 *
 * Los búferes que se pasan con capacidad exacta van al final de un arreglo: un byte
 * fuera de límites cae en la zona roja de ASan.
 */

#include "comun/prueba.h"
#include "config/consola_config.h"
#include "protocolo/cobs.h"
#include "protocolo/crc16.h"
#include "protocolo/creditos.h"
#include "protocolo/protocolo.h"
#include "ringbuf/ringbuf.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifndef PRUEBA_FUZZ_TRAMAS
#define PRUEBA_FUZZ_TRAMAS 100000u
#endif

#define BLQ CONSOLA_BYTES_POR_BLOQUE
#define N_MUESTRAS (CONSOLA_MUESTRAS_POR_BLOQUE * CONSOLA_CANALES)

SUITE(protocolo);

/* ---- Azar reproducible ---------------------------------------------------------- */

static uint32_t semilla = 1u;

static uint32_t azar(void)
{
	uint32_t x = semilla;

	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	semilla = x;
	return x;
}

/* Entero en [a, b]. */
static uint32_t entre(uint32_t a, uint32_t b)
{
	const uint32_t ancho = b - a + 1u; /* 0 si el rango son los 2^32 valores */

	return (ancho == 0u) ? azar() : a + azar() % ancho;
}

/* ---- Búferes compartidos por los casos (estáticos: la pila de ztest es chica) ---- */

static uint8_t buf_trama[PROTO_TRAMA_MAX];
static uint8_t linea[PROTO_LINEA_MAX];
static uint8_t pcm[BLQ];
static uint8_t flujo[64 * 1024];
static struct proto_decodificador dec;
static struct proto_msg msg;
static struct proto_msg leido;

/* ---- CRC --------------------------------------------------------------------------- */

static uint16_t crc_bit_a_bit(const uint8_t *d, size_t n)
{
	uint16_t crc = 0xFFFFu;

	for (size_t i = 0; i < n; i++) {
		crc ^= (uint16_t)(d[i] << 8);
		for (int b = 0; b < 8; b++) {
			crc = (crc & 0x8000u) ? (uint16_t)((crc << 1) ^ 0x1021u) : (uint16_t)(crc << 1);
		}
	}
	return crc;
}

PRUEBA(protocolo, crc16_comprobacion)
{
	static const uint8_t texto[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};

	VERIFICAR_IGUAL(proto_crc16(texto, sizeof(texto)), PROTO_CRC16_COMPROBACION);
	VERIFICAR_IGUAL(PROTO_CRC16_COMPROBACION, 0x29B1u);
	VERIFICAR_IGUAL(proto_crc16(texto, 0), 0xFFFFu);
	semilla = 0xC4C4u;
	for (int i = 0; i < 2000; i++) {
		const size_t n = entre(0, 600);

		for (size_t k = 0; k < n; k++) {
			flujo[k] = (uint8_t)azar();
		}
		VERIFICAR_IGUAL(proto_crc16(flujo, n), crc_bit_a_bit(flujo, n));
	}
}

/* ---- COBS --------------------------------------------------------------------------- */

/* Datos al azar con densidad de ceros variable (de ninguno a casi todos). */
static void llenar_azar(uint8_t *d, size_t n)
{
	const uint32_t pcero = entre(0, 4) == 0 ? entre(0, 255) : entre(0, 8);

	for (size_t k = 0; k < n; k++) {
		const uint8_t v = (uint8_t)entre(1, 255);

		d[k] = ((azar() & 0xFFu) < pcero) ? 0u : v;
	}
}

PRUEBA(protocolo, cobs_ida_y_vuelta)
{
	static uint8_t entrada[2000];
	static uint8_t cod[PROTO_COBS_MAX(2000u)];
	static uint8_t dec_buf[2000];

	semilla = 0xC0B5u;
	for (int i = 0; i < 5000; i++) {
		const size_t n = (i < 600) ? (size_t)i : entre(0, sizeof(entrada));
		size_t m;

		llenar_azar(entrada, n);
		m = proto_cobs_codificar(entrada, n, cod, sizeof(cod));
		VERIFICAR(m >= n + 1u && m <= PROTO_COBS_MAX(n));
		VERIFICAR(memchr(cod, 0, m) == NULL);
		/* Uno menos de capacidad y la capacidad exacta, al final del arreglo (en ese
		 * orden: el intento fallido deja bytes escritos). */
		VERIFICAR_IGUAL(proto_cobs_codificar(entrada, n, cod + sizeof(cod) - m + 1u, m - 1u),
				0u);
		VERIFICAR_IGUAL(proto_cobs_codificar(entrada, n, cod + sizeof(cod) - m, m), m);
		VERIFICAR_IGUAL(proto_cobs_decodificar(cod + sizeof(cod) - m, m,
						       dec_buf + sizeof(dec_buf) - n, n),
				(long)n);
		VERIFICAR(memcmp(dec_buf + sizeof(dec_buf) - n, entrada, n) == 0);
	}
}

PRUEBA(protocolo, cobs_invalido)
{
	static const uint8_t con_cero[] = {0x03, 0x11, 0x00};
	static const uint8_t cortado[] = {0x05, 0x11, 0x22};
	static const uint8_t codigo_cero[] = {0x00};
	static uint8_t basura[3000];
	static uint8_t out[3000];

	VERIFICAR_IGUAL(proto_cobs_decodificar(con_cero, sizeof(con_cero), out, sizeof(out)), -1);
	VERIFICAR_IGUAL(proto_cobs_decodificar(cortado, sizeof(cortado), out, sizeof(out)), -1);
	VERIFICAR_IGUAL(proto_cobs_decodificar(codigo_cero, 1, out, sizeof(out)), -1);
	VERIFICAR_IGUAL(proto_cobs_decodificar(cortado, 0, out, sizeof(out)), -1);
	/* La forma no canónica con 0x01 tras un grupo de 254 da los mismos datos. */
	{
		static uint8_t largo[256];
		static uint8_t datos[254];

		largo[0] = 0xFFu;
		for (int k = 0; k < 254; k++) {
			largo[1 + k] = (uint8_t)(k + 1);
		}
		largo[255] = 0x01u;
		VERIFICAR_IGUAL(proto_cobs_decodificar(largo, 256, datos, sizeof(datos)), 254);
		VERIFICAR_IGUAL(proto_cobs_decodificar(largo, 255, datos, sizeof(datos)), 254);
		VERIFICAR_IGUAL(proto_cobs_codificar(datos, 254, largo, sizeof(largo)), 255u);
	}
	/* Basura: nunca se sale del búfer de salida, que va con capacidad al azar. */
	semilla = 0xBA5Au;
	for (int i = 0; i < 20000; i++) {
		const size_t n = entre(0, sizeof(basura));
		const size_t cap = entre(0, sizeof(out));
		long r;

		for (size_t k = 0; k < n; k++) {
			basura[k] = (uint8_t)azar();
		}
		r = proto_cobs_decodificar(basura + sizeof(basura) - n, n, out + sizeof(out) - cap, cap);
		VERIFICAR(r >= -1 && r <= (long)cap);
	}
}

/* ---- Mensajes al azar y en sus bordes ---------------------------------------------- */

/* Valor al azar, con probabilidad alta de ser un borde del rango [a, b]. */
static uint32_t valor(uint32_t a, uint32_t b)
{
	switch (entre(0, 5)) {
	case 0:
		return a;
	case 1:
		return b;
	case 2:
		return (a < b) ? a + 1u : a;
	case 3:
		return (a < b) ? b - 1u : b;
	default:
		return entre(a, b);
	}
}

static void banda_azar(unsigned int k, struct proto_banda_estado *x)
{
	const struct consola_banda_def *def = &consola_bandas[k];
	const uint32_t pasos = CONSOLA_GANANCIA_MAX_CDB / CONSOLA_GANANCIA_PASO_CDB;

	x->tipo = (uint8_t)def->tipo;
	x->f0_hz = (uint16_t)valor(def->f0_min_hz, def->f0_max_hz);
	x->ganancia_cdb =
		(int16_t)(((int32_t)valor(0, 2u * pasos) - (int32_t)pasos) * CONSOLA_GANANCIA_PASO_CDB);
	x->q_mil = (uint16_t)valor(def->q_min_mil, def->q_max_mil);
}

static const uint8_t tipos[] = {
	PROTO_AUDIO, PROTO_SET_BANDA, PROTO_SET_VOLUMEN, PROTO_SILENCIO, PROTO_PRESET, PROTO_PING,
	PROTO_CONECTAR, PROTO_PONG, PROTO_CREDITO, PROTO_ESTADO, PROTO_ALARMA, PROTO_ACK,
};
#define N_TIPOS (sizeof(tipos) / sizeof(tipos[0]))

/* Mensaje válido al azar del tipo indicado (AUDIO usa `pcm`, que también se rellena). */
static void mensaje_azar(uint8_t tipo, struct proto_msg *m)
{
	memset(m, 0, sizeof(*m));
	m->tipo = tipo;
	m->seq = (uint16_t)valor(0, 0xFFFFu);
	switch (tipo) {
	case PROTO_AUDIO:
		for (size_t k = 0; k < sizeof(pcm); k++) {
			pcm[k] = (entre(0, 3) == 0) ? 0u : (uint8_t)azar();
		}
		m->u.audio.pcm = pcm;
		break;
	case PROTO_SET_BANDA: {
		struct proto_banda_estado x;
		const unsigned int k = entre(0, CONSOLA_NUM_BANDAS - 1u);

		banda_azar(k, &x);
		m->u.set_banda.banda = (uint8_t)k;
		m->u.set_banda.tipo = x.tipo;
		m->u.set_banda.f0_hz = x.f0_hz;
		m->u.set_banda.ganancia_cdb = x.ganancia_cdb;
		m->u.set_banda.q_mil = x.q_mil;
		break;
	}
	case PROTO_SET_VOLUMEN:
		m->u.set_volumen.volumen_pct = (uint8_t)valor(0, CONSOLA_VOLUMEN_MAX_PCT);
		m->u.set_volumen.bypass = entre(0, 1) != 0u;
		break;
	case PROTO_SILENCIO:
		m->u.silencio.activo = entre(0, 1) != 0u;
		break;
	case PROTO_PRESET:
		m->u.preset.operacion = (uint8_t)entre(0, 1);
		m->u.preset.numero = (uint8_t)((m->u.preset.operacion == PROTO_PRESET_GUARDAR)
						       ? valor(CONSOLA_PRESETS_FABRICA,
							       PROTO_PRESETS_TOTAL - 1u)
						       : valor(0, PROTO_PRESETS_TOTAL - 1u));
		break;
	case PROTO_PING:
		m->u.ping.marca = valor(0, 0xFFFFFFFFu);
		break;
	case PROTO_CONECTAR:
		m->u.conectar.sesion = valor(1, 0xFFFFFFFFu);
		break;
	case PROTO_PONG:
		m->u.pong.marca = valor(0, 0xFFFFFFFFu);
		m->u.pong.tiempo_placa_us = valor(0, 0xFFFFFFFFu);
		break;
	case PROTO_CREDITO:
		m->u.credito.sesion = valor(0, 0xFFFFFFFFu);
		m->u.credito.limite = valor(0, 0xFFFFFFFFu);
		m->u.credito.recibidos = valor(0, 0xFFFFFFFFu);
		m->u.credito.ultima_seq = (uint16_t)valor(0, 0xFFFFu);
		break;
	case PROTO_ESTADO: {
		struct proto_estado *e = &m->u.estado;

		e->version = PROTO_VERSION;
		e->silencio = entre(0, 1) != 0u;
		e->bypass = entre(0, 1) != 0u;
		e->volumen_pct = (uint8_t)valor(0, CONSOLA_VOLUMEN_MAX_PCT);
		e->preset = (entre(0, 4) == 0) ? PROTO_PRESET_NINGUNO
					       : (uint8_t)valor(0, PROTO_PRESETS_TOTAL - 1u);
		e->sesion = valor(0, 0xFFFFFFFFu);
		e->fs_hz = CONSOLA_FS_HZ;
		e->bytes_por_bloque = BLQ;
		e->capacidad_bytes = CONSOLA_BUFER_BYTES;
		e->arranque_bytes = CONSOLA_ARRANQUE_BLOQUES * BLQ;
		e->n_bandas = CONSOLA_NUM_BANDAS;
		for (unsigned int k = 0; k < CONSOLA_NUM_BANDAS; k++) {
			banda_azar(k, &e->banda[k]);
		}
		break;
	}
	case PROTO_ALARMA:
		m->u.alarma.codigo = (uint8_t)entre(PROTO_ALARMA_BUFER_VACIO, PROTO_ALARMA_AUDIO_DETENIDO);
		m->u.alarma.contador = valor(0, 0xFFFFFFFFu);
		break;
	case PROTO_ACK:
		m->u.ack.seq = (uint16_t)valor(0, 0xFFFFu);
		m->u.ack.tipo = (uint8_t)azar();
		m->u.ack.resultado = (uint8_t)valor(0, PROTO_RES_MAX);
		break;
	default:
		break;
	}
}

/* ¿Dos mensajes son iguales? (AUDIO: mismos bytes; ESTADO y demás: campo a campo). */
static bool iguales(const struct proto_msg *a, const struct proto_msg *b)
{
	if (a->tipo != b->tipo || a->seq != b->seq) {
		return false;
	}
	switch (a->tipo) {
	case PROTO_AUDIO:
		return memcmp(a->u.audio.pcm, b->u.audio.pcm, BLQ) == 0;
	case PROTO_SET_BANDA:
		return a->u.set_banda.banda == b->u.set_banda.banda &&
		       a->u.set_banda.tipo == b->u.set_banda.tipo &&
		       a->u.set_banda.f0_hz == b->u.set_banda.f0_hz &&
		       a->u.set_banda.ganancia_cdb == b->u.set_banda.ganancia_cdb &&
		       a->u.set_banda.q_mil == b->u.set_banda.q_mil;
	case PROTO_SET_VOLUMEN:
		return a->u.set_volumen.volumen_pct == b->u.set_volumen.volumen_pct &&
		       a->u.set_volumen.bypass == b->u.set_volumen.bypass;
	case PROTO_SILENCIO:
		return a->u.silencio.activo == b->u.silencio.activo;
	case PROTO_PRESET:
		return a->u.preset.operacion == b->u.preset.operacion &&
		       a->u.preset.numero == b->u.preset.numero;
	case PROTO_PING:
		return a->u.ping.marca == b->u.ping.marca;
	case PROTO_CONECTAR:
		return a->u.conectar.sesion == b->u.conectar.sesion;
	case PROTO_PONG:
		return a->u.pong.marca == b->u.pong.marca &&
		       a->u.pong.tiempo_placa_us == b->u.pong.tiempo_placa_us;
	case PROTO_CREDITO:
		return a->u.credito.sesion == b->u.credito.sesion &&
		       a->u.credito.limite == b->u.credito.limite &&
		       a->u.credito.recibidos == b->u.credito.recibidos &&
		       a->u.credito.ultima_seq == b->u.credito.ultima_seq;
	case PROTO_ESTADO: {
		const struct proto_estado *x = &a->u.estado;
		const struct proto_estado *y = &b->u.estado;
		bool ok = x->version == y->version && x->silencio == y->silencio &&
			  x->bypass == y->bypass && x->volumen_pct == y->volumen_pct &&
			  x->preset == y->preset && x->sesion == y->sesion && x->fs_hz == y->fs_hz &&
			  x->bytes_por_bloque == y->bytes_por_bloque &&
			  x->capacidad_bytes == y->capacidad_bytes &&
			  x->arranque_bytes == y->arranque_bytes && x->n_bandas == y->n_bandas;

		for (unsigned int k = 0; k < CONSOLA_NUM_BANDAS; k++) {
			ok = ok && x->banda[k].tipo == y->banda[k].tipo &&
			     x->banda[k].f0_hz == y->banda[k].f0_hz &&
			     x->banda[k].ganancia_cdb == y->banda[k].ganancia_cdb &&
			     x->banda[k].q_mil == y->banda[k].q_mil;
		}
		return ok;
	}
	case PROTO_ALARMA:
		return a->u.alarma.codigo == b->u.alarma.codigo &&
		       a->u.alarma.contador == b->u.alarma.contador;
	case PROTO_ACK:
		return a->u.ack.seq == b->u.ack.seq && a->u.ack.tipo == b->u.ack.tipo &&
		       a->u.ack.resultado == b->u.ack.resultado;
	default:
		return false;
	}
}

/* Codifica `m` en `linea` (capacidad exacta comprobada) y devuelve el largo. */
static size_t codificar(const struct proto_msg *m)
{
	const size_t n = proto_codificar(m, linea, sizeof(linea));

	VERIFICAR(n > PROTO_SOBRECARGA_BYTES && n <= sizeof(linea));
	VERIFICAR_IGUAL(linea[n - 1u], 0u);
	VERIFICAR(memchr(linea, 0, n - 1u) == NULL);
	return n;
}

/* Decodifica una trama y la compara con `m`. */
static void comprobar_trama(const struct proto_trama *t, const struct proto_msg *m)
{
	VERIFICAR_IGUAL(proto_decodificar(t, &leido), PROTO_RES_OK);
	VERIFICAR(iguales(m, &leido));
}

PRUEBA(protocolo, ida_y_vuelta_todos_los_mensajes)
{
	struct proto_trama t = {0};
	unsigned int por_tipo[N_TIPOS] = {0};

	semilla = 0x1DA1u;
	VERIFICAR_IGUAL(proto_dec_iniciar(&dec, buf_trama, sizeof(buf_trama)), 0);
	for (int i = 0; i < 6000; i++) {
		const unsigned int k = (unsigned int)i % N_TIPOS;
		size_t n;
		size_t entregadas = 0;

		mensaje_azar(tipos[k], &msg);
		n = codificar(&msg);
		/* La misma trama con capacidad exacta, al final del arreglo, y con uno menos. */
		VERIFICAR_IGUAL(proto_codificar(&msg, linea + sizeof(linea) - n, n), n);
		VERIFICAR_IGUAL(proto_codificar(&msg, linea + sizeof(linea) - n + 1u, n - 1u), 0u);
		n = codificar(&msg);
		for (size_t b = 0; b < n; b++) {
			if (proto_dec_byte(&dec, linea[b], &t)) {
				entregadas++;
				comprobar_trama(&t, &msg);
			}
		}
		VERIFICAR_IGUAL(entregadas, 1u);
		VERIFICAR_IGUAL((long)t.longitud, proto_carga_bytes(tipos[k]));
		por_tipo[k]++;
	}
	for (unsigned int k = 0; k < N_TIPOS; k++) {
		VERIFICAR(por_tipo[k] > 0u);
	}
	VERIFICAR_IGUAL(dec.errores.cobs + dec.errores.crc + dec.errores.longitud +
				dec.errores.desconocido,
			0u);
	VERIFICAR(!proto_tipo_conocido(0x00));
	VERIFICAR(!proto_tipo_conocido(0x08));
	VERIFICAR(!proto_tipo_conocido(0x86));
	VERIFICAR_IGUAL(proto_codificar(&(struct proto_msg){.tipo = 0x42}, linea, sizeof(linea)), 0u);
}

PRUEBA(protocolo, tamanos)
{
	/* Los tamaños que promete protocolo.md §3. */
	VERIFICAR_IGUAL(PROTO_CARGA_MAX, 1764u);
	VERIFICAR_IGUAL(PROTO_TRAMA_MAX, 1771u);
	VERIFICAR_IGUAL(PROTO_LINEA_MAX, 1779u);
	VERIFICAR_IGUAL(PROTO_CARGA_ESTADO, 58u);
	/* La peor trama de audio (sin ningún cero) ocupa exactamente PROTO_LINEA_MAX. */
	memset(pcm, 0x55, sizeof(pcm));
	memset(&msg, 0, sizeof(msg));
	msg.tipo = PROTO_AUDIO;
	msg.seq = 0x5555u;
	msg.u.audio.pcm = pcm;
	VERIFICAR(proto_codificar(&msg, linea, sizeof(linea)) <= PROTO_LINEA_MAX);
	/* Bordes: sin capacidad o sin datos no se arma nada. */
	VERIFICAR_IGUAL(proto_codificar(&msg, linea, 0), 0u);
	msg.u.audio.pcm = NULL;
	VERIFICAR_IGUAL(proto_codificar(&msg, linea, sizeof(linea)), 0u);
	VERIFICAR_IGUAL(proto_trama_codificar(PROTO_PING, 0, pcm, PROTO_CARGA_MAX + 1u, linea,
					      sizeof(linea)),
			0u);
	VERIFICAR_IGUAL(proto_dec_iniciar(&dec, buf_trama, PROTO_SOBRECARGA_BYTES - 1u), -1);
	VERIFICAR_IGUAL(proto_dec_iniciar(&dec, NULL, sizeof(buf_trama)), -1);
}

/* ---- Trama partida y varias seguidas --------------------------------------------- */

PRUEBA(protocolo, trama_partida_en_cualquier_punto)
{
	struct proto_trama t = {0};

	semilla = 0x5917u;
	for (unsigned int k = 0; k < N_TIPOS; k++) {
		size_t n;

		mensaje_azar(tipos[k], &msg);
		n = codificar(&msg);
		for (size_t corte = 0; corte <= n; corte++) {
			size_t entregadas = 0;
			size_t pos = 0;

			VERIFICAR_IGUAL(proto_dec_iniciar(&dec, buf_trama, sizeof(buf_trama)), 0);
			/* Primero [0, corte), después el resto. */
			for (int parte = 0; parte < 2; parte++) {
				const size_t fin = (parte == 0) ? corte : n;

				while (pos < fin) {
					bool hay;

					pos += proto_dec_alimentar(&dec, linea + pos, fin - pos, &t,
								   &hay);
					if (hay) {
						entregadas++;
						comprobar_trama(&t, &msg);
					}
				}
			}
			VERIFICAR_IGUAL(entregadas, 1u);
		}
	}
}

PRUEBA(protocolo, varias_tramas_en_trozos_al_azar)
{
	static struct proto_msg enviados[64];
	static uint8_t pcm_copias[4][BLQ];
	struct proto_trama t = {0};

	semilla = 0x7A0Du;
	for (int ronda = 0; ronda < 50; ronda++) {
		size_t total = 0;
		size_t n_msg = 0;
		size_t recibidos = 0;
		size_t pos = 0;
		unsigned int audios = 0;

		/* Hasta 64 mensajes seguidos (a lo sumo 4 de audio), con 0x00 extra a veces. */
		while (n_msg < 64u) {
			const uint8_t tipo = tipos[entre(0, N_TIPOS - 1u)];
			size_t n;

			if (tipo == PROTO_AUDIO && audios == 4u) {
				continue;
			}
			mensaje_azar(tipo, &enviados[n_msg]);
			if (tipo == PROTO_AUDIO) {
				memcpy(pcm_copias[audios], pcm, BLQ);
				enviados[n_msg].u.audio.pcm = pcm_copias[audios++];
			}
			n = codificar(&enviados[n_msg]);
			if (total + n + 2u > sizeof(flujo)) {
				break;
			}
			if (entre(0, 9) == 0) {
				flujo[total++] = 0u;
			}
			memcpy(&flujo[total], linea, n);
			total += n;
			n_msg++;
		}
		VERIFICAR_IGUAL(proto_dec_iniciar(&dec, buf_trama, sizeof(buf_trama)), 0);
		while (pos < total) {
			size_t pedir = entre(1, 3000);
			bool hay;

			if (pedir > total - pos) {
				pedir = total - pos;
			}
			pos += proto_dec_alimentar(&dec, &flujo[pos], pedir, &t, &hay);
			if (hay) {
				VERIFICAR(recibidos < n_msg);
				if (recibidos < n_msg) {
					comprobar_trama(&t, &enviados[recibidos]);
				}
				recibidos++;
			}
		}
		VERIFICAR_IGUAL(recibidos, n_msg);
		VERIFICAR_IGUAL(dec.tramas, n_msg);
		VERIFICAR_IGUAL(dec.errores.cobs + dec.errores.crc + dec.errores.longitud, 0u);
	}
}

/* ---- Fuzz ----------------------------------------------------------------------------- */

/*
 * Arma el flujo de un lote: tramas sanas y dañadas (bit invertido, truncada, basura
 * antes, basura con ceros, trama gigante, solo basura). Para cada trama sana anota
 * dónde termina y si empieza justo después de un 0x00 (o al inicio): esas deben llegar
 * intactas, pase lo que pase con las vecinas.
 */
#define LOTE_MAX 512u

struct esperada {
	size_t fin;       /* índice de su 0x00 en el flujo */
	bool protegida;   /* empieza tras un 0x00: debe llegar */
	struct proto_msg m;
	uint8_t pcm[BLQ];
	bool es_audio;
};

static struct esperada esperadas[LOTE_MAX];

PRUEBA(protocolo, fuzz_tramas_corruptas)
{
	struct proto_trama t = {0};
	uint32_t generadas = 0;
	uint32_t sanas_protegidas = 0;
	uint32_t sanas_recibidas = 0;
	uint32_t entregadas_total = 0;
	uint32_t errores_total = 0;

	semilla = 0xF022u;
	/* Capacidad a veces menor que la trama máxima: el audio se vuelve sobredimensionado. */
	while (generadas < PRUEBA_FUZZ_TRAMAS) {
		const size_t cap = (entre(0, 7) == 0) ? entre(PROTO_SOBRECARGA_BYTES, 200)
						      : sizeof(buf_trama);
		size_t total = 0;
		size_t n_esp = 0;
		size_t sig = 0;
		const uint32_t lote = entre(1, 300);

		for (uint32_t i = 0; i < lote && generadas < PRUEBA_FUZZ_TRAMAS; i++) {
			/* Pocas de audio: son 1779 bytes cada una. */
			const uint8_t tipo = (entre(0, 30) == 0) ? PROTO_AUDIO : tipos[entre(1, N_TIPOS - 1u)];
			const uint32_t dano = entre(0, 9);
			size_t n;

			mensaje_azar(tipo, &msg);
			n = codificar(&msg);
			if (total + n + 64u > sizeof(flujo) || n_esp == LOTE_MAX) {
				break;
			}
			generadas++;
			switch (dano) {
			case 0: /* un bit invertido (puede crear o borrar un 0x00) */
				linea[entre(0, (uint32_t)n - 1u)] ^= (uint8_t)(1u << entre(0, 7));
				break;
			case 1: /* truncada: falta el final, a veces también el 0x00 */
				n = entre(1, (uint32_t)n - 1u);
				break;
			case 2: { /* basura sin ceros delante: se pega a la trama */
				const uint32_t g = entre(1, 40);

				for (uint32_t k = 0; k < g; k++) {
					flujo[total++] = (uint8_t)entre(1, 255);
				}
				break;
			}
			case 3: { /* basura cualquiera con ceros delante */
				const uint32_t g = entre(1, 40);

				for (uint32_t k = 0; k < g; k++) {
					flujo[total++] = (uint8_t)azar();
				}
				break;
			}
			case 4: /* varios bits */
				for (int k = 0; k < 5; k++) {
					linea[entre(0, (uint32_t)n - 1u)] ^= (uint8_t)azar();
				}
				break;
			default: /* sana */
				break;
			}
			if (dano >= 5u || dano == 3u || dano == 2u) {
				/* La trama misma está intacta (puede llevar basura delante). */
				struct esperada *e = &esperadas[n_esp++];
				const bool tras_cero = (dano == 2u) ? false
						     : (total == 0u) || flujo[total - 1u] == 0u;

				e->fin = total + n - 1u;
				e->protegida = tras_cero;
				e->m = msg;
				e->es_audio = (tipo == PROTO_AUDIO);
				if (e->es_audio) {
					memcpy(e->pcm, pcm, BLQ);
					e->m.u.audio.pcm = e->pcm;
				}
			}
			memcpy(&flujo[total], linea, n);
			total += n;
		}
		/* Alimentación byte a byte o en trozos al azar. */
		VERIFICAR_IGUAL(proto_dec_iniciar(&dec, buf_trama + sizeof(buf_trama) - cap, cap), 0);
		{
			size_t pos = 0;
			const bool de_a_uno = entre(0, 1) == 0u;

			while (pos < total) {
				size_t pedir = de_a_uno ? 1u : entre(1, 4000);
				size_t k;
				bool hay;

				if (pedir > total - pos) {
					pedir = total - pos;
				}
				k = proto_dec_alimentar(&dec, &flujo[pos], pedir, &t, &hay);
				pos += k;
				VERIFICAR(dec.n <= dec.cap);
				if (!hay) {
					continue;
				}
				entregadas_total++;
				VERIFICAR(t.carga >= dec.buf && t.carga + t.longitud <= dec.buf + dec.cap);
				/* Toda trama entregada se puede interpretar sin salirse. */
				(void)proto_decodificar(&t, &leido);
				/* ¿Es una sana que debía llegar? Se busca por la posición del 0x00. */
				while (sig < n_esp && esperadas[sig].fin < pos - 1u) {
					sig++;
				}
				if (sig < n_esp && esperadas[sig].fin == pos - 1u &&
				    esperadas[sig].protegida) {
					const struct esperada *e = &esperadas[sig];
					const size_t largo = (size_t)proto_carga_bytes(e->m.tipo) +
							     PROTO_SOBRECARGA_BYTES;

					if (largo <= cap) {
						comprobar_trama(&t, &e->m);
						sanas_recibidas++;
					}
				}
			}
		}
		/* Las sanas protegidas que caben deben haber llegado todas. */
		for (size_t k = 0; k < n_esp; k++) {
			const size_t largo = (size_t)proto_carga_bytes(esperadas[k].m.tipo) +
					     PROTO_SOBRECARGA_BYTES;

			if (esperadas[k].protegida && largo <= cap) {
				sanas_protegidas++;
			}
		}
		VERIFICAR_IGUAL(sanas_recibidas, sanas_protegidas);
		errores_total += dec.errores.cobs + dec.errores.crc + dec.errores.longitud;
	}
	VERIFICAR_IGUAL(generadas, PRUEBA_FUZZ_TRAMAS);
	/* El fuzz de verdad ejercitó los dos caminos. */
	VERIFICAR(sanas_protegidas > PRUEBA_FUZZ_TRAMAS / 4u);
	VERIFICAR(errores_total > PRUEBA_FUZZ_TRAMAS / 10u);
	VERIFICAR(entregadas_total >= sanas_protegidas);
}

PRUEBA(protocolo, fuzz_cargas_al_azar)
{
	/* proto_decodificar con cualquier tipo, longitud y contenido (sin pasar por el CRC),
	 * con la carga al final del arreglo: nunca lee fuera de [carga, carga + longitud). */
	static uint8_t carga[PROTO_CARGA_MAX];
	struct proto_trama t = {0};
	uint32_t ok = 0;
	uint32_t rango = 0;

	semilla = 0xCA26u;
	for (uint32_t i = 0; i < PRUEBA_FUZZ_TRAMAS; i++) {
		const uint8_t tipo = (entre(0, 3) == 0) ? (uint8_t)azar() : tipos[entre(0, N_TIPOS - 1u)];
		const long exacta = proto_carga_bytes(tipo);
		const size_t n = (exacta >= 0 && entre(0, 3) != 0) ? (size_t)exacta
								    : entre(0, PROTO_CARGA_MAX);
		enum proto_resultado r;

		for (size_t k = 0; k < n; k++) {
			carga[sizeof(carga) - n + k] = (uint8_t)azar();
		}
		t.tipo = tipo;
		t.seq = (uint16_t)azar();
		t.longitud = (uint16_t)n;
		t.carga = carga + sizeof(carga) - n;
		r = proto_decodificar(&t, &leido);
		VERIFICAR(r == PROTO_RES_OK || r == PROTO_RES_RANGO || r == PROTO_RES_LONGITUD ||
			  r == PROTO_RES_DESCONOCIDO);
		VERIFICAR_IGUAL(r == PROTO_RES_DESCONOCIDO, exacta < 0);
		VERIFICAR_IGUAL(r == PROTO_RES_LONGITUD, exacta >= 0 && (long)n != exacta);
		ok += (r == PROTO_RES_OK) ? 1u : 0u;
		rango += (r == PROTO_RES_RANGO) ? 1u : 0u;
		/* Lo que se acepta se vuelve a codificar igual. */
		if (r == PROTO_RES_OK) {
			const size_t m = proto_codificar(&leido, linea, sizeof(linea));
			struct proto_trama t2 = {0};
			size_t entregadas = 0;

			VERIFICAR(m > 0u);
			VERIFICAR_IGUAL(proto_dec_iniciar(&dec, buf_trama, sizeof(buf_trama)), 0);
			for (size_t b = 0; b < m; b++) {
				if (proto_dec_byte(&dec, linea[b], &t2)) {
					entregadas++;
					VERIFICAR_IGUAL(t2.longitud, n);
					/* Una carga aceptada no tiene bits sin significado:
					 * se reconstruye byte a byte. */
					VERIFICAR(memcmp(t2.carga, t.carga, n) == 0);
				}
			}
			VERIFICAR_IGUAL(entregadas, 1u);
		}
	}
	VERIFICAR(ok > 0u && rango > 0u);
}

/* ---- Créditos --------------------------------------------------------------------- */

PRUEBA(protocolo, creditos_diferencia_con_signo)
{
	VERIFICAR_IGUAL(proto_cred_diferencia(5u, 3u), 2);
	VERIFICAR_IGUAL(proto_cred_diferencia(3u, 5u), -2);
	VERIFICAR_IGUAL(proto_cred_diferencia(2u, 0xFFFFFFFEu), 4);  /* dio la vuelta */
	VERIFICAR_IGUAL(proto_cred_diferencia(0xFFFFFFFEu, 2u), -4);
	VERIFICAR_IGUAL(proto_cred_diferencia(0x7FFFFFFFu, 0u), 0x7FFFFFFF);
	VERIFICAR_IGUAL(proto_cred_diferencia(0x80000000u, 0u), (int32_t)(-0x7FFFFFFF - 1));
}

PRUEBA(protocolo, creditos_limite_de_la_placa)
{
	static uint8_t memoria[CONSOLA_BUFER_BYTES];
	static struct consola_rb rb;
	struct proto_credito c;
	/* Contador de bloques justo antes de que el de bytes (× 1764) dé la vuelta. */
	const uint32_t inicio = (uint32_t)(0x100000000ull / BLQ) - 2u;

	VERIFICAR_IGUAL(consola_rb_iniciar_en(&rb, memoria, CONSOLA_BUFER_BLOQUES, BLQ, inicio), 0);
	proto_credito_placa(&rb, 7u, 33u, &c);
	VERIFICAR_IGUAL(c.sesion, 7u);
	VERIFICAR_IGUAL(c.ultima_seq, 33u);
	VERIFICAR_IGUAL(proto_cred_diferencia(c.limite, c.recibidos), (int32_t)CONSOLA_BUFER_BYTES);
	for (int i = 0; i < 10; i++) {
		VERIFICAR_IGUAL(consola_rb_escribir(&rb, pcm, 1u), 1u);
	}
	proto_credito_placa(&rb, 7u, 34u, &c);
	VERIFICAR_IGUAL(c.recibidos, (uint32_t)((inicio + 10u) * (uint32_t)BLQ));
	VERIFICAR(c.recibidos < (uint32_t)(inicio * (uint32_t)BLQ)); /* el de bytes dio la vuelta */
	VERIFICAR_IGUAL(proto_cred_diferencia(c.limite, c.recibidos),
			(int32_t)((CONSOLA_BUFER_BLOQUES - 10u) * BLQ));
	VERIFICAR_IGUAL(consola_rb_leer(&rb, pcm, 1u), 1u);
	proto_credito_placa(&rb, 7u, 34u, &c);
	VERIFICAR_IGUAL(proto_cred_diferencia(c.limite, c.recibidos),
			(int32_t)((CONSOLA_BUFER_BLOQUES - 9u) * BLQ));
	/* También cuando da la vuelta el contador de bloques. */
	VERIFICAR_IGUAL(consola_rb_iniciar_en(&rb, memoria, CONSOLA_BUFER_BLOQUES, BLQ, 0xFFFFFFFEu), 0);
	for (int i = 0; i < 5; i++) {
		VERIFICAR_IGUAL(consola_rb_escribir(&rb, pcm, 1u), 1u);
	}
	proto_credito_placa(&rb, 1u, 0u, &c);
	VERIFICAR_IGUAL(proto_cred_diferencia(c.limite, c.recibidos),
			(int32_t)((CONSOLA_BUFER_BLOQUES - 5u) * BLQ));
}

/*
 * Modelo PC ↔ placa, sin emular la placa: solo el búfer circular real, los mensajes
 * CREDITO codificados y decodificados de verdad, y dos colas FIFO con retraso al azar.
 * Cada paso es un periodo de bloque (10 ms): el consumidor saca un bloque (a veces se
 * detiene un rato), la placa procesa lo que llegó y envía un CREDITO. Se pierden
 * tramas de audio, de control y créditos. Hay reinicios de la placa y del PC.
 */
#define COLA_MAX 4096u

struct en_vuelo {
	uint32_t llega; /* paso en que llega */
	uint8_t tipo;   /* AUDIO o CONECTAR (PC → placa); CREDITO (placa → PC) */
	uint16_t seq;
	uint32_t sesion;
	uint8_t linea[PROTO_COBS_MAX(PROTO_SOBRECARGA_BYTES + PROTO_CARGA_CREDITO) + 1u];
	size_t n;
};

struct cola {
	struct en_vuelo e[COLA_MAX];
	uint32_t ini;
	uint32_t fin;
	uint32_t ultima_llegada;
};

static struct cola a_placa;
static struct cola a_pc;

static struct en_vuelo *meter(struct cola *c, uint32_t ahora, uint32_t retraso_max)
{
	struct en_vuelo *e = &c->e[c->fin % COLA_MAX];
	uint32_t llega = ahora + entre(0, retraso_max);

	VERIFICAR(c->fin - c->ini < COLA_MAX);
	/* FIFO: el enlace serie no reordena. */
	if (llega < c->ultima_llegada) {
		llega = c->ultima_llegada;
	}
	c->ultima_llegada = llega;
	e->llega = llega;
	c->fin++;
	return e;
}

static struct en_vuelo *sacar(struct cola *c, uint32_t ahora)
{
	if (c->ini == c->fin || c->e[c->ini % COLA_MAX].llega > ahora) {
		return NULL;
	}
	return &c->e[c->ini++ % COLA_MAX];
}

struct resultado_modelo {
	uint32_t desbordes;    /* bloques que llegaron con el búfer lleno */
	uint32_t consumidos;   /* bloques reproducidos */
	uint32_t vacios;       /* periodos sin bloque (consumidor activo) */
	uint32_t reinicios;
};

/*
 * `ingenuo`: el PC suma los "bytes libres" de cada CREDITO como si fueran nuevos
 * (lo que el revisor advirtió que desborda). Sirve de control negativo: demuestra que
 * el modelo detecta un desborde cuando lo hay.
 */
static struct resultado_modelo modelo(uint32_t pasos, uint32_t contador_placa,
				      uint32_t enviados_pc, bool ingenuo)
{
	static uint8_t memoria[CONSOLA_BUFER_BYTES];
	static struct consola_rb rb;
	static struct proto_cred_pc pc;
	static struct proto_decodificador d;
	struct resultado_modelo r = {0};
	uint32_t sesion_placa = 0;
	uint16_t ultima_seq = 0;
	uint16_t seq_pc = 0;
	uint32_t sesion_pc = 0x51u;
	bool conectar_pendiente = true;
	uint32_t pausa = 0;
	uint32_t saldo_ingenuo = 0;
	struct proto_trama t = {0};

	memset(&a_placa, 0, sizeof(a_placa));
	memset(&a_pc, 0, sizeof(a_pc));
	VERIFICAR_IGUAL(consola_rb_iniciar_en(&rb, memoria, CONSOLA_BUFER_BLOQUES, BLQ,
					      contador_placa),
			0);
	VERIFICAR_IGUAL(proto_dec_iniciar(&d, buf_trama, sizeof(buf_trama)), 0);
	proto_cred_pc_iniciar(&pc, sesion_pc, enviados_pc);

	for (uint32_t ahora = 0; ahora < pasos; ahora++) {
		struct en_vuelo *e;

		/* ---- PC: procesa créditos y envía lo que le permiten (hasta 4 bloques). ---- */
		while ((e = sacar(&a_pc, ahora)) != NULL) {
			for (size_t b = 0; b < e->n; b++) {
				if (proto_dec_byte(&d, e->linea[b], &t)) {
					VERIFICAR_IGUAL(proto_decodificar(&t, &leido), PROTO_RES_OK);
					if (ingenuo) {
						saldo_ingenuo += (uint32_t)proto_cred_diferencia(
							leido.u.credito.limite, leido.u.credito.recibidos);
					} else if (!proto_cred_pc_recibir(&pc, &leido.u.credito) &&
						   leido.u.credito.sesion != pc.sesion) {
						conectar_pendiente = true;
					}
				}
			}
		}
		if (!ingenuo && entre(0, 2999) == 0) {
			/* El PC se reinicia: sesión nueva, contador cualquiera. */
			sesion_pc++;
			proto_cred_pc_iniciar(&pc, sesion_pc, azar());
			conectar_pendiente = true;
			r.reinicios++;
		}
		if (conectar_pendiente && (ahora % 5u) == 0u) {
			e = meter(&a_placa, ahora, 3);
			e->tipo = PROTO_CONECTAR;
			e->seq = seq_pc;
			e->sesion = pc.sesion;
			proto_cred_pc_enviada(&pc, seq_pc++, 0);
			conectar_pendiente = false; /* si se pierde, la sesión distinta lo repite */
		}
		for (int k = 0; k < 4; k++) {
			const bool puede = ingenuo ? saldo_ingenuo >= BLQ
						   : proto_cred_pc_disponible(&pc) >= BLQ;

			if (!puede) {
				break;
			}
			e = meter(&a_placa, ahora, 8);
			e->tipo = PROTO_AUDIO;
			e->seq = seq_pc;
			if (ingenuo) {
				saldo_ingenuo -= BLQ;
			}
			proto_cred_pc_enviada(&pc, seq_pc++, BLQ);
		}

		/* ---- Placa: procesa lo que llegó (se pierde el 2 %). ---- */
		while ((e = sacar(&a_placa, ahora)) != NULL) {
			if (entre(0, 49) == 0) {
				continue; /* trama dañada en el camino: el CRC la descarta */
			}
			ultima_seq = e->seq;
			if (e->tipo == PROTO_CONECTAR) {
				sesion_placa = e->sesion;
			} else if (consola_rb_escribir(&rb, pcm, 1u) != 1u) {
				r.desbordes++;
			}
			VERIFICAR(consola_rb_ocupados(&rb) <= CONSOLA_BUFER_BLOQUES);
		}
		/* Consumidor: un bloque por periodo, con pausas largas a veces. */
		if (pausa > 0u) {
			pausa--;
		} else if (entre(0, 499) == 0) {
			pausa = entre(10, 60);
		} else if (consola_rb_leer(&rb, pcm, 1u) == 1u) {
			r.consumidos++;
		} else {
			r.vacios++;
		}
		/* Reinicio de la placa: contadores cualesquiera, sin sesión. */
		if (!ingenuo && entre(0, 4999) == 0) {
			VERIFICAR_IGUAL(consola_rb_iniciar_en(&rb, memoria, CONSOLA_BUFER_BLOQUES, BLQ,
							      azar()),
					0);
			sesion_placa = 0;
			ultima_seq = 0;
			r.reinicios++;
		}
		/* CREDITO de cada periodo (se pierde el 10 %), codificado de verdad. */
		if (entre(0, 9) != 0) {
			struct proto_msg c;

			memset(&c, 0, sizeof(c));
			c.tipo = PROTO_CREDITO;
			c.seq = (uint16_t)ahora;
			proto_credito_placa(&rb, sesion_placa, ultima_seq, &c.u.credito);
			e = meter(&a_pc, ahora, 4);
			e->n = proto_codificar(&c, e->linea, sizeof(e->linea));
			VERIFICAR(e->n > 0u);
		}
	}
	return r;
}

PRUEBA(protocolo, creditos_modelo_nunca_desborda)
{
	struct resultado_modelo r;
	const uint32_t pasos = 60000; /* 10 minutos de audio */

	memset(pcm, 0x11, sizeof(pcm));
	semilla = 0xC2ED17u;
	/* Contadores de bytes que dan la vuelta pronto en los dos lados. */
	r = modelo(pasos, (uint32_t)(0x100000000ull / BLQ) - 40u, 0xFFFFFFFFu - 5u * BLQ, false);
	VERIFICAR_IGUAL(r.desbordes, 0u);
	VERIFICAR(r.reinicios > 0u);
	/* No es seguro por no enviar: el audio fluye casi todo el tiempo. */
	VERIFICAR(r.consumidos > pasos * 8u / 10u);

	/* El contador de bloques de la placa da la vuelta. */
	semilla = 0xBEEFu;
	r = modelo(pasos, 0xFFFFFF00u, 0, false);
	VERIFICAR_IGUAL(r.desbordes, 0u);
	VERIFICAR(r.consumidos > pasos * 8u / 10u);
}

PRUEBA(protocolo, creditos_modelo_detecta_el_desborde)
{
	struct resultado_modelo r;

	memset(pcm, 0x22, sizeof(pcm));
	semilla = 0x0BADu;
	r = modelo(5000, 0, 0, true);
	VERIFICAR(r.desbordes > 0u);
}
