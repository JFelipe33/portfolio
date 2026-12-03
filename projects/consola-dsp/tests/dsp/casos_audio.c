/*
 * Pruebas del tono de prueba y
 * decisiones por bloque del APPCPU (arranque y vacíos). Referencias independientes:
 * el bloque con 5 bandas de dsp_procesar_bloque, sin() de libm y la regla del diseño.
 */

#include "comun/prueba.h"
#include "config/consola_config.h"
#include "dsp/ciclo.h"
#include "dsp/dsp.h"
#include "pcm24.h"
#include "dsp/generador.h"
#include "eq_coef/eq_coef.h"

#include <math.h>
#include <stdint.h>
#include <string.h>

#define N_MUESTRAS (CONSOLA_MUESTRAS_POR_BLOQUE * CONSOLA_CANALES)

SUITE(audio);

/* 1 kHz a −6 dBFS: tabla de 96 muestras (un ciclo a 96 kHz), continua entre bloques, igual en los canales. */
PRUEBA(audio, tono_por_tabla)
{
	static struct gen_tono g;
	static int16_t blq[2][N_MUESTRAS];
	const double pi = 3.14159265358979323846;

	VERIFICAR_IGUAL(gen_tono_iniciar(&g, GEN_TONO_HZ, CONSOLA_FS_HZ, GEN_AMPLITUD_6DBFS), 0);
	VERIFICAR_IGUAL(g.largo, 96);
	gen_tono_bloque(&g, blq[0], 300, CONSOLA_CANALES); /* bloque corto: cruza el fin de la tabla */
	gen_tono_bloque(&g, blq[1], 300, CONSOLA_CANALES);
	/* La salida de 24 bits es la misma tabla · 2^8, con la misma fase. */
	{
		struct gen_tono g24;
		static uint8_t b24[300 * CONSOLA_CANALES * 3];

		VERIFICAR_IGUAL(gen_tono_iniciar(&g24, GEN_TONO_HZ, CONSOLA_FS_HZ, GEN_AMPLITUD_6DBFS), 0);
		gen_tono_bloque24(&g24, b24, 300, CONSOLA_CANALES);
		for (unsigned int i = 0; i < 300u * CONSOLA_CANALES; i++) {
			VERIFICAR_IGUAL(dsp_s24_a_q31(&b24[3u * i]), dsp_s16_a_q31(blq[0][i]));
		}
	}
	for (unsigned int k = 0; k < 600; k++) {
		const int16_t v = blq[k / 300][(k % 300) * CONSOLA_CANALES];
		const double ref = GEN_AMPLITUD_6DBFS * sin(2.0 * pi * GEN_TONO_HZ * k / CONSOLA_FS_HZ);

		VERIFICAR(fabs(v - ref) <= 0.5);
		VERIFICAR_IGUAL(blq[k / 300][(k % 300) * CONSOLA_CANALES + 1], v);
	}
	VERIFICAR_IGUAL(gen_tono_iniciar(&g, 1, 44101, 100), -1); /* periodo demasiado largo */
}

/* Arranque con medio búfer, vacío y generador. */
PRUEBA(audio, ciclo_arranque_y_vacios)
{
	struct ciclo c;
	struct ciclo_paso p;

	ciclo_iniciar(&c);
	p = ciclo_bloque(&c, CONSOLA_ARRANQUE_BLOQUES - 1, false);
	VERIFICAR(!p.consumir && !p.vacio);
	p = ciclo_bloque(&c, CONSOLA_ARRANQUE_BLOQUES, false);
	VERIFICAR(p.consumir && c.estado == CICLO_SONANDO);
	p = ciclo_bloque(&c, 1, false);
	VERIFICAR(p.consumir);
	p = ciclo_bloque(&c, 0, false);
	VERIFICAR(!p.consumir && p.vacio && c.vacios == 1 && c.estado == CICLO_ESPERANDO);
	p = ciclo_bloque(&c, 5, false); /* tras un vacío vuelve a esperar el arranque */
	VERIFICAR(!p.consumir && !p.vacio);
	p = ciclo_bloque(&c, 0, true); /* generador: ni consume ni cuenta vacíos */
	VERIFICAR(!p.consumir && !p.vacio && c.vacios == 1);

}
