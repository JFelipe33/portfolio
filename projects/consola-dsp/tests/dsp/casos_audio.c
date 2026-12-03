/*
 * Pruebas de lo que agrega S5 a lib/dsp: bandas variables, tono de prueba y
 * decisiones por bloque del APPCPU (arranque, vacíos, XSMT). Referencias independientes:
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

static int16_t entrada[N_MUESTRAS];
static int32_t sal_ref[N_MUESTRAS];
static int32_t sal_n[N_MUESTRAS];

/* Bandas reales más allá de las activas son planas: 3, 5 y 20 biquads dan lo mismo. */
PRUEBA(audio, bandas_variables)
{
	struct eq_ajustes aj;
	struct dsp_banco banco;
	static struct dsp_estado a, b;
	const uint32_t ns[] = {3, 20, 99 /* se limita a DSP_BANDAS_MAX */};

	eq_ajustes_por_omision(&aj);
	aj.banda[0].ganancia_cdb = 600;
	aj.banda[1].ganancia_cdb = -450;
	aj.banda[2].ganancia_cdb = 300;
	VERIFICAR_IGUAL(eq_banco_construir(&aj, &banco), 0);
	for (unsigned int i = 0; i < N_MUESTRAS; i++) {
		entrada[i] = (int16_t)((i * 7919u) % 40000u) - 20000;
	}
	for (unsigned int k = 0; k < sizeof(ns) / sizeof(ns[0]); k++) {
		dsp_iniciar(&a);
		dsp_iniciar(&b);
		for (int r = 0; r < 3; r++) { /* varios bloques: la historia también coincide */
			dsp_bloque16(&a, &banco, entrada, sal_ref);
			dsp_bloque16_n(&b, &banco, entrada, sal_n, ns[k]);
			VERIFICAR(memcmp(sal_ref, sal_n, sizeof(sal_ref)) == 0);
		}
	}
	/* Con 0 bandas el banco no se usa: difiere del filtrado. */
	dsp_iniciar(&b);
	dsp_bloque16_n(&b, &banco, entrada, sal_n, 0);
	VERIFICAR(memcmp(sal_ref, sal_n, sizeof(sal_ref)) != 0);
}

/* 1 kHz a −6 dBFS: tabla de 441 muestras, continua entre bloques, igual en los canales. */
PRUEBA(audio, tono_por_tabla)
{
	static struct gen_tono g;
	static int16_t blq[2][N_MUESTRAS];
	const double pi = 3.14159265358979323846;

	VERIFICAR_IGUAL(gen_tono_iniciar(&g, GEN_TONO_HZ, CONSOLA_FS_HZ, GEN_AMPLITUD_6DBFS), 0);
	VERIFICAR_IGUAL(g.largo, 441);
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

/* Arranque con medio búfer, vacío, generador y XSMT tras `umbral` bloques sanos. */
PRUEBA(audio, ciclo_y_xsmt)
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

	VERIFICAR(!ciclo_xsmt(&c, true, false, 3));
	VERIFICAR(!ciclo_xsmt(&c, true, false, 3));
	VERIFICAR(ciclo_xsmt(&c, true, false, 3));
	VERIFICAR(!ciclo_xsmt(&c, true, true, 3)); /* SILENCIO lo baja en el acto */
	VERIFICAR(!ciclo_xsmt(&c, true, false, 3)); /* y vuelve a contar desde cero */
	VERIFICAR(!ciclo_xsmt(&c, true, false, 3));
	VERIFICAR(ciclo_xsmt(&c, true, false, 3));
	VERIFICAR(!ciclo_xsmt(&c, false, false, 3)); /* bloque no sano */
}
