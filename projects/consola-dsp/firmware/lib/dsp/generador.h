/*
 * Tono de prueba interno: seno en una tabla de un periodo exacto de
 * muestras, recorrida con un índice entero. Sin libm ni float en la ruta dura: la
 * tabla se calcula una vez al iniciar.
 *
 * Largo de la tabla = fs / mcd(f, fs): el menor número de muestras que contiene un
 * número entero de ciclos (441 para 1 kHz a 44,1 kHz, que son 10 ciclos). Así el tono
 * no tiene saltos de fase ni deriva, por largo que sea.
 */

#ifndef CONSOLA_GENERADOR_H_
#define CONSOLA_GENERADOR_H_

#include <stdint.h>

#include "config/consola_config.h"

#define GEN_TABLA_MAX 1024u

/* Tono por omisión: 1 kHz a −6 dBFS (amplitud la mitad de la escala completa). */
#define GEN_TONO_HZ 1000u
#define GEN_AMPLITUD_6DBFS 16384

struct gen_tono {
	int16_t tabla[GEN_TABLA_MAX];
	uint32_t largo;
	uint32_t fase; /* próxima muestra de la tabla */
};

/* Calcula la tabla. Devuelve 0, o −1 si el periodo no cabe en GEN_TABLA_MAX. */
int gen_tono_iniciar(struct gen_tono *g, uint32_t f_hz, uint32_t fs_hz, int16_t amplitud);

/* Escribe `n_tramas` tramas de `canales` canales intercalados, el mismo valor en todos. */
void gen_tono_bloque(struct gen_tono *g, int16_t *salida, uint32_t n_tramas, uint32_t canales);

/* Igual, en PCM de 24 bits empaquetado (el formato que lee dsp_procesar_bloque). */
void gen_tono_bloque24(struct gen_tono *g, uint8_t *salida, uint32_t n_tramas, uint32_t canales);

#endif /* CONSOLA_GENERADOR_H_ */
