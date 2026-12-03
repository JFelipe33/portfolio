/*
 * Memoria compartida entre el PROCPU y el APPCPU (diseno.md §7).
 *
 * Vive en una región de SRAM interna reservada en el devicetree de las dos imágenes
 * con la misma dirección (boards/consola_shm.dtsi, nodo `consola_shm`). Ninguna de
 * las dos imágenes la enlaza: se usa por su dirección, y common/compartida.ld
 * comprueba al enlazar que los datos de cada imagen no la pisan.
 *
 * Reglas (no hay mutex entre núcleos):
 *   - cada campo tiene un solo escritor, anotado al lado;
 *   - los campos que el otro núcleo lee mientras cambian son atómicos de 32 bits y se
 *     publican con release / se leen con acquire (en Xtensa, `memw`);
 *   - el PROCPU inicia la región en PRE_KERNEL_1, antes de arrancar al APPCPU
 *     (esp_appcpu_init corre en POST_KERNEL), y escribe `firma` al final. El APPCPU
 *     comprueba `firma`, `version`, `tamano` y `dsp_float` antes de usarla.
 */

#ifndef CONSOLA_COMPARTIDA_H_
#define CONSOLA_COMPARTIDA_H_

#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

#include <zephyr/devicetree.h>
#include <zephyr/toolchain.h>

#include "config/consola_config.h"
#include "dsp/bancos.h"
#include "dsp/ciclo.h"
#include "dsp/dsp.h"
#include "ringbuf/ringbuf.h"

#define CONSOLA_SHM_FIRMA 0x434F4E53u /* "CONS" */
#define CONSOLA_SHM_VERSION 5u /* 3: tres bancos; 4: diagnóstico de arranque; 5: PCM de 24 bits */

/*
 * Tres bancos: coef escribe siempre uno que no es ni el activo ni el último que el
 * APPCPU dijo usar (`banco_visto`); con tres, ese banco siempre existe y coef no
 * espera al APPCPU (REQ-02). El APPCPU publica el índice que va a usar y vuelve a
 * leer `banco_activo`: si cambió entre medias, repite. Las dos mitades están en
 * lib/dsp/bancos.h (bancos_tomar, bancos_libre, bancos_publicar), probadas con hilos
 * paralelos y ThreadSanitizer en tests/dsp/casos_bancos.c.
 *
 * Es un patrón de Dekker: coef escribe `banco_activo` y luego lee `banco_visto`; el
 * APPCPU escribe `banco_visto` y luego lee `banco_activo`. Las cuatro operaciones son
 * seq_cst (memw en Xtensa), así que tienen un orden total y al menos una de las dos
 * lecturas ve la escritura del otro: o coef ve el índice que el APPCPU va a usar y
 * lo excluye, o el APPCPU ve el activo nuevo y repite. Con solo release/acquire
 * ambas lecturas podrían ver valores viejos y coef reescribiría el banco en uso. Así
 * nunca se escribe un banco que el APPCPU pueda estar leyendo (REQ-03).
 */
#define CONSOLA_BANCOS BANCOS_N

/* Estado del audio que publica el APPCPU. */
enum consola_audio_estado {
	CONSOLA_AUDIO_INICIO = 0,   /* aún no corre el hilo de audio */
	CONSOLA_AUDIO_ESPERANDO = 1, /* llenando hasta CONSOLA_ARRANQUE_BLOQUES */
	CONSOLA_AUDIO_SONANDO = 2,
};

BUILD_ASSERT((int)CONSOLA_AUDIO_INICIO == (int)CICLO_INICIO &&
		     (int)CONSOLA_AUDIO_ESPERANDO == (int)CICLO_ESPERANDO &&
		     (int)CONSOLA_AUDIO_SONANDO == (int)CICLO_SONANDO,
	     "enum consola_audio_estado y enum ciclo_estado deben coincidir");

struct consola_compartida {
	/* ---- Escribe el PROCPU al iniciar (antes de que arranque el APPCPU) ---- */
	uint32_t firma; /* CONSOLA_SHM_FIRMA, lo último que se escribe */
	uint32_t version;
	uint32_t tamano;    /* sizeof(struct consola_compartida) en la imagen del PROCPU */
	uint32_t dsp_float; /* CONSOLA_DSP_FLOAT: el banco cambia de forma */

	/* Índices y posiciones: productor PROCPU (enlace_rx), consumidor APPCPU (ringbuf.h). */
	struct consola_rb rb;

	/*
	 * ---- Escribe el PROCPU (hilo coef) ----
	 * Al iniciar, banco[0] es plano y mudo con secuencia 1 (bufer.c). El APPCPU solo
	 * usa un banco con secuencia >= 1; secuencia 0 = no iniciado.
	 */
	struct dsp_banco banco[CONSOLA_BANCOS]; /* ni el activo ni el visto; secuencia crece */
	_Atomic uint32_t banco_activo; /* 0..CONSOLA_BANCOS-1, después del banco (release) */

	/* ---- Escribe el PROCPU (enlace_rx) ---- */
	_Atomic uint32_t silencio; /* 1 = XSMT bajo y ganancia 0; se avisa por IPM en el acto */

	/* ---- Escribe el PROCPU (consola): órdenes de depuración ---- */
	_Atomic uint32_t generador;      /* 1 = tono interno en vez del búfer (generador.conf) */
	_Atomic uint32_t colgar;         /* 1 = el audio deja de alimentar el watchdog */
	_Atomic uint32_t bandas_activas; /* 0..DSP_BANDAS_MAX biquads por muestra */

	/* ---- Escribe el APPCPU (hilo audio) ---- */
	_Atomic uint32_t banco_visto;  /* índice del banco que usa el bloque en curso */
	_Atomic uint32_t bloques;      /* bloques entregados al I2S (lo vigila el supervisor) */
	_Atomic uint32_t vacios;       /* bloques sin audio estando en SONANDO */
	_Atomic uint32_t saturaciones; /* copia de dsp_estado.saturaciones */
	_Atomic uint32_t estado;       /* enum consola_audio_estado */
	_Atomic uint32_t c_max_us;     /* tiempo de cómputo máximo de un bloque */
	_Atomic uint32_t i2s_reinicios; /* el I2S se vació y se volvió a arrancar */
	_Atomic uint32_t i2s_fallas;    /* rearranques que fallaron */
	/* Arranque del hilo de audio (escribe el APPCPU): 0 sin empezar, 1 hilo vivo,
	 * 2 I2S sonando; negativo: dónde se detuvo (-1 región inválida, -2 I2S no listo,
	 * -3 i2s_configure, -4 bloques iniciales, -5 i2s_trigger). */
	_Atomic int32_t appcpu_arranque;
	_Atomic int32_t appcpu_error;   /* código de error de Zephyr del paso que falló */

	/* Muestras del búfer circular (PCM de 24 bits empaquetado, como en el enlace), las ranuras de `rb`. */
	uint8_t datos[CONSOLA_BUFER_BYTES] __aligned(4);
};

/* ---- Ubicación (devicetree) ---------------------------------------------------------- */

#define CONSOLA_SHM_NODO DT_NODELABEL(consola_shm)
#define CONSOLA_SHM_DIR DT_REG_ADDR(CONSOLA_SHM_NODO)
#define CONSOLA_SHM_TAM DT_REG_SIZE(CONSOLA_SHM_NODO)

BUILD_ASSERT(sizeof(struct consola_compartida) <= CONSOLA_SHM_TAM,
	     "la memoria compartida no cabe en el nodo consola_shm");
/* En SRAM interna (sram1), no en PSRAM: la PSRAM pasa por la caché que comparten los núcleos. */
BUILD_ASSERT(CONSOLA_SHM_DIR >= DT_REG_ADDR(DT_NODELABEL(sram1)) &&
		     CONSOLA_SHM_DIR + CONSOLA_SHM_TAM <=
			     DT_REG_ADDR(DT_NODELABEL(sram1)) + DT_REG_SIZE(DT_NODELABEL(sram1)),
	     "consola_shm debe estar en la SRAM interna");
/* Debajo de la zona de comunicación AMP (ipmmem0, shm0, registros IPM). */
BUILD_ASSERT(CONSOLA_SHM_DIR + CONSOLA_SHM_TAM <= DT_REG_ADDR(DT_NODELABEL(ipmmem0)),
	     "consola_shm pisa la memoria del IPM");
BUILD_ASSERT(CONSOLA_SHM_DIR % 4 == 0, "consola_shm debe estar alineada a 4");

static inline struct consola_compartida *consola_shm(void)
{
	return (struct consola_compartida *)CONSOLA_SHM_DIR;
}

/* ¿La región la inició un PROCPU con la misma forma que espera esta imagen? */
static inline bool consola_shm_valida(const struct consola_compartida *s)
{
	return __atomic_load_n(&s->firma, __ATOMIC_ACQUIRE) == CONSOLA_SHM_FIRMA &&
	       s->version == CONSOLA_SHM_VERSION && s->tamano == sizeof(*s) &&
	       s->dsp_float == CONSOLA_DSP_FLOAT;
}

#endif /* CONSOLA_COMPARTIDA_H_ */
