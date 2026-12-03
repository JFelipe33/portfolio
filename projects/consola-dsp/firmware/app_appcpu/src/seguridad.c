/*
 * seguridad: el estado seguro es el silencio (diseno.md §9).
 *
 *   SILENCIO del usuario: digital. enlace_rx marca `silencio` en la memoria compartida y
 *     avisa por IPM; el hilo de audio lo lee al empezar cada bloque y baja el volumen a 0
 *     con la rampa de ese bloque (dsp_estado.silenciar).
 *   ISR del IPM: el timbre del PROCPU (el dato ya está en la memoria compartida; el id
 *     de IPM se pisa, consola_ipm.h). Solo marca su pin de medición.
 *   Watchdog de hardware (wdt0, TIMG0): lo alimenta solo el hilo de audio, solo tras
 *     un bloque entregado a tiempo; nunca un temporizador. REQ-05: si deja de alimentarse,
 *     a los 30 ms el hardware reinicia el chip; en el reinicio el I2S deja de dar reloj
 *     y el PCM5102A, al perder BCK/LRCK, silencia su salida por sí mismo (datasheet
 *     SLAS859, detección de reloj detenido). Nada de eso depende del software colgado.
 */

#include <stdatomic.h>

#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/ipm.h>
#include <zephyr/drivers/watchdog.h>
#include <zephyr/kernel.h>

#include <hal/mwdt_ll.h>

#include "appcpu.h"
#include "compartida.h"
#include "consola_ipm.h"

static const struct device *const ipm = DEVICE_DT_GET(DT_NODELABEL(ipm0));
static const struct device *const wdt = DEVICE_DT_GET(DT_NODELABEL(wdt0));
static int wdt_canal = -1;

/* ---- Pines -------------------------------------------------------------------------- */

#define PIN_DT(nodo) GPIO_DT_SPEC_GET_OR(DT_NODELABEL(nodo), gpios, {0})
static const struct gpio_dt_spec pines[N_PINES] = {
	[PIN_AUDIO] = PIN_DT(instr_audio),
	[PIN_ISR] = PIN_DT(instr_isr),
	[PIN_VACIO] = PIN_DT(instr_vacio),
};
uint32_t pin_num[N_PINES];
bool pin_ok[N_PINES];

void pines_iniciar(void)
{
	for (unsigned int i = 0; i < N_PINES; i++) {
		if (pines[i].port != NULL &&
		    gpio_pin_configure_dt(&pines[i], GPIO_OUTPUT_INACTIVE) == 0) {
			pin_num[i] = pines[i].pin;
			pin_ok[i] = true;
		}
	}
}

/* ---- ISR del IPM ------------------------------------------------------------------ */

CONSOLA_RUTA_DURA static void ipm_rx(const struct device *dev, void *user_data, uint32_t id,
				     volatile void *data)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(user_data);
	ARG_UNUSED(id);
	ARG_UNUSED(data);

	/* Timbre: el dato (banco nuevo o SILENCIO) lo lee el audio al empezar el bloque. */
	pin_set(PIN_ISR, 1);
	pin_set(PIN_ISR, 0);
}

/* ---- Watchdog ----------------------------------------------------------------------- */

/*
 * Primera etapa (interrupción, a la mitad del plazo): el audio no alimentó a tiempo.
 * No hace nada: la garantía es la segunda etapa, el reinicio del chip por hardware.
 */
CONSOLA_RUTA_DURA static void wdt_mordida(const struct device *dev, int canal)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(canal);
}

int seguridad_iniciar(void)
{
	ipm_register_callback(ipm, ipm_rx, NULL);

	const struct wdt_timeout_cfg cfg = {
		.window = {.min = 0, .max = CONFIG_CONSOLA_WDT_MS},
		.callback = wdt_mordida,
		.flags = WDT_FLAG_RESET_SOC,
	};

	if (!device_is_ready(wdt)) {
		return -ENODEV;
	}
	wdt_canal = wdt_install_timeout(wdt, &cfg);
	return wdt_canal < 0 ? wdt_canal : 0;
}

int seguridad_wdt_arrancar(void)
{
	return wdt_canal < 0 ? -ENODEV : wdt_setup(wdt, WDT_OPT_PAUSE_HALTED_BY_DBG);
}

/*
 * Alimenta por registro (mwdt_ll, en línea): wdt_feed pasaría por wdt_esp32_feed, que
 * vive en la flash. Es lo mismo que hace el driver: quitar la protección, alimentar y
 * volver a protegerla. wdt0 es el MWDT de TIMG0 (overlay).
 */
CONSOLA_RUTA_DURA void seguridad_alimentar(void)
{
	if (wdt_canal >= 0) {
		mwdt_ll_write_protect_disable(&TIMERG0);
		mwdt_ll_feed(&TIMERG0);
		mwdt_ll_write_protect_enable(&TIMERG0);
	}
}

/* ---- Aviso de vacío al PROCPU, fuera de la ruta dura ------------------------------- */

/*
 * ipm_send (esp32_ipm_send) vive en la flash: el audio solo da un semáforo (núcleo, en
 * IRAM) y este hilo de baja prioridad envía el aviso que despierta al supervisor.
 */
static K_SEM_DEFINE(aviso_vacio, 0, 1);

CONSOLA_RUTA_DURA void seguridad_avisar_vacio(void)
{
	k_sem_give(&aviso_vacio);
}

static void avisos(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	while (1) {
		(void)k_sem_take(&aviso_vacio, K_FOREVER);
		const uint32_t v = atomic_load_explicit(&consola_shm()->vacios, memory_order_acquire);

		(void)ipm_send(ipm, 1, CONSOLA_IPM_ALARMA, &v, sizeof(v));
	}
}
K_THREAD_DEFINE(avisos_tid, 1024, avisos, NULL, NULL, NULL, CONFIG_CONSOLA_PRIO_AVISOS, 0, 0);
