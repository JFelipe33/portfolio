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
