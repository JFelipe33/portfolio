/*
 * Tipos de los vectores dorados del protocolo en C.
 *
 * Los datos salen de los JSON de tests/vectores (los genera tests/ref_protocolo, en Python,
 * sin usar el C). Al configurar con CMake, tests/protocolo/vectores_a_c.py los
 * transcribe sin interpretarlos a <build>/generado/vectores_protocolo.inc, que la
 * batería incluye. Así los dos niveles (gcc y ztest en native_sim) comparan contra los
 * mismos JSON que usará la aplicación C#.
 */

#ifndef VECTORES_H_
#define VECTORES_H_

#include <stddef.h>
#include <stdint.h>

struct vec_crc {
	const uint8_t *datos;
	size_t n;
	uint16_t crc;
};

struct vec_cobs {
	const uint8_t *entrada;
	size_t n_entrada;
	const uint8_t *salida;
	size_t n_salida;
};

/* Un campo escalar de un mensaje: "f0_hz", "bandas.2.q_mil", ... (protocolo.md §4). */
struct vec_campo {
	const char *nombre;
	int64_t valor;
};

struct vec_mensaje {
	const char *nombre;
	uint8_t codigo;
	uint16_t seq;
	const struct vec_campo *campos;
	size_t n_campos;
	const int32_t *muestras; /* solo AUDIO: PCM de 24 bits */
	size_t n_muestras;
	const uint8_t *carga;
	size_t n_carga;
	const uint8_t *trama; /* tal como viaja: COBS y 0x00 final */
	size_t n_trama;
	const char *resultado; /* inválidos: "rango", "longitud", "desconocido" */
};

struct vec_trama {
	const uint8_t *crudo; /* cabecera + carga + CRC */
	size_t n;
};

struct vec_flujo {
	const char *nombre;
	const uint8_t *bytes;
	size_t n;
	const struct vec_trama *tramas;
	size_t n_tramas;
	uint32_t err_cobs;
	uint32_t err_longitud;
	uint32_t err_crc;
	uint32_t err_desconocido;
};

enum vec_cred_op { VEC_INICIAR, VEC_ENVIADA, VEC_CREDITO };

struct vec_cred_evento {
	enum vec_cred_op op;
	/* iniciar: sesion, enviados; enviada: seq, audio; credito: sesion, limite,
	 * recibidos, ultima_seq. */
	uint32_t a, b, c, d;
	int sincronizado;
	uint32_t disponible;
};

struct vec_cred_escenario {
	const char *nombre;
	const struct vec_cred_evento *eventos;
	size_t n;
};

#endif /* VECTORES_H_ */
