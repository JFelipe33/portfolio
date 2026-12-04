/*
 * Parámetros de la consola: el único lugar donde se fijan.
 *
 * Por qué así: el firmware de los dos núcleos, las pruebas del PC y el simulador
 * comparten estas cifras; si cada uno tuviera las suyas, un cambio (por ejemplo, otra
 * frecuencia de muestreo) dejaría a uno desincronizado sin que nada lo detectara.
 * Solo los valores primarios se escriben a mano; todo lo demás (bytes por bloque,
 * periodo, tamaño del búfer) se deriva de ellos.
 *
 * Cada valor primario puede venir de tres sitios, en este orden:
 *   1. Kconfig del firmware (CONFIG_CONSOLA_<NOMBRE>), cuando existe.
 *   2. Una definición previa (-DCONSOLA_<NOMBRE>=... desde CMake o el simulador).
 *   3. El valor por omisión de este archivo, que es el del diseño (diseno.md).
 *
 * C11 puro, sin Zephyr: leer una macro CONFIG_ no crea dependencia de Zephyr.
 */

#ifndef CONSOLA_CONFIG_H_
#define CONSOLA_CONFIG_H_

#include <stdint.h>

/* ---- Audio ------------------------------------------------------------------ */

/* Frecuencia de muestreo del DAC y del enlace (Hz). */
#if defined(CONFIG_CONSOLA_FS_HZ)
#define CONSOLA_FS_HZ CONFIG_CONSOLA_FS_HZ
#elif !defined(CONSOLA_FS_HZ)
#define CONSOLA_FS_HZ 96000
#endif

/* Muestras por canal en un bloque: 960 a 96 kHz son 10 ms, el periodo del audio. */
#if defined(CONFIG_CONSOLA_MUESTRAS_POR_BLOQUE)
#define CONSOLA_MUESTRAS_POR_BLOQUE CONFIG_CONSOLA_MUESTRAS_POR_BLOQUE
#elif !defined(CONSOLA_MUESTRAS_POR_BLOQUE)
#define CONSOLA_MUESTRAS_POR_BLOQUE 960
#endif

/* Canales del enlace y del DAC (estéreo). */
#if defined(CONFIG_CONSOLA_CANALES)
#define CONSOLA_CANALES CONFIG_CONSOLA_CANALES
#elif !defined(CONSOLA_CANALES)
#define CONSOLA_CANALES 2
#endif

/*
 * Bytes por muestra en el enlace y en el búfer compartido: PCM de 24 bits empaquetado
 * en 3 bytes little endian (protocolo v2). Fijo por el protocolo.
 */
#define CONSOLA_BYTES_POR_MUESTRA 3

/* Derivados del audio. */
#define CONSOLA_BYTES_POR_BLOQUE \
	(CONSOLA_MUESTRAS_POR_BLOQUE * CONSOLA_CANALES * CONSOLA_BYTES_POR_MUESTRA)
/* Periodo de un bloque en µs (redondeado hacia abajo: 10000 µs con los valores del diseño). */
#define CONSOLA_PERIODO_BLOQUE_US \
	((uint32_t)(((uint64_t)CONSOLA_MUESTRAS_POR_BLOQUE * 1000000u) / CONSOLA_FS_HZ))

/* ---- Búfer circular entre núcleos ------------------------------------------- */

/* Capacidad en bloques: 18 bloques de 10 ms = 180 ms de audio (103 680 B a 96 kHz y 24
 * bits). Es lo que cabe en la memoria compartida (boards/consola_shm.dtsi). */
#if defined(CONFIG_CONSOLA_BUFER_BLOQUES)
#define CONSOLA_BUFER_BLOQUES CONFIG_CONSOLA_BUFER_BLOQUES
#elif !defined(CONSOLA_BUFER_BLOQUES)
#define CONSOLA_BUFER_BLOQUES 18
#endif

#define CONSOLA_BUFER_BYTES (CONSOLA_BUFER_BLOQUES * CONSOLA_BYTES_POR_BLOQUE)
/*
 * Bloques que deben estar en el búfer antes de empezar a reproducir: la mitad,
 * redondeada hacia arriba (9 bloques = 90 ms con 18).
 */
#define CONSOLA_ARRANQUE_BLOQUES ((CONSOLA_BUFER_BLOQUES + 1) / 2)

/* ---- Enlace con el PC -------------------------------------------------------- */

/*
 * El enlace va por el USB nativo del ESP32-S3 (velocidad completa, 12 Mbit/s) con la
 * clase propia de app_procpu/src/enlace_usb.c. Lo que de verdad pasa por él lo medí en
 * la placa: 812 kB/s con Windows. Es el límite que fija la calidad del audio.
 */
#define CONSOLA_ENLACE_BYTES_S 812000

/*
 * Búfer circular de recepción del enlace: casi tres tramas de audio. Al ritmo del audio
 * (≈ 580 kB/s) tarda 28 ms en llenarse (REQ-06).
 */
#if defined(CONFIG_CONSOLA_ENLACE_RX_BYTES)
#define CONSOLA_ENLACE_RX_BYTES CONFIG_CONSOLA_ENLACE_RX_BYTES
#elif !defined(CONSOLA_ENLACE_RX_BYTES)
#define CONSOLA_ENLACE_RX_BYTES 16384
#endif

/* Periodo con el que la placa envía el CREDITO (límite acumulado, protocolo.md §7) al PC. */
#define CONSOLA_CREDITO_PERIODO_US CONSOLA_PERIODO_BLOQUE_US

/* ---- Ecualizador -------------------------------------------------------------- */

#define CONSOLA_NUM_BANDAS 5

/* Ganancia en centésimas de dB (la unidad del protocolo). */
#define CONSOLA_GANANCIA_MAX_CDB 1200 /* ±12 dB */
#define CONSOLA_GANANCIA_PASO_CDB 50  /* pasos de 0,5 dB */

/* Q en milésimas (la unidad del protocolo). */
#define CONSOLA_Q_SHELF_MIL 707 /* 0,707 fija en los shelf */
#define CONSOLA_Q_MIN_MIL 500   /* 0,5 */
#define CONSOLA_Q_MAX_MIL 4000  /* 4 */
#define CONSOLA_Q_PICO_DEF_MIL 1000 /* 1,0: no lo fija el diseño; valor neutro del rango */

/*
 * Volumen: 0 % es silencio exacto (ganancia 0); de 1 % a 100 % se lleva en línea
 * recta en dB de −60 dB a 0 dB.
 */
#define CONSOLA_VOLUMEN_MIN_CDB (-6000)
#define CONSOLA_VOLUMEN_MAX_PCT 100
/* Volumen al arrancar, antes de que el PC envíe el suyo (no lo fija el diseño). */
#define CONSOLA_VOLUMEN_DEF_PCT 50

/* Presets (diseno.md §6): de fábrica (Plano, Voz, Graves+, Brillante), numerados
 * 0..3, y del usuario, numerados a continuación (4..7). Solo los del usuario se guardan. */
#define CONSOLA_PRESETS_FABRICA 4
#define CONSOLA_PRESETS_USUARIO 4

/* ---- Procesamiento del audio (APPCPU) --------------------------------------------- */


/*
 * Rampa de silencio cuando el búfer se vacía (y de vuelta al sonido cuando vuelve el
 * audio): 104 muestras, la misma duración que la rampa de silencio del PCM5102A
 * (datasheet, §9.3.3), ≈ 1,1 ms a 96 kHz.
 */
#define CONSOLA_RAMPA_SILENCIO_MUESTRAS 104

/*
 * Preamplificación automática (la calcula el PROCPU con cada cambio): se evalúa la
 * ganancia de la cadena en CONSOLA_PREAMP_PUNTOS frecuencias espaciadas en escala
 * logarítmica desde CONSOLA_PREAMP_F_MIN_HZ hasta Nyquist (incluido), más la f0 de cada
 * banda; los CONSOLA_PREAMP_REFINAR mayores máximos locales se refinan con
 * CONSOLA_PREAMP_ITERACIONES pasos de sección áurea (la rejilla sola perdía hasta
 * 3,9 dB en un pico de Q = 4 cerca de 16 kHz). Se atenúa lo necesario para que ningún
 * tramo de la cadena pase de 0 dB, más un margen fijo de 3 dB.
 *
 * El margen se aplica SIEMPRE, también con el ecualizador plano o en bypass (antes la
 * identidad pasaba sin margen). Razones:
 *  - las grabaciones comerciales llegan a 0 dBFS y el ecualizador cambia la fase: con
 *    un realce o un corte el pico de la señal sube por encima de la entrada aunque la
 *    respuesta en régimen no pase de 0 dB (encendidos de golpe: hasta +0,67 dB);
 *  - al mover una perilla la preamplificación cambia con una rampa; mientras baja, el
 *    filtro nuevo ya suena (sobrepaso de la nueva ganancia durante la bajada);
 *  - con el margen igual para todo, pasar de plano a no plano (o tocar bypass) ya no
 *    cambia el nivel de golpe: antes saltaba 0,5 dB y se oía como un pequeño corte;
 *  - a volumen máximo la salida queda en −3 dBFS (≈ 1,5 Vrms del PCM5102A en vez de
 *    2,1 Vrms), lo que ya no satura la entrada de la mayoría de los amplificadores.
 * En 32 bits de salida, 3 dB no cuestan resolución: la entrada es de 24 bits.
 */
#define CONSOLA_PREAMP_PUNTOS 128
#define CONSOLA_PREAMP_F_MIN_HZ 10
#define CONSOLA_PREAMP_REFINAR 5
#define CONSOLA_PREAMP_ITERACIONES 20
#ifndef CONSOLA_PREAMP_MARGEN_CDB
#define CONSOLA_PREAMP_MARGEN_CDB 300 /* 3 dB */
#endif

/*
 * Rampa de la preamplificación cuando BAJA (se realza una banda), en muestras.
 *
 * Antes era 1: los coeficientes nuevos entraban de golpe al empezar el bloque y la
 * preamplificación tenía que bajar en esa misma muestra para no recortar (en placa,
 * con 32 muestras todavía hubo 6 recortes). Pero un escalón de ganancia y de filtro
 * cada 10 ms mientras se arrastra una perilla se oye como un potenciómetro sucio: las
 * bandas laterales a 100 Hz quedaban en −38 dBc con un tono.
 *
 * Ahora dsp_procesar_bloque interpola los coeficientes a lo largo del bloque, así que
 * el realce también crece poco a poco y la preamplificación puede bajar en todo el
 * bloque, a la par. Con un tono a escala completa y saltos de −12 a +12 dB de golpe no
 * hubo recortes (el margen de 3 dB cubre la diferencia entre las dos rampas), y las
 * bandas laterales bajaron a −57 dBc o menos.
 */
#define CONSOLA_RAMPA_BAJADA_MUESTRAS CONSOLA_MUESTRAS_POR_BLOQUE

enum consola_tipo_banda {
	CONSOLA_BANDA_SHELF_BAJO = 0,
	CONSOLA_BANDA_PICO = 1,
	CONSOLA_BANDA_SHELF_ALTO = 2,
};

/* Límites y valores por omisión de una banda (diseno.md §6). */
struct consola_banda_def {
	const char *nombre;
	enum consola_tipo_banda tipo;
	uint32_t f0_def_hz;
	uint32_t f0_min_hz;
	uint32_t f0_max_hz;
	uint16_t q_def_mil;
	uint16_t q_min_mil;
	uint16_t q_max_mil;
};

/*
 * Tabla de bandas, de graves a agudos. Se define una sola vez (consola_config.c) y
 * allí una comprobación en compilación exige que tenga CONSOLA_NUM_BANDAS filas.
 */
#define CONSOLA_BANDAS_INIT                                                                \
	{                                                                                  \
		{"Graves", CONSOLA_BANDA_SHELF_BAJO, 80, 20, 500,                            \
		 CONSOLA_Q_SHELF_MIL, CONSOLA_Q_SHELF_MIL, CONSOLA_Q_SHELF_MIL},             \
		{"Medios-graves", CONSOLA_BANDA_PICO, 250, 50, 2000,                         \
		 CONSOLA_Q_PICO_DEF_MIL, CONSOLA_Q_MIN_MIL, CONSOLA_Q_MAX_MIL},              \
		{"Medios", CONSOLA_BANDA_PICO, 1000, 200, 8000,                              \
		 CONSOLA_Q_PICO_DEF_MIL, CONSOLA_Q_MIN_MIL, CONSOLA_Q_MAX_MIL},              \
		{"Medios-agudos", CONSOLA_BANDA_PICO, 4000, 1000, 16000,                     \
		 CONSOLA_Q_PICO_DEF_MIL, CONSOLA_Q_MIN_MIL, CONSOLA_Q_MAX_MIL},              \
		{"Agudos", CONSOLA_BANDA_SHELF_ALTO, 10000, 2000, 20000,                     \
		 CONSOLA_Q_SHELF_MIL, CONSOLA_Q_SHELF_MIL, CONSOLA_Q_SHELF_MIL},             \
	}

extern const struct consola_banda_def consola_bandas[CONSOLA_NUM_BANDAS];

/* ---- Ruta dura ----------------------------------------------------------------- */

/*
 * Atributo de las funciones de la ruta dura del APPCPU (dsp_procesar_bloque, lectura
 * del búfer). Vacío en el PC; el firmware del APPCPU lo define (CONFIG_APP_HARD_PATH_IRAM) para
 * ponerlas en IRAM (`__attribute__((section(".iram1.consola")))`), sin que la
 * biblioteca dependa de Zephyr.
 */
#ifndef CONSOLA_RUTA_DURA
#define CONSOLA_RUTA_DURA
#endif

/*
 * Ayudantes de la ruta dura que deben expandirse siempre: una copia suelta de una
 * función `static inline` quedaría en la flash aunque quien la llama esté en IRAM.
 */
#if defined(__GNUC__)
#define CONSOLA_EN_LINEA inline __attribute__((always_inline))
#else
#define CONSOLA_EN_LINEA inline
#endif

/* ---- Comprobaciones en compilación --------------------------------------------- */

_Static_assert(CONSOLA_FS_HZ > 0, "frecuencia de muestreo inválida");
_Static_assert(CONSOLA_MUESTRAS_POR_BLOQUE > 0, "bloque vacío");
_Static_assert(CONSOLA_CANALES >= 1, "sin canales");
_Static_assert(CONSOLA_BUFER_BLOQUES >= 2, "el búfer necesita al menos dos bloques");
/* Los contadores del búfer circular son de 32 bits; la capacidad debe caber holgada. */
_Static_assert(CONSOLA_BUFER_BLOQUES <= 0x7FFFFFFF, "búfer demasiado grande");
/* Un bloque debe caber entero en el búfer de recepción, con margen para la trama. */
_Static_assert(CONSOLA_BYTES_POR_BLOQUE < CONSOLA_ENLACE_RX_BYTES,
	       "un bloque de audio no cabe en el búfer de recepción");
/* El audio no puede pasar del 80 % de lo que el USB transporta: el resto es para el
 * marco de las tramas y para recuperar el búfer tras una pausa del PC. */
_Static_assert((uint64_t)CONSOLA_BYTES_POR_BLOQUE * CONSOLA_FS_HZ * 10u <=
		       (uint64_t)CONSOLA_ENLACE_BYTES_S * CONSOLA_MUESTRAS_POR_BLOQUE * 8u,
	       "el USB no alcanza para el audio con esta configuración");
_Static_assert(CONSOLA_RAMPA_BAJADA_MUESTRAS >= 1 &&
		       CONSOLA_RAMPA_BAJADA_MUESTRAS <= CONSOLA_MUESTRAS_POR_BLOQUE,
	       "la rampa de bajada debe caber en un bloque");
_Static_assert(CONSOLA_GANANCIA_MAX_CDB % CONSOLA_GANANCIA_PASO_CDB == 0,
	       "el paso de ganancia debe dividir el rango");

#endif /* CONSOLA_CONFIG_H_ */
