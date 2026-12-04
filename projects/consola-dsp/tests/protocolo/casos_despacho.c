/*
 * Pruebas del despacho de tramas en la placa (firmware/lib/protocolo/despacho.c).
 *
 * Las tramas pasan por el camino real: se codifican con COBS y CRC y se entregan al
 * decodificador por flujo, que llama al despacho. Lo esperado se calcula aparte, con
 * la definición de protocolo.md §5 y §7 (R = bloques aceptados × 5760, L = (leídos +
 * capacidad) × 5760, ACK solo para órdenes y tipos desconocidos, AUDIO en cualquier
 * sesión).
 */

#include "comun/prueba.h"
#include "comun/apoyo.h"
#include "config/consola_config.h"
#include "eq_coef/eq_coef.h"
#include "protocolo/despacho.h"
#include "protocolo/protocolo.h"
#include "ringbuf/ringbuf.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define BLQ CONSOLA_BYTES_POR_BLOQUE
#define CAP CONSOLA_BUFER_BLOQUES
#define N_MUESTRAS (CONSOLA_MUESTRAS_POR_BLOQUE * CONSOLA_CANALES)

SUITE(despacho);

/* ---- Adaptador falso: anota órdenes y respuestas -------------------------------------- */

#define MAX_RESP 16

struct falso {
	unsigned int ordenes;
	int devolver; /* lo que devuelve orden() */
	struct proto_msg resp[MAX_RESP];
	unsigned int n_resp;
};

static int falso_orden(void *ctx, const struct proto_msg *m)
{
	struct falso *f = ctx;

	(void)m;
	f->ordenes++;
	return f->devolver;
}

static void falso_responder(void *ctx, const struct proto_msg *m)
{
	struct falso *f = ctx;

	if (f->n_resp < MAX_RESP) {
		f->resp[f->n_resp] = *m;
	}
	f->n_resp++;
}

static const struct despacho_ops ops_falso = {falso_orden, falso_responder};

/* ---- Enlace: codificar y pasar por el decodificador ------------------------------------ */

static uint8_t linea[PROTO_LINEA_MAX];
static uint8_t trama_dec[PROTO_TRAMA_MAX];
static uint8_t memoria_rb[CAP * BLQ];
static int32_t pcm[N_MUESTRAS];
static uint8_t pcm_bytes[BLQ];

static void entregar(struct despacho *d, size_t n)
{
	struct proto_decodificador dec;
	struct proto_trama t;
	const uint8_t *p = linea;
	bool hay;

	VERIFICAR(n > 0);
	VERIFICAR_IGUAL(proto_dec_iniciar(&dec, trama_dec, sizeof(trama_dec)), 0);
	while (n > 0) {
		size_t k = proto_dec_alimentar(&dec, p, n, &t, &hay);

		p += k;
		n -= k;
		if (hay) {
			despacho_trama(d, &t);
		}
	}
}

static void pasar_msg(struct despacho *d, const struct proto_msg *m)
{
	entregar(d, proto_codificar(m, linea, sizeof(linea)));
}

/* Trama cruda: permite tipos y longitudes que proto_codificar no produciría. */
static void pasar_crudo(struct despacho *d, uint8_t tipo, uint16_t seq, const uint8_t *carga,
			size_t n)
{
	entregar(d, proto_trama_codificar(tipo, seq, carga, n, linea, sizeof(linea)));
}

static void pasar_audio(struct despacho *d, uint16_t seq, int32_t base)
{
	struct proto_msg m;

	for (unsigned int i = 0; i < N_MUESTRAS; i++) {
		pcm[i] = base + (int32_t)i * 4001 - 4000000; /* usa casi todo el rango de 24 bits */
	}
	pcm_a_bytes(pcm, N_MUESTRAS, pcm_bytes);
	memset(&m, 0, sizeof(m));
	m.tipo = PROTO_AUDIO;
	m.seq = seq;
	m.u.audio.pcm = pcm_bytes;
	pasar_msg(d, &m);
}

static void credito(const struct despacho *d, struct proto_credito *c)
{
	struct despacho_instantanea i;

	despacho_instantanea(d, &i);
	despacho_credito(&i, d->rb, c);
}

/* ---- Casos ----------------------------------------------------------------------------- */

/* AUDIO sin CONECTAR (sesión 0), búfer lleno, CREDITO coherente con la última trama. */
PRUEBA(despacho, audio_y_credito_coherente)
{
	struct consola_rb rb;
	struct despacho d;
	struct falso f = {0};
	struct proto_credito c;
	struct despacho_instantanea vieja;
	const uint32_t inicio = 0xFFFFFFF0u; /* los contadores dan la vuelta durante la prueba */

	VERIFICAR_IGUAL(consola_rb_iniciar_en(&rb, memoria_rb, CAP, BLQ, inicio), 0);
	despacho_iniciar(&d, &rb, &ops_falso, &f);

	for (unsigned int k = 0; k < CAP + 2; k++) {
		pasar_audio(&d, (uint16_t)(0xFFF0u + k), (int32_t)(100 * k));
	}
	VERIFICAR_IGUAL(d.cont.audio_aceptado, CAP);
	VERIFICAR_IGUAL(d.cont.audio_lleno, 2);
	VERIFICAR_IGUAL(f.n_resp, 0); /* AUDIO no se confirma */

	/* El primer bloque llegó en el mismo PCM de 24 bits, idéntico al enviado. */
	const uint8_t *primero = consola_rb_mirar(&rb);
	static int32_t leido[N_MUESTRAS];

	VERIFICAR(primero != NULL);
	if (primero != NULL) {
		bytes_a_pcm(primero, N_MUESTRAS, leido);
		VERIFICAR_IGUAL(leido[0], -4000000);
		VERIFICAR_IGUAL(leido[N_MUESTRAS - 1], (int32_t)(N_MUESTRAS - 1) * 4001 - 4000000);
	}

	credito(&d, &c);
	VERIFICAR_IGUAL(c.sesion, 0);
	VERIFICAR_IGUAL(c.ultima_seq, (uint16_t)(0xFFF0u + CAP + 1));
	VERIFICAR_IGUAL(c.recibidos, (uint32_t)((inicio + CAP) * BLQ));
	VERIFICAR_IGUAL(c.limite, (uint32_t)((inicio + CAP) * BLQ));

	/* Una instantánea vieja sigue siendo un par coherente aunque llegue más audio. */
	despacho_instantanea(&d, &vieja);
	for (unsigned int k = 0; k < 3; k++) {
		VERIFICAR_IGUAL(consola_rb_liberar(&rb), 0);
	}
	struct proto_msg con = {.tipo = PROTO_CONECTAR, .seq = 7, .u.conectar.sesion = 0xABCD};

	pasar_msg(&d, &con);
	VERIFICAR_IGUAL(f.n_resp, 1);
	VERIFICAR_IGUAL(f.resp[0].tipo, PROTO_ESTADO);
	VERIFICAR_IGUAL(f.resp[0].u.estado.sesion, 0xABCD);
	pasar_audio(&d, 8, 0);

	despacho_credito(&vieja, &rb, &c);
	VERIFICAR_IGUAL(c.sesion, 0);
	VERIFICAR_IGUAL(c.recibidos, (uint32_t)((inicio + CAP) * BLQ));
	VERIFICAR_IGUAL(c.limite, (uint32_t)((inicio + 3 + CAP) * BLQ)); /* L más nuevo: válido */

	credito(&d, &c);
	VERIFICAR_IGUAL(c.sesion, 0xABCD);
	VERIFICAR_IGUAL(c.ultima_seq, 8);
	VERIFICAR_IGUAL(c.recibidos, (uint32_t)((inicio + CAP + 1) * BLQ));
	/* Ocupación R − K nunca pasa de la capacidad. */
	VERIFICAR((uint32_t)(c.limite - c.recibidos) <= (uint32_t)(CAP * BLQ));
}

/* Órdenes válidas, rechazadas, diferidas; PING, tipo desconocido y longitudes malas. */
PRUEBA(despacho, ordenes_y_respuestas)
{
	struct consola_rb rb;
	struct despacho d;
	struct falso f = {.devolver = PROTO_RES_OK};
	struct proto_msg m = {0};
	const uint8_t corto[3] = {1, 2, 3};

	VERIFICAR_IGUAL(consola_rb_iniciar(&rb, memoria_rb, CAP, BLQ), 0);
	despacho_iniciar(&d, &rb, &ops_falso, &f);

	m.tipo = PROTO_SET_BANDA;
	m.seq = 10;
	m.u.set_banda = (struct proto_set_banda){2, CONSOLA_BANDA_PICO, 1000, 350, 2000};
	pasar_msg(&d, &m);
	m.seq = 11;
	m.u.set_banda.ganancia_cdb = CONSOLA_GANANCIA_MAX_CDB + CONSOLA_GANANCIA_PASO_CDB;
	pasar_msg(&d, &m);                               /* fuera de rango */
	pasar_crudo(&d, 0x40, 12, corto, sizeof(corto)); /* tipo desconocido */
	pasar_crudo(&d, PROTO_SILENCIO, 13, corto, 3);   /* longitud mala */
	pasar_crudo(&d, PROTO_AUDIO, 14, corto, 3);      /* AUDIO corto: sin ACK */
	pasar_crudo(&d, PROTO_ACK, 15, corto, 3);        /* trama de la placa: se ignora */
	m = (struct proto_msg){.tipo = PROTO_PING, .seq = 16, .u.ping.marca = 0x12345678};
	pasar_msg(&d, &m);
	f.devolver = DESPACHO_DIFERIDO;
	m = (struct proto_msg){.tipo = PROTO_PRESET, .seq = 17, .u.preset = {1, 5}};
	pasar_msg(&d, &m);

	VERIFICAR_IGUAL(f.ordenes, 2); /* SET_BANDA válido y PRESET; nunca lo rechazado */
	VERIFICAR_IGUAL(f.n_resp, 5);
	const uint8_t esperado[4][3] = {
		{10, PROTO_SET_BANDA, PROTO_RES_OK},
		{11, PROTO_SET_BANDA, PROTO_RES_RANGO},
		{12, 0x40, PROTO_RES_DESCONOCIDO},
		{13, PROTO_SILENCIO, PROTO_RES_LONGITUD},
	};
	for (unsigned int i = 0; i < 4; i++) {
		VERIFICAR_IGUAL(f.resp[i].tipo, PROTO_ACK);
		VERIFICAR_IGUAL(f.resp[i].u.ack.seq, esperado[i][0]);
		VERIFICAR_IGUAL(f.resp[i].u.ack.tipo, esperado[i][1]);
		VERIFICAR_IGUAL(f.resp[i].u.ack.resultado, esperado[i][2]);
	}
	VERIFICAR_IGUAL(f.resp[4].tipo, PROTO_PONG);
	VERIFICAR_IGUAL(f.resp[4].u.pong.marca, 0x12345678u);
	VERIFICAR_IGUAL(d.cont.audio_longitud, 1);
	VERIFICAR_IGUAL(d.cont.ignoradas, 1);
	VERIFICAR_IGUAL(d.cont.rechazadas, 3);
	VERIFICAR_IGUAL(d.ultima_seq, 17); /* también cuentan las rechazadas y la diferida */
	VERIFICAR_IGUAL(consola_rb_total_escritos(&rb), 0);
}

/* Aplicar órdenes a los ajustes y llenar el ESTADO. */
PRUEBA(despacho, aplicar_y_estado)
{
	struct eq_ajustes aj;
	uint8_t preset = 0;
	struct eq_banda usuario[CONSOLA_PRESETS_USUARIO * CONSOLA_NUM_BANDAS];
	struct proto_msg m = {0};
	struct proto_estado e;

	eq_ajustes_por_omision(&aj);
	for (unsigned int u = 0; u < CONSOLA_PRESETS_USUARIO; u++) {
		for (unsigned int b = 0; b < CONSOLA_NUM_BANDAS; b++) {
			usuario[u * CONSOLA_NUM_BANDAS + b] = (struct eq_banda){consola_bandas[b].f0_def_hz,
							  (int32_t)(100 * (u + 1)),
							  consola_bandas[b].q_def_mil};
		}
	}

	m.tipo = PROTO_SET_BANDA;
	m.u.set_banda = (struct proto_set_banda){4, CONSOLA_BANDA_SHELF_ALTO, 8000, -600, 707};
	VERIFICAR_IGUAL(despacho_aplicar(&aj, &preset, &m, NULL), PROTO_RES_OK);
	VERIFICAR_IGUAL(aj.banda[4].f0_hz, 8000);
	VERIFICAR_IGUAL((uint32_t)aj.banda[4].ganancia_cdb, (uint32_t)-600);
	VERIFICAR_IGUAL(preset, PROTO_PRESET_NINGUNO);

	m = (struct proto_msg){.tipo = PROTO_PRESET, .u.preset = {PROTO_PRESET_CARGAR, 2}};
	VERIFICAR_IGUAL(despacho_aplicar(&aj, &preset, &m, NULL), PROTO_RES_OK);
	VERIFICAR_IGUAL(preset, 2);
	VERIFICAR(memcmp(aj.banda, eq_presets[2].banda, sizeof(aj.banda)) == 0);

	m.u.preset.numero = CONSOLA_PRESETS_FABRICA + 1;
	VERIFICAR_IGUAL(despacho_aplicar(&aj, &preset, &m, usuario), PROTO_RES_OK);
	VERIFICAR_IGUAL(preset, CONSOLA_PRESETS_FABRICA + 1);
	VERIFICAR_IGUAL(aj.banda[0].ganancia_cdb, 200);

	m.u.preset = (struct proto_preset){PROTO_PRESET_GUARDAR, 1}; /* de fábrica */
	VERIFICAR_IGUAL(despacho_aplicar(&aj, &preset, &m, usuario), PROTO_RES_RANGO);
	VERIFICAR_IGUAL(preset, CONSOLA_PRESETS_FABRICA + 1); /* nada cambió */

	m = (struct proto_msg){.tipo = PROTO_SET_VOLUMEN, .u.set_volumen = {80, true}};
	VERIFICAR_IGUAL(despacho_aplicar(&aj, &preset, &m, NULL), PROTO_RES_OK);
	m = (struct proto_msg){.tipo = PROTO_SILENCIO, .u.silencio = {true}};
	VERIFICAR_IGUAL(despacho_aplicar(&aj, &preset, &m, NULL), PROTO_RES_OK);

	despacho_estado(&aj, preset, 0x55AA, &e);
	VERIFICAR_IGUAL(e.version, PROTO_VERSION);
	VERIFICAR(e.silencio && e.bypass);
	VERIFICAR_IGUAL(e.volumen_pct, 80);
	VERIFICAR_IGUAL(e.preset, CONSOLA_PRESETS_FABRICA + 1);
	VERIFICAR_IGUAL(e.sesion, 0x55AA);
	VERIFICAR_IGUAL(e.capacidad_bytes, CAP * BLQ);
	VERIFICAR_IGUAL(e.arranque_bytes, ((CAP + 1) / 2) * BLQ);
	VERIFICAR_IGUAL(e.n_bandas, CONSOLA_NUM_BANDAS);
	VERIFICAR_IGUAL(e.banda[4].tipo, CONSOLA_BANDA_SHELF_ALTO);
	VERIFICAR_IGUAL((uint16_t)e.banda[1].ganancia_cdb, 200);
}
