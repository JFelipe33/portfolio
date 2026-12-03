/*
 * Batería de firmware/lib/dsp y firmware/lib/eq_coef que no necesita referencia externa:
 * conversiones, transparencia, volumen y rampas, rampa de silencio por búfer vacío,
 * ±12 dB a escala completa sin saturar, cambio de banco sin reiniciar estados, canales
 * independientes, bypass, límites de los ajustes y preamplificación.
 *
 * Lo que se compara contra una referencia independiente (coeficientes frente a
 * Python, respuesta en frecuencia, ruido frente a scipy, cambio de banco frente a un
 * DF-I en doble) vive en tests/ref/ y usa los vectores de tests/dsp/exportar_dsp.c.
 */

#include "comun/prueba.h"
#include "config/consola_config.h"
#include "dsp/dsp.h"
#include "pcm24.h"
#include "eq_coef/eq_coef.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define N CONSOLA_MUESTRAS_POR_BLOQUE
#define C CONSOLA_CANALES
#define PI 3.14159265358979323846

/*
 * Tolerancias en LSB de la salida de 32 bits. Con Plano o bypass la cadena es la
 * identidad exacta en las dos variantes (bandas a 0 dB = 1, 0, 0, 0, 0) por el margen
 * fijo de la preamplificación; la tolerancia
 * cubre el redondeo de las ganancias. Q31: unos pocos LSB. Float: 24 bits de mantisa.
 */
#define TOL_IDENTIDAD 2
#define TOL_PASO 128
#define UNO_BANCO DSP_Q31_UNO

SUITE(dsp);

static struct dsp_estado st;
static struct dsp_banco banco;
static struct eq_ajustes aj;
static int16_t entrada[N * C];
static int32_t salida[N * C];
static int32_t anterior[N * C];

static void construir(void)
{
	VERIFICAR_IGUAL(eq_banco_construir(&aj, &banco), 0);
}

static void ajustes_preset(unsigned int preset, uint8_t volumen)
{
	memset(&aj, 0, sizeof(aj));
	VERIFICAR_IGUAL(eq_preset_aplicar(preset, &aj), 0);
	aj.volumen_pct = volumen;
	construir();
}

static void llenar_constante(int16_t valor)
{
	for (unsigned int i = 0; i < N * C; i++) {
		entrada[i] = valor;
	}
}

/* Seno de amplitud `amp` en el canal izquierdo (fase continua entre bloques). */
static void llenar_seno(double f_hz, double amp, uint32_t *n0, int con_derecho)
{
	for (unsigned int n = 0; n < N; n++) {
		double v = amp * sin(2.0 * PI * f_hz * (double)(*n0 + n) / CONSOLA_FS_HZ);
		int16_t s = (int16_t)lround(v);

		entrada[n * C] = s;
		for (unsigned int c = 1; c < C; c++) {
			entrada[n * C + c] = con_derecho ? s : 0;
		}
	}
	*n0 += N;
}

static void procesar(void)
{
	memcpy(anterior, salida, sizeof(salida));
	dsp_bloque16(&st, &banco, entrada, salida);
}

static int64_t dif(int64_t a, int64_t b)
{
	return a > b ? a - b : b - a;
}

/* Margen fijo de la preamplificación (CONSOLA_PREAMP_MARGEN_CDB), lineal. */
static double margen_lineal(void)
{
	return pow(10.0, -CONSOLA_PREAMP_MARGEN_CDB / 2000.0);
}

/* Salida esperada de la identidad: la entrada · 2^16 · la preamplificación del banco. */
static int64_t identidad_esperada(int16_t x)
{
	return llround((double)x * 65536.0 * ((double)banco.preamp / (double)UNO_BANCO));
}

PRUEBA(dsp, conversiones_16_bits)
{
	for (int32_t x = INT16_MIN; x <= INT16_MAX; x++) {
		int32_t q = dsp_s16_a_q31((int16_t)x);

		VERIFICAR_IGUAL(q, (int64_t)x * 65536);
		VERIFICAR_IGUAL(dsp_q31_a_s16(q), x);
	}
	VERIFICAR_IGUAL(dsp_q31_a_s16(INT32_MAX), INT16_MAX);
	VERIFICAR_IGUAL(dsp_q31_a_s16(INT32_MIN), INT16_MIN);
	/* Medio LSB de 16 bits redondea hacia arriba. */
	VERIFICAR_IGUAL(dsp_q31_a_s16(0x8000), 1);
	VERIFICAR_IGUAL(dsp_q31_a_s16(0x7FFF), 0);
}

PRUEBA(dsp, plano_a_volumen_maximo_es_transparente)
{
	uint32_t n0 = 0u;

	ajustes_preset(0u, 100u);
	VERIFICAR(fabs((double)banco.preamp / (double)UNO_BANCO - margen_lineal()) < 1e-6);
	VERIFICAR_IGUAL(banco.volumen, UNO_BANCO);
	dsp_iniciar(&st);
	for (int b = 0; b < 4; b++) {
		llenar_seno(997.0, 30000.0, &n0, 1);
		procesar();
	}
	/* Pasado el primer bloque (rampa desde 0), la salida es la entrada · 2^16 · margen. */
	for (unsigned int i = 0; i < N * C; i++) {
		VERIFICAR(dif(salida[i], identidad_esperada(entrada[i])) <= TOL_IDENTIDAD);
	}
	VERIFICAR_IGUAL(st.saturaciones, 0u);
}

PRUEBA(dsp, silencio_baja_en_un_bloque_sin_escalon)
{
	uint32_t n0 = 0u;

	ajustes_preset(0u, 100u);
	dsp_iniciar(&st);
	for (int b = 0; b < 3; b++) {
		llenar_seno(1000.0, 20000.0, &n0, 1);
		procesar();
	}
	st.silenciar = true;
	llenar_seno(1000.0, 20000.0, &n0, 1);
	procesar();
	/* La última muestra del bloque ya es 0 y la rampa no tiene saltos. */
	for (unsigned int c = 0; c < C; c++) {
		VERIFICAR_IGUAL(salida[(N - 1) * C + c], 0);
	}
	llenar_seno(1000.0, 20000.0, &n0, 1);
	procesar();
	for (unsigned int i = 0; i < N * C; i++) {
		VERIFICAR_IGUAL(salida[i], 0);
	}
	st.silenciar = false; /* vuelve con la rampa del bloque siguiente */
	llenar_seno(1000.0, 20000.0, &n0, 1);
	procesar();
	VERIFICAR(salida[(N - 1) * C] != 0 || salida[(N - 2) * C] != 0);
}

PRUEBA(dsp, entrada_de_24_bits)
{
	static uint8_t e24[N * C * CONSOLA_BYTES_POR_MUESTRA];
	uint8_t m[3];

	/* Ida y vuelta exacta y extensión de signo. */
	for (int32_t v = -(1 << 23); v < (1 << 23); v += 4099) {
		dsp_q31_a_s24((int32_t)((uint32_t)v << 8), m);
		VERIFICAR_IGUAL(dsp_s24_a_q31(m), (int32_t)((uint32_t)v << 8));
	}
	/* Los 8 bits bajos de la entrada llegan a la salida: plano, volumen 100 %. */
	ajustes_preset(0u, 100u);
	dsp_iniciar(&st);
	for (int b = 0; b < 3; b++) {
		for (unsigned int i = 0; i < N * C; i++) {
			const int32_t v = (int32_t)(i * 2654435761u % 16000000u) - 8000000;

			dsp_q31_a_s24((int32_t)((uint32_t)v << 8), &e24[3u * i]);
		}
		dsp_procesar_bloque(&st, &banco, e24, salida);
	}
	for (unsigned int i = 0; i < N * C; i++) {
		const double esperado = (double)dsp_s24_a_q31(&e24[3u * i]) *
					((double)banco.preamp / (double)UNO_BANCO);

		/* Dos productos Q31 cerca de la escala completa: hasta ±2 LSB cada uno. */
		VERIFICAR(fabs((double)salida[i] - esperado) <= 2 * TOL_IDENTIDAD);
	}
	VERIFICAR_IGUAL(st.saturaciones, 0u);
}

PRUEBA(dsp, bypass_es_la_identidad)
{
	uint32_t n0 = 0u;

	ajustes_preset(0u, 100u);
	for (unsigned int b = 0; b < CONSOLA_NUM_BANDAS; b++) {
		aj.banda[b].ganancia_cdb = CONSOLA_GANANCIA_MAX_CDB;
	}
	aj.bypass = true;
	construir();
	VERIFICAR(fabs((double)banco.preamp / (double)UNO_BANCO - margen_lineal()) < 1e-6);
	dsp_iniciar(&st);
	for (int b = 0; b < 3; b++) {
		llenar_seno(5000.0, 30000.0, &n0, 1);
		procesar();
	}
	for (unsigned int i = 0; i < N * C; i++) {
		VERIFICAR(dif(salida[i], identidad_esperada(entrada[i])) <= TOL_IDENTIDAD);
	}
}

PRUEBA(dsp, volumen_cero_da_silencio_exacto)
{
	uint32_t n0 = 0u;

	ajustes_preset(1u, 100u);
	dsp_iniciar(&st);
	for (int b = 0; b < 3; b++) {
		llenar_seno(440.0, 20000.0, &n0, 1);
		procesar();
	}
	aj.volumen_pct = 0u;
	construir();
	llenar_seno(440.0, 20000.0, &n0, 1);
	procesar();
	/* La rampa termina exactamente en 0 en la última muestra del bloque. */
	for (unsigned int c = 0; c < C; c++) {
		VERIFICAR_IGUAL(salida[(N - 1) * C + c], 0);
	}
	llenar_seno(440.0, 20000.0, &n0, 1);
	procesar();
	for (unsigned int i = 0; i < N * C; i++) {
		VERIFICAR_IGUAL(salida[i], 0);
	}
	/* SILENCIO también: ganancia digital 0 aunque el volumen esté arriba. */
	aj.volumen_pct = 100u;
	aj.silencio = true;
	construir();
	VERIFICAR_IGUAL(banco.volumen, 0);
	procesar();
	procesar();
	for (unsigned int i = 0; i < N * C; i++) {
		VERIFICAR_IGUAL(salida[i], 0);
	}
}

/* Comprueba que en todo el bloque (y en la unión con el anterior) ningún salto entre
 * muestras consecutivas pasa del paso de la rampa. Entrada constante: la salida es la
 * ganancia misma, escalada. */
static void verificar_rampa_lineal(unsigned int canal)
{
	int64_t inicio = anterior[(N - 1) * C + canal];
	int64_t fin = salida[(N - 1) * C + canal];
	int64_t paso = dif(fin, inicio) / N;
	int64_t previo = inicio;

	for (unsigned int n = 0; n < N; n++) {
		int64_t v = salida[n * C + canal];

		VERIFICAR(dif(v, previo) <= paso + TOL_PASO);
		/* Monótona hacia el objetivo. */
		VERIFICAR(fin >= inicio ? v >= previo - TOL_PASO : v <= previo + TOL_PASO);
		previo = v;
	}
}

PRUEBA(dsp, rampa_de_volumen_sin_saltos)
{
	static const uint8_t volumenes[] = {100u, 10u, 70u, 1u, 100u};

	ajustes_preset(0u, 100u);
	dsp_iniciar(&st);
	llenar_constante(16384);
	for (int b = 0; b < 3; b++) {
		procesar();
	}
	for (unsigned int i = 0; i < sizeof(volumenes); i++) {
		aj.volumen_pct = volumenes[i];
		construir();
		procesar();
		for (unsigned int c = 0; c < C; c++) {
			verificar_rampa_lineal(c);
			/* La rampa llega exactamente al objetivo en la última muestra. */
			const int32_t pre = (int32_t)(((int64_t)dsp_s16_a_q31(16384) * banco.preamp +
							((int64_t)1 << 30)) >>
						       31);

			VERIFICAR_IGUAL(salida[(N - 1) * C + c],
					(int32_t)(((int64_t)pre * banco.volumen + ((int64_t)1 << 30)) >>
						  31));
		}
	}
}

PRUEBA(dsp, bufer_vacio_baja_en_104_muestras_y_vuelve)
{
	const int R = CONSOLA_RAMPA_SILENCIO_MUESTRAS;

	ajustes_preset(0u, 100u);
	dsp_iniciar(&st);
	llenar_constante(16384);
	for (int b = 0; b < 3; b++) {
		procesar();
	}
	const int64_t estable = salida[(N - 1) * C];
	const int64_t paso = estable / R;

	/* Búfer vacío: baja en R muestras, sin escalón, y queda en cero exacto. */
	memcpy(anterior, salida, sizeof(salida));
	dsp_bloque16(&st, &banco, NULL, salida);
	VERIFICAR_IGUAL(st.bloques_vacios, 1u);
	int64_t previo = estable;

	for (int n = 0; n < N; n++) {
		for (unsigned int c = 0; c < C; c++) {
			int64_t v = salida[n * C + c];

			if (n >= R - 1) {
				VERIFICAR_IGUAL(v, 0);
			} else {
				VERIFICAR(v > 0);
			}
			VERIFICAR(v <= previo + TOL_PASO);
			VERIFICAR(dif(v, previo) <= paso + TOL_PASO);
		}
		previo = salida[n * C];
	}
	/* Sigue vacío: todo el bloque en cero. */
	dsp_bloque16(&st, &banco, NULL, salida);
	for (unsigned int i = 0; i < N * C; i++) {
		VERIFICAR_IGUAL(salida[i], 0);
	}
	/* Vuelve el audio: sube en R muestras desde cero, sin escalón. */
	procesar();
	previo = 0;
	for (int n = 0; n < N; n++) {
		int64_t v = salida[n * C];

		VERIFICAR(dif(v, previo) <= paso + TOL_PASO);
		VERIFICAR(v >= previo - TOL_PASO);
		if (n >= R - 1) {
			VERIFICAR(dif(v, estable) <= TOL_IDENTIDAD);
		}
		previo = v;
	}
	VERIFICAR_IGUAL(st.bloques_vacios, 2u);
}

/*
 * Barre senos a escala completa y devuelve cuántas saturaciones hubo en total. Cada
 * frecuencia empieza desde el reposo, con las ganancias del banco ya puestas (sin la
 * rampa de arranque del DSP) y, si `suave`, con una entrada gradual de 10 ms (coseno
 * alzado durante el primer bloque).
 *
 * Por qué la entrada gradual: un seno que se enciende de golpe arrastra un
 * transitorio de baja frecuencia (la conmutación misma); un shelf que corta graves lo
 * convierte en un desplazamiento que se suma al tono. Con el filtro ideal en doble,
 * un tono de 500 Hz a escala completa encendido de golpe tras un shelf de −12 dB en
 * 80 Hz llega a 1,02 (+0,67 dB): ninguna preamplificación razonable evita eso para
 * cualquier conmutación (un coseno que empieza en su pico es un escalón). "Entrada a
 * escala completa" es un tono a 0 dBFS como llega en la práctica; lo más brusco lo
 * recorta la saturación, que para eso existe.
 */
static uint32_t tono_escala_completa(double f, int suave)
{
	uint32_t n0 = 0u;

	dsp_iniciar(&st);
	st.preamp_actual = banco.preamp;
	st.volumen_actual = banco.volumen;
	for (int b = 0; b < 10; b++) {
		llenar_seno(f, 32767.0, &n0, 1);
		if (b == 0 && suave) {
			for (unsigned int n = 0; n < N; n++) {
				double env = 0.5 * (1.0 - cos(PI * (double)n / N));

				for (unsigned int c = 0; c < C; c++) {
					entrada[n * C + c] = (int16_t)lround(entrada[n * C + c] * env);
				}
			}
		}
		procesar();
	}
	return st.saturaciones;
}

static uint32_t barrer_escala_completa(int suave)
{
	uint32_t total = 0u;

	for (int k = 0; k < 40; k++) {
		/* 40 frecuencias logarítmicas de 20 Hz a 20 kHz. */
		total += tono_escala_completa(20.0 * pow(1000.0, k / 39.0), suave);
	}
	return total;
}

/* Un pico de +12 dB con Q máxima (el más angosto) en la banda `b` y frecuencia f0; tono a
 * escala completa en la propia f0 y en el barrido. Devuelve las saturaciones. */
static uint32_t pico_angosto(unsigned int b, uint32_t f0)
{
	ajustes_preset(0u, 100u);
	aj.banda[b] = (struct eq_banda){f0, CONSOLA_GANANCIA_MAX_CDB, CONSOLA_Q_MAX_MIL};
	construir();
	return tono_escala_completa((double)f0, 1) + barrer_escala_completa(1);
}

static void todas_las_bandas(int32_t ganancia_cdb, uint32_t q_pico_mil)
{
	ajustes_preset(0u, 100u);
	for (unsigned int b = 0; b < CONSOLA_NUM_BANDAS; b++) {
		aj.banda[b].ganancia_cdb = ganancia_cdb;
		if (consola_bandas[b].tipo == CONSOLA_BANDA_PICO) {
			aj.banda[b].q_mil = q_pico_mil;
		}
	}
	construir();
}

PRUEBA(dsp, mas_menos_12_db_a_escala_completa_no_satura)
{
	todas_las_bandas(CONSOLA_GANANCIA_MAX_CDB, CONSOLA_Q_PICO_DEF_MIL);
	VERIFICAR_IGUAL(barrer_escala_completa(1), 0u);
	/* Q mínima: las bandas reforzadas se solapan más y la curva sube más. */
	todas_las_bandas(CONSOLA_GANANCIA_MAX_CDB, CONSOLA_Q_MIN_MIL);
	VERIFICAR_IGUAL(barrer_escala_completa(1), 0u);
	todas_las_bandas(-CONSOLA_GANANCIA_MAX_CDB, CONSOLA_Q_MIN_MIL);
	VERIFICAR_IGUAL(barrer_escala_completa(1), 0u);
	/* Alternadas: un tramo intermedio sube aunque la curva final baje. */
	todas_las_bandas(CONSOLA_GANANCIA_MAX_CDB, CONSOLA_Q_MAX_MIL);
	for (unsigned int b = 1; b < CONSOLA_NUM_BANDAS; b += 2) {
		aj.banda[b].ganancia_cdb = -CONSOLA_GANANCIA_MAX_CDB;
	}
	construir();
	VERIFICAR_IGUAL(barrer_escala_completa(1), 0u);
	/* Los presets de fábrica, también. */
	for (unsigned int p = 0; p < EQ_NUM_PRESETS; p++) {
		ajustes_preset(p, 100u);
		VERIFICAR_IGUAL(barrer_escala_completa(1), 0u);
	}
	/*
	 * Picos angostos (Q = 4, +12 dB) en los extremos de cada banda de pico y donde la
	 * rejilla de 128 puntos sola caía más lejos del pico (en la revisión: 63 Hz daba 22
	 * saturaciones, 7963 Hz 2282 y 15 525 Hz 4174). Tono en la propia f0.
	 */
	VERIFICAR_IGUAL(pico_angosto(1u, 50u), 0u);
	VERIFICAR_IGUAL(pico_angosto(1u, 63u), 0u);
	VERIFICAR_IGUAL(pico_angosto(1u, 2000u), 0u);
	VERIFICAR_IGUAL(pico_angosto(2u, 200u), 0u);
	VERIFICAR_IGUAL(pico_angosto(2u, 7963u), 0u);
	VERIFICAR_IGUAL(pico_angosto(2u, 8000u), 0u);
	VERIFICAR_IGUAL(pico_angosto(3u, 1000u), 0u);
	VERIFICAR_IGUAL(pico_angosto(3u, 7963u), 0u);
	VERIFICAR_IGUAL(pico_angosto(3u, 15525u), 0u);
	VERIFICAR_IGUAL(pico_angosto(3u, 16000u), 0u);
	/* Dos picos vecinos de Q mínima: el máximo cae entre las dos f0, no en ninguna. */
	ajustes_preset(0u, 100u);
	aj.banda[2] = (struct eq_banda){2000u, CONSOLA_GANANCIA_MAX_CDB, CONSOLA_Q_MIN_MIL};
	aj.banda[3] = (struct eq_banda){2500u, CONSOLA_GANANCIA_MAX_CDB, CONSOLA_Q_MIN_MIL};
	construir();
	VERIFICAR_IGUAL(tono_escala_completa(2236.0, 1) + barrer_escala_completa(1), 0u);

	/* Controles de que la prueba distingue: sin preamplificación satura, y el
	 * encendido de golpe tras un corte de graves también (ver barrer_escala_completa);
	 * con el margen de 3 dB este último ya no satura. */
	todas_las_bandas(CONSOLA_GANANCIA_MAX_CDB, CONSOLA_Q_MIN_MIL);
	banco.preamp = UNO_BANCO;
	VERIFICAR(barrer_escala_completa(1) > 0u);
	todas_las_bandas(-CONSOLA_GANANCIA_MAX_CDB, CONSOLA_Q_MIN_MIL);
	VERIFICAR_IGUAL(barrer_escala_completa(0), 0u);
	banco.preamp = UNO_BANCO;
	VERIFICAR(barrer_escala_completa(0) > 0u);
}

PRUEBA(dsp, cambio_de_banco_conserva_los_estados)
{
	static int32_t reiniciado[N * C];
	struct dsp_banco banco_a;
	struct dsp_banco banco_b;
	uint32_t n0 = 0u;

	ajustes_preset(2u, 100u); /* Graves+ */
	banco_a = banco;
	ajustes_preset(3u, 100u); /* Brillante */
	banco_b = banco;

	banco = banco_a;
	dsp_iniciar(&st);
	for (int b = 0; b < 6; b++) {
		llenar_seno(150.0, 16000.0, &n0, 1);
		procesar();
	}
	/*
	 * Cambio de banco a mitad de la reproducción. Que el transitorio no pase del
	 * teórico (los coeficientes nuevos sobre los estados viejos) lo comprueba
	 * tests/ref frente a un DF-I en doble; aquí, que los estados se conservan.
	 */
	struct dsp_estado copia = st;

	banco = banco_b;
	llenar_seno(150.0, 16000.0, &n0, 1);
	procesar();

	/* Con los estados reiniciados el bloque sería otro (los estados sí se conservaron). */
	struct dsp_estado limpio;

	dsp_iniciar(&limpio);
	limpio.preamp_actual = copia.preamp_actual;
	limpio.volumen_actual = copia.volumen_actual;
	dsp_bloque16(&limpio, &banco_b, entrada, reiniciado);
	VERIFICAR(dif(reiniciado[0], salida[0]) > 1000);
	VERIFICAR_IGUAL(st.saturaciones, 0u);
}

PRUEBA(dsp, canales_independientes)
{
	uint32_t n0 = 0u;

	ajustes_preset(1u, 80u);
	dsp_iniciar(&st);
	for (int b = 0; b < 4; b++) {
		llenar_seno(1234.0, 25000.0, &n0, 0); /* solo el izquierdo */
		procesar();
		for (unsigned int n = 0; n < N; n++) {
			for (unsigned int c = 1; c < C; c++) {
				VERIFICAR_IGUAL(salida[n * C + c], 0);
			}
		}
	}
}

PRUEBA(dsp, ajustes_fuera_de_rango_se_limitan)
{
	eq_ajustes_por_omision(&aj);
	VERIFICAR_IGUAL(aj.volumen_pct, CONSOLA_VOLUMEN_DEF_PCT);
	aj.banda[0].f0_hz = 1u;      /* bajo el mínimo de Graves */
	aj.banda[0].q_mil = 3000u;   /* los shelf tienen Q fija */
	aj.banda[1].ganancia_cdb = 125;   /* 1,25 dB → 1,5 dB */
	aj.banda[2].ganancia_cdb = -125;  /* −1,25 dB → −1,5 dB */
	aj.banda[3].ganancia_cdb = 5000;  /* +50 dB → +12 dB */
	aj.banda[4].f0_hz = 100000u; /* sobre el máximo de Agudos */
	aj.volumen_pct = 200u;
	VERIFICAR_IGUAL(eq_ajustes_limitar(&aj), 7u);
	VERIFICAR_IGUAL(aj.banda[0].f0_hz, consola_bandas[0].f0_min_hz);
	VERIFICAR_IGUAL(aj.banda[0].q_mil, CONSOLA_Q_SHELF_MIL);
	VERIFICAR_IGUAL(aj.banda[1].ganancia_cdb, 150);
	VERIFICAR_IGUAL(aj.banda[2].ganancia_cdb, -150);
	VERIFICAR_IGUAL(aj.banda[3].ganancia_cdb, CONSOLA_GANANCIA_MAX_CDB);
	VERIFICAR_IGUAL(aj.banda[4].f0_hz, consola_bandas[4].f0_max_hz);
	VERIFICAR_IGUAL(aj.volumen_pct, CONSOLA_VOLUMEN_MAX_PCT);
	/* Ya limitados: nada más que corregir. */
	VERIFICAR_IGUAL(eq_ajustes_limitar(&aj), 0u);
	/* Los presets de fábrica están dentro de los rangos. */
	for (unsigned int p = 0; p < EQ_NUM_PRESETS; p++) {
		VERIFICAR_IGUAL(eq_preset_aplicar(p, &aj), 0);
		VERIFICAR_IGUAL(eq_ajustes_limitar(&aj), 0u);
	}
	VERIFICAR_IGUAL(eq_preset_aplicar(EQ_NUM_PRESETS, &aj), -1);
}

PRUEBA(dsp, volumen_y_preamplificacion)
{
	VERIFICAR(eq_volumen_lineal(0u) == 0.0);
	VERIFICAR(fabs(eq_volumen_lineal(100u) - 1.0) < 1e-12);
	VERIFICAR(fabs(20.0 * log10(eq_volumen_lineal(1u)) + 60.0) < 1e-9);
	/* Una sola banda a +6 dB: la cadena sube ≈ 6 dB y la preamplificación lo compensa
	 * más el margen. */
	ajustes_preset(0u, 100u);
	aj.banda[2].ganancia_cdb = 600;
	construir();
	double pre_db = 20.0 * log10((double)banco.preamp / (double)UNO_BANCO);
	double esperado = -6.0 - CONSOLA_PREAMP_MARGEN_CDB / 100.0;

	VERIFICAR(fabs(pre_db - esperado) < 0.05);
	/* Solo atenuaciones: queda solo el margen (los transitorios también sobrepasan). */
	aj.banda[2].ganancia_cdb = -600;
	construir();
	pre_db = 20.0 * log10((double)banco.preamp / (double)UNO_BANCO);
	VERIFICAR(fabs(pre_db + CONSOLA_PREAMP_MARGEN_CDB / 100.0) < 0.001);
	/* Todas a 0 dB: la identidad exacta, con el mismo margen (el nivel no salta). */
	aj.banda[2].ganancia_cdb = 0;
	construir();
	pre_db = 20.0 * log10((double)banco.preamp / (double)UNO_BANCO);
	VERIFICAR(fabs(pre_db + CONSOLA_PREAMP_MARGEN_CDB / 100.0) < 0.001);
}

PRUEBA(dsp, cuantizacion_con_desplazamiento)
{
	struct eq_biquad d;
	int32_t q[DSP_NUM_COEF];
	uint8_t s = 9u;

	/* RBJ a 0 dB: b = a (identidad solo en teoría; el banco usa 1, 0, 0, 0, 0). */
	eq_rbj(CONSOLA_BANDA_PICO, 1000.0, 0.0, 1.0, CONSOLA_FS_HZ, &d);
	VERIFICAR_IGUAL(eq_cuantizar(&d, q, &s), 0);
	VERIFICAR_IGUAL(s, 0u);
	VERIFICAR_IGUAL(q[DSP_B0], DSP_Q30_UNO);
	VERIFICAR_IGUAL(q[DSP_B1], q[DSP_A1]);
	VERIFICAR_IGUAL(q[DSP_B2], q[DSP_A2]);
	/* En el banco, una banda a 0 dB es la identidad exacta. */
	ajustes_preset(0u, 100u);
	VERIFICAR_IGUAL(banco.coef[2][DSP_B0], DSP_Q30_UNO);
	VERIFICAR_IGUAL(banco.coef[2][DSP_B1], 0);
	VERIFICAR_IGUAL(banco.coef[2][DSP_A1], 0);
	VERIFICAR_IGUAL(banco.coef[2][DSP_A2], 0);
	/* Shelf bajo de +12 dB en 80 Hz: los numeradores caben (b1 ≈ −2 justo). */
	eq_rbj(CONSOLA_BANDA_SHELF_BAJO, 80.0, 12.0, 0.707, CONSOLA_FS_HZ, &d);
	VERIFICAR_IGUAL(eq_cuantizar(&d, q, &s), 0);
	VERIFICAR(s <= 1u);
	/* Shelf alto de +12 dB en 2 kHz: b0 ≈ 3,5 y b1 ≈ −5,9 no caben en Q2.30 → desplaz = 2. */
	eq_rbj(CONSOLA_BANDA_SHELF_ALTO, 2000.0, 12.0, 0.707, CONSOLA_FS_HZ, &d);
	VERIFICAR(d.b0 > 2.0);
	VERIFICAR(d.b1 < -4.0);
	VERIFICAR_IGUAL(eq_cuantizar(&d, q, &s), 0);
	VERIFICAR_IGUAL(s, 2u);
	VERIFICAR(fabs((double)q[DSP_B1] / (1 << 28) - d.b1) < 1e-8);
	/* Un numerador que no cabe ni dividido por 2^DSP_DESPLAZ_MAX se rechaza. */
	d = (struct eq_biquad){9.0, 0.0, 0.0, 0.0, 0.0};
	VERIFICAR_IGUAL(eq_cuantizar(&d, q, &s), -1);
}
