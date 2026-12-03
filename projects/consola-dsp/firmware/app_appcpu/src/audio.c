/*
 * audio (hilo, prioridad 2): la ruta dura, un bloque de 441 tramas cada 10 ms.
 *
 * Lo despierta el I2S: hay CONFIG_CONSOLA_I2S_BLOQUES bloques de salida en circulación
 * y k_mem_slab_alloc espera a que el DMA termine de enviar uno. Por bloque:
 *   1. toma el índice del banco activo UNA vez, lo publica en `banco_visto` y comprueba
 *      que el activo no cambió entre medias (si cambió, repite; ver compartida.h); un
 *      banco con secuencia 0 no está iniciado y se usa uno mudo (REQ-03);
 *   2. decide con lib/dsp/ciclo.c: arranque con medio búfer, bloque del búfer o vacío
 *      (rampa a silencio, `vacios`, aviso IPM al supervisor);
 *   3. procesa directo desde la ranura del búfer compartido, sin copiarla, con
 *      `bandas_activas` biquads, o el tono interno de prueba si `generador`;
 *   4. entrega el bloque al I2S; si fue a tiempo es sano: XSMT según ciclo_xsmt y
 *      alimenta el watchdog;
 *   5. publica `bloques`, `estado`, `saturaciones` y el tiempo de cálculo máximo.
 * Con `colgar` (consola de depuración) deja de alimentar el watchdog y se detiene.
 */

#include <stdatomic.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/drivers/i2s.h>
#include <zephyr/kernel.h>

#include "appcpu.h"
#include "compartida.h"
#include "consola_ipm.h"
#include "dsp/ciclo.h"
#include "dsp/dsp.h"
#include "dsp/generador.h"

#if CONSOLA_DSP_FLOAT
#include <xtensa/config/tie.h>
#endif

#define N_MUESTRAS (CONSOLA_MUESTRAS_POR_BLOQUE * CONSOLA_CANALES)
/* 32 bits por muestra en el bus: BCK = 2 × 32 × fs. */
#define I2S_PALABRA_BITS 32
#define I2S_BLOQUE_BYTES (N_MUESTRAS * sizeof(int32_t))
/* Ningún bloque debería tardar más que los que hay en circulación. */
#define I2S_ESPERA_MS                                                                      \
	((CONFIG_CONSOLA_I2S_BLOQUES * CONSOLA_PERIODO_BLOQUE_US + 999u) / 1000u)

static const struct device *const i2s = DEVICE_DT_GET(DT_NODELABEL(i2s0));

K_MEM_SLAB_DEFINE_STATIC(i2s_bloques, I2S_BLOQUE_BYTES, CONFIG_CONSOLA_I2S_BLOQUES, 4);

/* Estado del audio: en la DRAM interna del APPCPU, no se comparte. */
static struct dsp_estado st;
static struct ciclo ciclo;
static struct dsp_banco banco_mudo; /* ceros: coeficientes y volumen 0; en RAM, no en flash */
#ifdef CONFIG_CONSOLA_GENERADOR
static struct gen_tono tono;
static uint8_t tono_bloque[N_MUESTRAS * CONSOLA_BYTES_POR_MUESTRA];
#endif

static int i2s_arrancar(void)
{
	/* Bloques en silencio delante: el primero calculado sale tras ellos. */
	for (int i = 0; i < CONFIG_CONSOLA_I2S_BLOQUES - 1; i++) {
		void *b;

		if (k_mem_slab_alloc(&i2s_bloques, &b, K_NO_WAIT) != 0) {
			return -ENOMEM;
		}
		memset(b, 0, I2S_BLOQUE_BYTES);
		if (i2s_write(i2s, b, I2S_BLOQUE_BYTES) != 0) {
			k_mem_slab_free(&i2s_bloques, b);
			return -EIO;
		}
	}
	return i2s_trigger(i2s, I2S_DIR_TX, I2S_TRIGGER_START);
}

static int i2s_iniciar(void)
{
	const struct i2s_config cfg = {
		.word_size = I2S_PALABRA_BITS,
		.channels = CONSOLA_CANALES,
		.format = I2S_FMT_DATA_FORMAT_I2S,
		.options = I2S_OPT_BIT_CLK_CONTROLLER | I2S_OPT_FRAME_CLK_CONTROLLER,
		.frame_clk_freq = CONSOLA_FS_HZ,
		.mem_slab = &i2s_bloques,
		.block_size = I2S_BLOQUE_BYTES,
		.timeout = I2S_ESPERA_MS,
	};

	struct consola_compartida *shm = consola_shm();
	int rc;

	if (!device_is_ready(i2s)) {
		/* -2 con error: 1 el GDMA no está listo, 2 el reloj no está listo, 0 ambos listos. */
		atomic_store(&shm->appcpu_error,
			     !device_is_ready(DEVICE_DT_GET(DT_NODELABEL(dma)))     ? 1
			     : !device_is_ready(DEVICE_DT_GET(DT_NODELABEL(clock))) ? 2
									       : 0);
		atomic_store(&shm->appcpu_arranque, -2);
		return -ENODEV;
	}
	rc = i2s_configure(i2s, I2S_DIR_TX, &cfg);
	if (rc != 0) {
		atomic_store(&shm->appcpu_error, rc);
		atomic_store(&shm->appcpu_arranque, -3);
		return rc;
	}
	rc = i2s_arrancar();
	if (rc != 0) {
		atomic_store(&shm->appcpu_error, rc);
		atomic_store(&shm->appcpu_arranque, (rc == -ENOMEM || rc == -EIO) ? -4 : -5);
	}
	return rc;
}

/*
 * Tras un error del I2S (cola vacía, DMA detenido): vaciar y volver a empezar. Cuenta
 * cada intento y cada falla en la memoria compartida (la consola los muestra).
 */
static void i2s_rearrancar(struct consola_compartida *shm)
{
	(void)i2s_trigger(i2s, I2S_DIR_TX, I2S_TRIGGER_DROP);
	(void)i2s_trigger(i2s, I2S_DIR_TX, I2S_TRIGGER_PREPARE);
	const int rc = i2s_arrancar();

	atomic_fetch_add_explicit(&shm->i2s_reinicios, 1u, memory_order_relaxed);
	if (rc != 0) {
		atomic_fetch_add_explicit(&shm->i2s_fallas, 1u, memory_order_relaxed);
	}
}

/* Pasos 1 a 3 del bloque. */
CONSOLA_RUTA_DURA static void calcular(struct consola_compartida *shm, int32_t *salida)
{
	/* Mitad lectora del Dekker de lib/dsp/bancos.h (probado con hilos en el PC). */
	const uint32_t idx = bancos_tomar(&shm->banco_activo, &shm->banco_visto);
	const struct dsp_banco *banco = (idx < CONSOLA_BANCOS) ? &shm->banco[idx] : &banco_mudo;

	if (banco->secuencia == 0u) {
		banco = &banco_mudo;
	}

	bool generador = false;
#ifdef CONFIG_CONSOLA_GENERADOR
	generador = atomic_load_explicit(&shm->generador, memory_order_relaxed) != 0u;
#endif
	const struct ciclo_paso paso =
		ciclo_bloque(&ciclo, consola_rb_ocupados(&shm->rb), generador);
	const uint8_t *entrada = NULL;

	if (paso.vacio) {
		atomic_store_explicit(&shm->vacios, ciclo.vacios, memory_order_release);
		seguridad_avisar_vacio(); /* el IPM sale desde otro hilo: ipm_send está en flash */
	}
#ifdef CONFIG_CONSOLA_GENERADOR
	if (generador) {
		gen_tono_bloque24(&tono, tono_bloque, CONSOLA_MUESTRAS_POR_BLOQUE, CONSOLA_CANALES);
		entrada = tono_bloque;
	}
#endif
	if (paso.consumir) {
		entrada = consola_rb_mirar(&shm->rb); /* sin copia: la ranura compartida */
	}
	dsp_procesar_bloque_n(&st, banco, entrada, salida,
			      atomic_load_explicit(&shm->bandas_activas, memory_order_relaxed));
	if (paso.consumir && entrada != NULL) {
		(void)consola_rb_liberar(&shm->rb);
	}
}

CONSOLA_RUTA_DURA static void audio(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	struct consola_compartida *shm = consola_shm();
	uint32_t bloques = 0;
	uint32_t c_max_us = 0;

	/* Región de otra versión o I2S que no arranca: quedarse en silencio (XSMT abajo). */
	if (!consola_shm_valida(shm)) {
		atomic_store(&shm->appcpu_arranque, -1);
		k_sleep(K_FOREVER);
	}
	atomic_store(&shm->appcpu_arranque, 1);
#if CONSOLA_DSP_FLOAT
	/* Habilita el coprocesador FPU (CP0) en este núcleo; sin esto, la primera
	 * instrucción de punto flotante es una excepción.
	 */
	uint32_t cp;

	__asm__ volatile("rsr.cpenable %0" : "=r"(cp));
	cp |= BIT(XCHAL_CP_ID_FPU);
	__asm__ volatile("wsr.cpenable %0; rsync" ::"r"(cp));
#endif
	dsp_iniciar(&st);
	ciclo_iniciar(&ciclo);
#ifdef CONFIG_CONSOLA_GENERADOR
	(void)gen_tono_iniciar(&tono, GEN_TONO_HZ, CONSOLA_FS_HZ, GEN_AMPLITUD_6DBFS);
#endif
	if (i2s_iniciar() != 0) {
		k_sleep(K_FOREVER);
	}
	atomic_store(&shm->appcpu_arranque, 2);
	atomic_store_explicit(&shm->estado, ciclo.estado, memory_order_release);
	(void)seguridad_wdt_arrancar();

	while (1) {
		void *bloque;

		if (k_mem_slab_alloc(&i2s_bloques, &bloque, K_MSEC(I2S_ESPERA_MS)) != 0) {
			/* El I2S no devolvió un bloque a tiempo: no sano, sin alimentar. */
			seguridad_xsmt(ciclo_xsmt(&ciclo, false, true, CONFIG_CONSOLA_XSMT_BLOQUES_SANOS));
			i2s_rearrancar(shm);
			continue;
		}
		const uint32_t t0 = k_cycle_get_32();

		calcular(shm, bloque);

		const uint32_t us = k_cyc_to_us_floor32(k_cycle_get_32() - t0);
		const bool sano = i2s_write(i2s, bloque, I2S_BLOQUE_BYTES) == 0;

		if (!sano) {
			k_mem_slab_free(&i2s_bloques, bloque);
		}
		const bool silencio =
			atomic_load_explicit(&shm->silencio, memory_order_acquire) != 0u;

		seguridad_xsmt(ciclo_xsmt(&ciclo, sano, silencio, CONFIG_CONSOLA_XSMT_BLOQUES_SANOS));
		if (sano) {
			seguridad_alimentar();
		}
		c_max_us = MAX(c_max_us, us);
		atomic_store_explicit(&shm->c_max_us, c_max_us, memory_order_relaxed);
		atomic_store_explicit(&shm->saturaciones, st.saturaciones, memory_order_relaxed);
		atomic_store_explicit(&shm->estado, ciclo.estado, memory_order_relaxed);
		atomic_store_explicit(&shm->bloques, ++bloques, memory_order_release);

		if (!sano) {
			i2s_rearrancar(shm);
		}
		if (atomic_load_explicit(&shm->colgar, memory_order_relaxed) != 0u) {
			/* Sin alimentar, el watchdog baja XSMT a los 15 ms y reinicia a los 30. */
			while (1) {
				k_sleep(K_FOREVER);
			}
		}
	}
}
K_THREAD_DEFINE(audio_tid, 2048, audio, NULL, NULL, NULL, CONFIG_CONSOLA_PRIO_AUDIO, 0, 0);
