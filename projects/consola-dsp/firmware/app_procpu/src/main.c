/*
 * Consola DSP, imagen del PROCPU: todo lo que puede esperar. El audio corre solo en el
 * APPCPU (../app_appcpu) y se comunica por la memoria compartida y avisos IPM.
 *
 * Hilos (diseno.md §7; número menor = más prioridad), cada uno en su módulo:
 *   enlace_rx  2  cada buffer DMA         enlace.c
 *   coef       4  cada cambio             coef.c
 *   enlace_tx  5  cada 10 ms              enlace_tx.c
 *   supervisor 6  cada 50 ms              supervisor.c
 *   presets_wq 7  al guardar un preset    presets.c
 *   consola    9  cada 5 ms (duerme)      consola.c
 * Todos se bloquean o duermen. main solo conecta el IPM de entrada y saluda.
 */

#include <zephyr/device.h>
#include <zephyr/init.h>
#include <zephyr/drivers/ipm.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>

#include "compartida.h"
#include "consola_ipm.h"
#include "gdma_reparto.h"
#include "modulos.h"

static const struct device *const ipm = DEVICE_DT_GET(DT_NODELABEL(ipm0));

/* En interrupción: el aviso del APPCPU solo despierta al supervisor, que lee los contadores. */
static void ipm_rx(const struct device *dev, void *user_data, uint32_t id, volatile void *data)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(user_data);
	ARG_UNUSED(data);
	if (id == CONSOLA_IPM_ALARMA) {
		supervisor_despertar();
	}
}

/*
 * Justo después del driver DMA (PRE_KERNEL_1, CONFIG_DMA_INIT_PRIORITY): desde ahí la
 * ISR de este núcleo podría borrar el estado del canal ajeno (gdma_reparto.h).
 */
BUILD_ASSERT(CONFIG_DMA_INIT_PRIORITY < 41, "gdma_reparto debe correr después del DMA");
static int gdma_reparto(void)
{
	/* El canal del I2S es del APPCPU: sus interrupciones no se atienden aquí. */
	gdma_soltar_canal(GDMA_CANAL_APPCPU);
	return 0;
}
SYS_INIT(gdma_reparto, PRE_KERNEL_1, 41);

int main(void)
{
	ipm_register_callback(ipm, ipm_rx, NULL);
	printk("Consola DSP, PROCPU (%s): enlace a %d baudios, búfer de %d bloques en %p\n",
	       CONFIG_BOARD, CONSOLA_UART_BAUDIOS, CONSOLA_BUFER_BLOQUES, (void *)consola_shm());
	printk("escriba 'ayuda'\n");
	return 0;
}
