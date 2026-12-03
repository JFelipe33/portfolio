/*
 * Consola DSP, imagen del APPCPU: la ruta dura y nada más (diseno.md §2 y §7).
 *
 *   audio      prioridad 2, cada bloque del I2S        audio.c
 *   ISR IPM    interrupción, aviso del PROCPU         seguridad.c
 *   watchdog   primera etapa (interrupción)           seguridad.c
 *
 * La memoria compartida la inicia el PROCPU antes de arrancar este núcleo; aquí solo se
 * comprueba (consola_shm_valida). Sin consola: el estado se ve desde la del PROCPU.
 * Con CONFIG_APP_HARD_PATH_IRAM (prj.conf), todo lo marcado CONSOLA_RUTA_DURA corre desde IRAM.
 */

#include <zephyr/init.h>
#include <zephyr/kernel.h>

#include "appcpu.h"
#include "gdma_reparto.h"

/*
 * Justo después del driver DMA (PRE_KERNEL_1, CONFIG_DMA_INIT_PRIORITY): desde ahí la
 * ISR de este núcleo podría borrar el estado del canal ajeno (gdma_reparto.h).
 */
BUILD_ASSERT(CONFIG_DMA_INIT_PRIORITY < 41, "gdma_reparto debe correr después del DMA");
static int gdma_reparto(void)
{
	/* El canal 0 del GDMA es de la UART del PROCPU: sus interrupciones no se atienden aquí. */
	gdma_soltar_canal(GDMA_CANAL_PROCPU);
	return 0;
}
SYS_INIT(gdma_reparto, PRE_KERNEL_1, 41);

/* Antes de que arranquen los hilos (APPLICATION corre antes que los K_THREAD_DEFINE). */
static int appcpu_iniciar(void)
{
	pines_iniciar();
	(void)seguridad_iniciar();
	return 0;
}
SYS_INIT(appcpu_iniciar, APPLICATION, 0);

int main(void)
{
	return 0;
}
