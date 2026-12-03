/*
 * COBS (Consistent Overhead Byte Stuffing, Cheshire y Baker, 1999).
 *
 * Por qué COBS: quita todos los 0x00 de la trama, así que 0x00 queda libre como
 * delimitador. Tras basura, una trama cortada o bytes perdidos, el receptor se
 * resincroniza en el siguiente 0x00 sin ayuda del emisor. El costo es fijo y pequeño:
 * a lo sumo un byte cada 254 (11 bytes en una trama de audio de 2653).
 *
 * Codificación canónica (la de los ejemplos de Wikipedia y de la mayoría de las
 * bibliotecas, la que esperan los vectores dorados): cuando la entrada termina justo
 * después de un grupo de 254 bytes sin ceros (código 0xFF) no se agrega un grupo vacío
 * 0x01 al final. El decodificador acepta también esa forma con 0x01 (da los mismos
 * datos). Ver protocolo.md §2.
 *
 * Sin malloc: todos los búferes los da quien llama, con su capacidad explícita.
 */

#ifndef CONSOLA_COBS_H_
#define CONSOLA_COBS_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Bytes que produce COBS, como máximo, para `n` bytes de entrada (sin el delimitador). */
#define PROTO_COBS_MAX(n) ((n) + ((n) / 254u) + 1u)

/*
 * Codifica `n` bytes de `entrada` en `salida` (sin el 0x00 final). Devuelve los bytes
 * escritos, o 0 si no caben en `cap` (la salida nunca está vacía cuando cabe).
 */
size_t proto_cobs_codificar(const uint8_t *entrada, size_t n, uint8_t *salida, size_t cap);

/*
 * Decodifica un bloque COBS completo (sin el 0x00 final). Devuelve los bytes escritos
 * en `salida`, o -1 si el bloque es inválido (contiene un 0x00, tiene un grupo cortado
 * o está vacío) o si el resultado no cabe en `cap`.
 */
long proto_cobs_decodificar(const uint8_t *entrada, size_t n, uint8_t *salida, size_t cap);

/*
 * Codificador por partes: arma una trama a partir de varios trozos (cabecera, carga,
 * CRC) sin copiarlos antes a un búfer intermedio.
 */
struct proto_cobs_cod {
	uint8_t *salida;
	size_t cap;
	size_t pos;        /* próximo byte a escribir */
	size_t pos_codigo; /* dónde va el código del grupo abierto */
	uint8_t codigo;    /* 1 + bytes del grupo abierto */
	bool abierto;      /* hay un grupo abierto (no lo hay justo tras uno de 254 bytes) */
	bool desborde;     /* algo no cupo: el resultado no sirve */
};

void proto_cobs_cod_iniciar(struct proto_cobs_cod *c, uint8_t *salida, size_t cap);
void proto_cobs_cod_agregar(struct proto_cobs_cod *c, const uint8_t *datos, size_t n);
/* Cierra el último grupo. Devuelve los bytes escritos, o 0 si hubo desborde. */
size_t proto_cobs_cod_terminar(struct proto_cobs_cod *c);

#endif /* CONSOLA_COBS_H_ */
