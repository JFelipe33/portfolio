/*
 * Procesamiento de un bloque de audio (la ruta dura del APPCPU).
 *
 * Cadena por bloque (diseno.md §6):
 *   24 bits → Q31 → preamplificación (con rampa) → 5 biquads DF-I en serie, estados
 *   por canal → volumen (con rampa) × rampa de silencio → saturación → 32 bits (I2S).
 *
 * Por qué así:
 * - Solo enteros en la variante Q31: la FPU está apagada en esta configuración de
 *   Zephyr (el float se emula). Nada de double, divisiones, libm ni malloc: todo lo
 *   costoso (senos, potencias, la preamplificación) lo calcula el PROCPU una vez por
 *   cambio y lo deja en un `struct dsp_banco` listo para usar.
 * - Coeficientes en Q2.30 (algunos valen hasta 2) con acumulador de 64 bits. Los
 *   numeradores de una banda con refuerzo grande no caben en Q2.30 (un shelf alto de
 *   +12 dB en 2 kHz tiene b0 ≈ 3,5 y b1 ≈ −5,9): se guardan divididos por 2^desplaz
 *   (hasta 4) y la suma se vuelve a escalar, sin perder el formato ni la precisión
 *   del resto de las bandas.
 * - Cada producto se suma con DSP_GUARDA bits de guarda: Q2.30 × Q31 da Q61, y con
 *   |b0|+|b1|+|b2|+|a1|+|a2| < 2^(DSP_GUARDA+2) la suma de los cinco productos no
 *   desborda 64 bits con ninguna entrada. eq_cuantizar() rechaza los coeficientes que
 *   no cumplen esa cota, así que la garantía no depende de los rangos de la tabla.
 * - Los estados de los filtros nunca se reinician al cambiar de banco, y los
 *   coeficientes no saltan: el bloque en que llega un banco nuevo pasa de los
 *   coeficientes viejos a los nuevos en línea recta, muestra a muestra (entre dos
 *   filtros estables, la recta sigue siendo estable). Sin esto, arrastrar una perilla
 *   daba un escalón cada 10 ms que se oía como un potenciómetro sucio. REQ-03 se sigue
 *   cumpliendo: un bloque usa solo el banco viejo y el nuevo, nunca uno a medio escribir.
 * - Preamplificación y volumen cambian con una rampa lineal dentro del bloque (sin
 *   escalones); el último valor de la rampa es exactamente el objetivo, así el
 *   volumen 0 da silencio exacto.
 * - Búfer vacío (entrada NULL): se repite la última muestra de entrada (sin escalón
 *   a la entrada de los filtros) y la salida baja a cero en
 *   CONSOLA_RAMPA_SILENCIO_MUESTRAS muestras; cuando vuelve el audio, sube igual.

 */

#ifndef CONSOLA_DSP_H_
#define CONSOLA_DSP_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "config/consola_config.h"

/* Coeficientes de un biquad normalizado (a0 = 1): b0, b1, b2, a1, a2. */
enum { DSP_B0 = 0, DSP_B1, DSP_B2, DSP_A1, DSP_A2, DSP_NUM_COEF };

/* Uno en Q31 no es representable: se usa el máximo, 1 − 2^−31. */
#define DSP_Q31_UNO INT32_MAX
/* Uno en Q2.30. */
#define DSP_Q30_UNO (1 << 30)
/* Bits de guarda del acumulador: la suma de |coeficientes| debe ser < 2^(3+2) = 32. */
#define DSP_GUARDA 3
/* Cada cuántas muestras avanzan los coeficientes cuando cambia el banco (ver dsp.c). */
#define DSP_SUBPASO_COEF 16
/* Desplazamiento máximo de los numeradores: |b| < 2 · 2^2 = 8 (refuerzos de hasta +12 dB). */
#define DSP_DESPLAZ_MAX 2

typedef int32_t dsp_muestra_t;  /* Q31 */
typedef int32_t dsp_coef_t;     /* Q2.30 */
typedef int32_t dsp_ganancia_t; /* Q31, de 0 a DSP_Q31_UNO */

/*
 * Banco de coeficientes: lo escribe el PROCPU completo (en el banco inactivo) y el
 * APPCPU lo lee al empezar cada bloque. Todo lo que el APPCPU necesita está aquí,
 * ya calculado.
 */

struct dsp_banco {
	dsp_coef_t coef[CONSOLA_NUM_BANDAS][DSP_NUM_COEF];
	/* Los numeradores b están divididos por 2^desplaz[banda]. */
	uint8_t desplaz[CONSOLA_NUM_BANDAS];
	/* Atenuación previa a los filtros (≤ 1) para que ningún tramo de la cadena sature. */
	dsp_ganancia_t preamp;
	/* Ganancia del volumen (≤ 1); 0 = silencio exacto. */
	dsp_ganancia_t volumen;
	/* Número de secuencia del banco (lo usan los tres bancos entre núcleos). */
	uint32_t secuencia;
};

/* Estado del procesamiento: vive en el APPCPU y no se comparte. */
struct dsp_estado {
	/* Historia de cada biquad, por banda y canal: x[n−1], x[n−2], y[n−1], y[n−2]. */
	dsp_muestra_t x1[CONSOLA_NUM_BANDAS][CONSOLA_CANALES];
	dsp_muestra_t x2[CONSOLA_NUM_BANDAS][CONSOLA_CANALES];
	dsp_muestra_t y1[CONSOLA_NUM_BANDAS][CONSOLA_CANALES];
	dsp_muestra_t y2[CONSOLA_NUM_BANDAS][CONSOLA_CANALES];
	/* Errores de redondeo de las dos salidas anteriores (realimentación del error). */
	int32_t e1[CONSOLA_NUM_BANDAS][CONSOLA_CANALES];
	int32_t e2[CONSOLA_NUM_BANDAS][CONSOLA_CANALES];
	/* Coeficientes con que terminó el bloque anterior: si el banco cambia, el bloque
	 * pasa de estos a los nuevos muestra a muestra (sin escalón). */
	dsp_coef_t coef_previo[CONSOLA_NUM_BANDAS][DSP_NUM_COEF];
	uint8_t desplaz_previo[CONSOLA_NUM_BANDAS];
	bool hay_previo;
	/* Ganancias aplicadas al final del bloque anterior (punto de partida de las rampas). */
	dsp_ganancia_t preamp_actual;
	dsp_ganancia_t volumen_actual;
	/* SILENCIO del usuario: el volumen baja a 0 con la rampa del bloque (lo fija el llamador). */
	bool silenciar;
	/* Rampa de silencio por búfer vacío: 1 = sonando, 0 = en silencio. */
	dsp_ganancia_t desvanecer;
	/* Última muestra de entrada de cada canal (se repite mientras el búfer está vacío). */
	dsp_muestra_t ultima_entrada[CONSOLA_CANALES];
	/* Contadores para el supervisor y las pruebas. */
	uint32_t saturaciones;  /* salidas de biquad recortadas al rango Q31 */
	uint32_t bloques_vacios;
};

/*
 * Estado inicial: filtros en reposo, ganancias en 0 (el primer bloque sube con
 * rampa hasta las del banco) y salida sonando (sin rampa de silencio pendiente).
 */
void dsp_iniciar(struct dsp_estado *st);

/*
 * Procesa un bloque de CONSOLA_MUESTRAS_POR_BLOQUE tramas de CONSOLA_CANALES canales,
 * intercaladas. `entrada` en PCM de 24 bits empaquetado (3 bytes little endian por
 * muestra, el formato del enlace y del búfer), o NULL si el búfer está vacío.
 * `salida` en 32 bits con signo, justificados a la izquierda (el formato del I2S).
 * Ruta dura: sin double, divisiones, libm ni malloc.
 *
 * Contrato con el llamador (tres bancos entre núcleos, REQ-03): leer el índice del
 * banco activo una sola vez al empezar el bloque y pasar ese puntero. La función lee
 * `banco` durante todo el bloque; si el llamador volviera a leer el índice a mitad, un
 * bloque podría mezclar coeficientes viejos y nuevos.
 */
void dsp_procesar_bloque(struct dsp_estado *st, const struct dsp_banco *banco,
			 const uint8_t *entrada, int32_t *salida);


/* ---- Conversiones (16 / 24 bits ↔ Q31 ↔ 32 bits) ----------------------------------- */

/* Una muestra de 24 bits empaquetada (3 bytes little endian) a Q31 (justificada a la izquierda). */
static inline int32_t dsp_s24_a_q31(const uint8_t *p)
{
	return (int32_t)(((uint32_t)p[0] << 8) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 24));
}

/* Q31 a 24 bits empaquetados (se descartan los 8 bits bajos, sin redondeo). */
static inline void dsp_q31_a_s24(int32_t x, uint8_t *p)
{
	const uint32_t u = (uint32_t)x;

	p[0] = (uint8_t)(u >> 8);
	p[1] = (uint8_t)(u >> 16);
	p[2] = (uint8_t)(u >> 24);
}

/* `n` muestras de 16 bits a 24 bits empaquetados (x · 2^8): el tono de prueba y las pruebas. */
static inline void dsp_s16_a_s24(const int16_t *x, size_t n, uint8_t *salida)
{
	for (size_t i = 0; i < n; i++) {
		dsp_q31_a_s24((int32_t)((uint32_t)(int32_t)x[i] << 16), &salida[3u * i]);
	}
}

static inline int32_t dsp_s16_a_q31(int16_t x)
{
	return (int32_t)((uint32_t)(int32_t)x << 16);
}

/* Q31 a 16 bits con redondeo al más cercano y saturación. */
static inline int16_t dsp_q31_a_s16(int32_t x)
{
	int64_t r = ((int64_t)x + (1 << 15)) >> 16;

	return (int16_t)(r > INT16_MAX ? INT16_MAX : r);
}

#endif /* CONSOLA_DSP_H_ */
