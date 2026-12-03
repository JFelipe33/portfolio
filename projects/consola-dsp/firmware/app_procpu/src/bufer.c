/*
 * bufer: dueño de la memoria compartida del lado del PROCPU.
 *
 * La inicia en PRE_KERNEL_1, antes de que el PROCPU arranque al APPCPU (POST_KERNEL,
 * esp_appcpu_init): cuando el APPCPU corre, la región ya es válida y `firma` está
 * escrita. La memoria no se borra en un reinicio en caliente, por eso la firma se
 * escribe al final y se borra lo primero.
 *
 * El AUDIO lo escribe en el búfer circular el despacho (lib/protocolo/despacho.c),
 * llamado desde enlace_rx, que es el único productor: así los bloques escritos, la
 * última seq y la sesión salen del mismo hilo y el CREDITO es coherente.
 *
 * El banco 0 arranca plano y con volumen 0 (secuencia 1): hasta que coef calcula el
 * primero, el APPCPU entrega silencio, el estado seguro.
 */

#include <stdatomic.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/drivers/ipm.h>
#include <zephyr/init.h>

#include "compartida.h"
#include "modulos.h"

static const struct device *const ipm = DEVICE_DT_GET(DT_NODELABEL(ipm0));

/*
 * Banco plano y mudo, válido desde el arranque: cada banda es la identidad exacta
 * (1, 0, 0, 0, 0), sin preamplificación y con volumen 0 (estado seguro) hasta que coef
 * publique el primer banco calculado. No usa eq_coef (double) porque PRE_KERNEL_1 corre
 * sobre la pila de interrupciones. Secuencia 1: el APPCPU trata un banco con
 * secuencia 0 como no iniciado (S5).
 */
static void banco_plano(struct dsp_banco *b)
{
	for (unsigned int i = 0; i < CONSOLA_NUM_BANDAS; i++) {
		for (unsigned int k = 0; k < DSP_NUM_COEF; k++) {
			b->coef[i][k] = 0;
		}
#if CONSOLA_DSP_FLOAT
		b->coef[i][DSP_B0] = 1.0f;
#else
		b->coef[i][DSP_B0] = DSP_Q30_UNO;
#endif
		b->desplaz[i] = 0;
	}
#if CONSOLA_DSP_FLOAT
	b->preamp = 1.0f;
#else
	b->preamp = DSP_Q31_UNO;
#endif
	b->volumen = 0;
	b->secuencia = 1u;
}

static int bufer_iniciar(void)
{
	struct consola_compartida *shm = consola_shm();

	__atomic_store_n(&shm->firma, 0u, __ATOMIC_RELEASE);
	memset(shm, 0, sizeof(*shm));
	(void)consola_rb_iniciar(&shm->rb, shm->datos, CONSOLA_BUFER_BLOQUES,
				 CONSOLA_BYTES_POR_BLOQUE);
	banco_plano(&shm->banco[0]);
	/* Activo y visto = 0: el primer banco de coef irá al 1 (ni activo ni visto). */
	atomic_store_explicit(&shm->banco_activo, 0u, memory_order_relaxed);
	atomic_store_explicit(&shm->banco_visto, 0u, memory_order_relaxed);
	atomic_store_explicit(&shm->bandas_activas, CONSOLA_NUM_BANDAS, memory_order_relaxed);
	shm->version = CONSOLA_SHM_VERSION;
	shm->tamano = sizeof(*shm);
	shm->dsp_float = CONSOLA_DSP_FLOAT;
	/* Todo lo anterior queda visible antes que la firma. */
	__atomic_store_n(&shm->firma, CONSOLA_SHM_FIRMA, __ATOMIC_RELEASE);
	return 0;
}
SYS_INIT(bufer_iniciar, PRE_KERNEL_1, 0);

void appcpu_avisar(enum consola_ipm_id id, uint32_t valor)
{
	/* wait = 1: espera solo a que el otro núcleo suelte el espacio (una copia de 4 B). */
	(void)ipm_send(ipm, 1, id, &valor, sizeof(valor));
}
