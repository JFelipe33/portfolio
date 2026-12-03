/*
 * Protocolo del enlace PC ↔ ESP32-S3: tramas y mensajes (especificación de bytes en
 * protocolo.md, que es la referencia; este archivo la implementa).
 *
 * Por qué así:
 * - Una sola forma de trama para todo (audio y control intercalados por el mismo
 *   enlace): tipo, número de secuencia, longitud, carga y CRC-16, codificada con COBS
 *   y terminada en 0x00. El 0x00 permite resincronizar tras basura o bytes perdidos;
 *   la longitud y el CRC descartan lo que llegó dañado.
 * - Little endian explícito, byte a byte: nada depende del layout de los structs ni
 *   del orden de bytes de la máquina, así que el lado C# lo reproduce leyendo solo
 *   protocolo.md.
 * - Decodificador por flujo de bytes con un búfer de tamaño fijo dado por quien llama
 *   (sin malloc): sirve tal cual para la recepción por DMA del PROCPU, que entrega
 *   trozos de cualquier tamaño, y nunca escribe ni lee fuera de ese búfer.
 * - La validación de rangos va en la decodificación: el firmware no confía en el
 *   PC (un valor fuera de rango se rechaza con ACK de resultado RANGO, sin aplicarlo).
 */

#ifndef CONSOLA_PROTOCOLO_H_
#define CONSOLA_PROTOCOLO_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "config/consola_config.h"
#include "protocolo/cobs.h"

/* ---- Constantes de la trama (protocolo.md §3) ------------------------------------- */

#define PROTO_VERSION 3u /* 2: AUDIO en PCM de 24 bits; 3: 96 kHz, bloques de 960 muestras */

#define PROTO_DELIMITADOR 0x00u
#define PROTO_CABECERA_BYTES 5u /* tipo (1) + secuencia (2) + longitud (2) */
#define PROTO_CRC_BYTES 2u
#define PROTO_SOBRECARGA_BYTES (PROTO_CABECERA_BYTES + PROTO_CRC_BYTES)

/* Carga más grande: un bloque de audio (5760 B con los valores del diseño). */
#define PROTO_CARGA_MAX CONSOLA_BYTES_POR_BLOQUE
/* Trama sin COBS más grande (cabecera + carga + CRC): 5767 B. */
#define PROTO_TRAMA_MAX (PROTO_SOBRECARGA_BYTES + PROTO_CARGA_MAX)
/* Bytes en el enlace para la trama más grande, con COBS y el 0x00 final: 5791 B. */
#define PROTO_LINEA_MAX (PROTO_COBS_MAX(PROTO_TRAMA_MAX) + 1u)

/* Cargas de los mensajes de control (protocolo.md §4). */
#define PROTO_CARGA_SET_BANDA 8u
#define PROTO_CARGA_SET_VOLUMEN 2u
#define PROTO_CARGA_SILENCIO 1u
#define PROTO_CARGA_PRESET 2u
#define PROTO_CARGA_PING 4u
#define PROTO_CARGA_CONECTAR 4u
#define PROTO_CARGA_PONG 8u
#define PROTO_CARGA_CREDITO 14u
#define PROTO_BANDA_ESTADO_BYTES 7u
#define PROTO_CARGA_ESTADO (23u + CONSOLA_NUM_BANDAS * PROTO_BANDA_ESTADO_BYTES)
#define PROTO_CARGA_ALARMA 5u
#define PROTO_CARGA_ACK 4u
/* La mayor carga de control (ESTADO): cabe en un búfer en la pila. */
#define PROTO_CARGA_CONTROL_MAX PROTO_CARGA_ESTADO

_Static_assert(PROTO_LINEA_MAX <= CONSOLA_ENLACE_RX_BYTES,
	       "la trama de audio más larga no cabe en el búfer de recepción");
_Static_assert(PROTO_CARGA_MAX <= 0xFFFFu, "la longitud de la carga es de 16 bits");
_Static_assert(PROTO_CARGA_CONTROL_MAX <= PROTO_CARGA_MAX,
	       "carga de control mayor que la de audio");

/* ---- Tipos de mensaje (protocolo.md §4). El bit 7 indica el sentido. -------------- */

enum proto_tipo {
	/* PC → placa */
	PROTO_AUDIO = 0x01,
	PROTO_SET_BANDA = 0x02,
	PROTO_SET_VOLUMEN = 0x03,
	PROTO_SILENCIO = 0x04,
	PROTO_PRESET = 0x05,
	PROTO_PING = 0x06,
	PROTO_CONECTAR = 0x07,
	/* placa → PC */
	PROTO_PONG = 0x81,
	PROTO_CREDITO = 0x82,
	PROTO_ESTADO = 0x83,
	PROTO_ALARMA = 0x84,
	PROTO_ACK = 0x85,
};

#define PROTO_TIPO_DE_PLACA 0x80u /* bit de sentido: 1 = placa → PC */

/* ¿Es un tipo definido en esta versión? */
bool proto_tipo_conocido(uint8_t tipo);

/* Resultado de un ACK (protocolo.md §5). */
enum proto_resultado {
	PROTO_RES_OK = 0,          /* aplicado */
	PROTO_RES_RANGO = 1,       /* algún campo fuera de rango: no se aplicó nada */
	PROTO_RES_LONGITUD = 2,    /* la carga no mide lo que exige el tipo */
	PROTO_RES_DESCONOCIDO = 3, /* tipo no definido */
	PROTO_RES_OCUPADO = 4,     /* no se pudo aplicar ahora; reintentar */
	PROTO_RES_FALLA = 5,       /* error interno (p. ej., al guardar en flash) */
};
#define PROTO_RES_MAX PROTO_RES_FALLA

enum proto_preset_op {
	PROTO_PRESET_CARGAR = 0,
	PROTO_PRESET_GUARDAR = 1,
};
#define PROTO_PRESET_NINGUNO 0xFFu /* en ESTADO: los ajustes no son un preset sin cambios */
#define PROTO_PRESETS_TOTAL (CONSOLA_PRESETS_FABRICA + CONSOLA_PRESETS_USUARIO)

enum proto_alarma_codigo {
	PROTO_ALARMA_BUFER_VACIO = 1,    /* el APPCPU no encontró bloque y bajó a silencio */
	PROTO_ALARMA_AUDIO_DETENIDO = 2, /* el audio no avanza (supervisor) */
};

/* Bits del campo `banderas` de ESTADO. */
#define PROTO_ESTADO_SILENCIO 0x01u
#define PROTO_ESTADO_BYPASS 0x02u

/* ---- Mensajes ya decodificados -------------------------------------------------- */

struct proto_set_banda {
	uint8_t banda;  /* 0..CONSOLA_NUM_BANDAS-1, de graves a agudos */
	uint8_t tipo;   /* enum consola_tipo_banda; debe ser el de la banda */
	uint16_t f0_hz;
	int16_t ganancia_cdb; /* centésimas de dB */
	uint16_t q_mil;       /* milésimas */
};

struct proto_set_volumen {
	uint8_t volumen_pct;
	bool bypass;
};

struct proto_silencio {
	bool activo;
};

struct proto_preset {
	uint8_t operacion; /* enum proto_preset_op */
	uint8_t numero;
};

struct proto_ping {
	uint32_t marca; /* opaca para la placa: la devuelve en el PONG */
};

struct proto_conectar {
	uint32_t sesion; /* distinta de 0, elegida por el PC al abrir el enlace */
};

struct proto_pong {
	uint32_t marca;
	uint32_t tiempo_placa_us; /* reloj de la placa, da la vuelta */
};

struct proto_credito {
	uint32_t sesion;     /* la del último CONECTAR (0: ninguno desde el arranque) */
	uint32_t limite;     /* bytes de audio: consumidos + capacidad (mod 2^32) */
	uint32_t recibidos;  /* bytes de audio aceptados en el búfer (mod 2^32) */
	uint16_t ultima_seq; /* secuencia de la última trama del PC procesada */
};

struct proto_banda_estado {
	uint8_t tipo;
	uint16_t f0_hz;
	int16_t ganancia_cdb;
	uint16_t q_mil;
};

struct proto_estado {
	uint8_t version;
	bool silencio;
	bool bypass;
	uint8_t volumen_pct;
	uint8_t preset; /* 0..PROTO_PRESETS_TOTAL-1 o PROTO_PRESET_NINGUNO */
	uint32_t sesion;
	uint32_t fs_hz;
	uint16_t bytes_por_bloque;
	uint32_t capacidad_bytes;
	uint32_t arranque_bytes;
	uint8_t n_bandas; /* siempre CONSOLA_NUM_BANDAS */
	struct proto_banda_estado banda[CONSOLA_NUM_BANDAS];
};

struct proto_alarma {
	uint8_t codigo; /* enum proto_alarma_codigo */
	uint32_t contador;
};

struct proto_ack {
	uint16_t seq;      /* la de la trama confirmada */
	uint8_t tipo;      /* el tipo de la trama confirmada */
	uint8_t resultado; /* enum proto_resultado */
};

struct proto_audio {
	/*
	 * CONSOLA_BYTES_POR_BLOQUE bytes: CONSOLA_MUESTRAS_POR_BLOQUE pares (izquierda,
	 * derecha) de PCM de 24 bits con signo, 3 bytes little endian cada muestra. Al decodificar apunta dentro del búfer de la
	 * trama (sin copia): vale hasta la próxima llamada al decodificador.
	 */
	const uint8_t *pcm;
};

struct proto_msg {
	uint8_t tipo; /* enum proto_tipo */
	uint16_t seq;
	union {
		struct proto_audio audio;
		struct proto_set_banda set_banda;
		struct proto_set_volumen set_volumen;
		struct proto_silencio silencio;
		struct proto_preset preset;
		struct proto_ping ping;
		struct proto_conectar conectar;
		struct proto_pong pong;
		struct proto_credito credito;
		struct proto_estado estado;
		struct proto_alarma alarma;
		struct proto_ack ack;
	} u;
};

/* ---- Codificación ------------------------------------------------------------- */

/*
 * Arma la trama completa de `m` (COBS y 0x00 final incluidos) en `salida`. Devuelve
 * los bytes escritos, o 0 si no caben en `cap` o si el tipo no existe. No valida
 * rangos (las pruebas necesitan poder enviar valores inválidos); quien envía debe
 * respetarlos. Los bool se escriben como 0 o 1.
 */
size_t proto_codificar(const struct proto_msg *m, uint8_t *salida, size_t cap);

/* Trama con una carga ya serializada (la usa proto_codificar). */
size_t proto_trama_codificar(uint8_t tipo, uint16_t seq, const uint8_t *carga, size_t n,
			     uint8_t *salida, size_t cap);

/* Muestras de 24 bits (int32 en −2^23 … 2^23 − 1) intercaladas a 3 bytes little endian, y al revés. */
void proto_pcm_a_bytes(const int32_t *muestras, size_t n, uint8_t *bytes);
void proto_bytes_a_pcm(const uint8_t *bytes, size_t n, int32_t *muestras);

/* ---- Decodificación por flujo de bytes ----------------------------------------- */

/* Errores contados por el decodificador (protocolo.md §6), monótonos. */
struct proto_errores {
	uint32_t cobs;        /* grupo COBS cortado por un 0x00 */
	uint32_t longitud;    /* menos de 7 bytes, longitud que no cuadra o trama sobredimensionada */
	uint32_t crc;         /* CRC distinto */
	uint32_t desconocido; /* CRC bien pero tipo no definido (se entrega igual) */
};

/* Una trama recibida con CRC y longitud correctos. */
struct proto_trama {
	uint8_t tipo;
	uint16_t seq;
	uint16_t longitud;
	const uint8_t *carga; /* dentro del búfer del decodificador */
};

struct proto_decodificador {
	uint8_t *buf; /* trama sin COBS (cabecera + carga + CRC); lo da quien llama */
	size_t cap;
	size_t n;          /* bytes decodificados de la trama en curso */
	uint8_t restante;  /* bytes que faltan del grupo COBS en curso (0: toca un código) */
	bool grupo_largo;  /* el grupo en curso es de 254 bytes (código 0xFF): sin cero implícito */
	bool hay_grupo;    /* ya empezó la trama en curso */
	bool descartando;  /* la trama no cupo: se ignora hasta el próximo 0x00 */
	uint32_t tramas;   /* tramas entregadas */
	struct proto_errores errores;
};

/*
 * Prepara el decodificador. `buf` debe tener al menos PROTO_TRAMA_MAX bytes para
 * aceptar audio; con menos, las tramas más grandes se cuentan como sobredimensionadas.
 * Devuelve 0, o -1 si `cap` es menor que la trama mínima (7 bytes).
 */
int proto_dec_iniciar(struct proto_decodificador *d, uint8_t *buf, size_t cap);

/*
 * Procesa un byte. Devuelve true cuando ese byte (un 0x00) cerró una trama válida, que
 * queda en `*t` hasta la próxima llamada.
 */
bool proto_dec_byte(struct proto_decodificador *d, uint8_t b, struct proto_trama *t);

/*
 * Procesa bytes hasta completar una trama o agotar `n`. Devuelve los bytes consumidos;
 * si se completó una trama, `*hay` queda en true y la trama en `*t`. Uso:
 *   while (n > 0) { size_t k = proto_dec_alimentar(&d, p, n, &t, &hay);
 *                   p += k; n -= k; if (hay) procesar(&t); }
 */
size_t proto_dec_alimentar(struct proto_decodificador *d, const uint8_t *datos, size_t n,
			   struct proto_trama *t, bool *hay);

/*
 * Interpreta la carga de una trama. Devuelve PROTO_RES_OK, o el resultado que iría en
 * el ACK: PROTO_RES_DESCONOCIDO, PROTO_RES_LONGITUD (la carga no mide lo que exige el
 * tipo) o PROTO_RES_RANGO (algún campo fuera de rango; `m` queda con lo leído). Nunca
 * lee fuera de t->carga[0..t->longitud).
 */
enum proto_resultado proto_decodificar(const struct proto_trama *t, struct proto_msg *m);

/* Longitud de carga que exige un tipo, o -1 si el tipo no existe. */
long proto_carga_bytes(uint8_t tipo);

#endif /* CONSOLA_PROTOCOLO_H_ */
