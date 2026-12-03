/*
 * consola (hilo, prioridad 9): comandos de depuración por el USB Serial/JTAG.
 *
 * Como la consola de firmware/kernel del curso: lee lo que haya sin bloquear y duerme
 * 5 ms entre lecturas. La UART0 es del enlace binario; esta consola no la toca.
 *
 *   estado           contadores de todos los módulos y de la memoria compartida
 *   generador on|off tono interno de 1 kHz en el APPCPU (conf/generador.conf)
 *   colgar           el audio deja de alimentar el watchdog (prueba del watchdog)
 *   bandas N         biquads por bloque, 0..20 (más de 5 son la identidad)
 *   hilos            pilas y uso de CPU de cada hilo
 *
 * Las órdenes al APPCPU se escriben en la memoria compartida (un solo escritor: este
 * hilo) y se avisan por IPM.
 */

#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/printk.h>
#ifdef CONFIG_THREAD_ANALYZER
#include <zephyr/debug/thread_analyzer.h>
#endif

#include "compartida.h"
#include "modulos.h"

#define LINEA_MAX 32

static const struct device *const consola_uart = DEVICE_DT_GET(DT_CHOSEN(zephyr_console));

/* ---- Comandos ------------------------------------------------------------------------ */

static void orden_appcpu(_Atomic uint32_t *campo, uint32_t valor)
{
	atomic_store_explicit(campo, valor, memory_order_release);
	appcpu_avisar(CONSOLA_IPM_DEPURACION, valor);
}

static void mostrar_estado(void)
{
	struct consola_compartida *shm = consola_shm();
	struct enlace_info e;
	struct tx_info t;
	struct coef_info c;
	struct supervisor_info s;
	const uint32_t activo = atomic_load(&shm->banco_activo);

	enlace_info(&e);
	tx_info(&t);
	coef_info(&c);
	supervisor_info(&s);

	printk("audio: estado=%u bloques=%u vacios=%u saturaciones=%u c_max=%u us "
	       "i2s_reinicios=%u i2s_fallas=%u\n",
	       atomic_load(&shm->estado), atomic_load(&shm->bloques), atomic_load(&shm->vacios),
	       atomic_load(&shm->saturaciones), atomic_load(&shm->c_max_us),
	       atomic_load(&shm->i2s_reinicios), atomic_load(&shm->i2s_fallas));
	printk("appcpu: arranque=%d error=%d\n", (int)atomic_load(&shm->appcpu_arranque),
	       (int)atomic_load(&shm->appcpu_error));
	printk("bufer: ocupados=%u/%u escritos=%u leidos=%u silencio=%u\n",
	       consola_rb_ocupados(&shm->rb), CONSOLA_BUFER_BLOQUES,
	       consola_rb_total_escritos(&shm->rb), consola_rb_total_leidos(&shm->rb),
	       atomic_load(&shm->silencio));
	printk("enlace: bytes=%u tramas=%u audio=%u lleno=%u rechazadas=%u crc=%u cobs=%u "
	       "longitud=%u sobrecargas=%u perdidos=%u reinicios=%u fallas_activar=%u\n",
	       e.rx_bytes, e.tramas, e.despacho.audio_aceptado, e.despacho.audio_lleno,
	       e.despacho.rechazadas, e.errores.crc, e.errores.cobs, e.errores.longitud,
	       e.rx_sobrecargas, e.rx_perdidos, e.rx_reinicios, e.rx_fallas_activar);
	printk("tx: tramas=%u creditos=%u descartadas=%u vencidas=%u\n", t.tramas, t.creditos,
	       t.descartadas, t.vencidas);
	printk("coef: cambios=%u bancos=%u fallas=%u activo=%u sec=%u visto=%u "
	       "us=%u max=%u\n",
	       c.cambios, c.bancos, c.fallas, activo, shm->banco[MIN(activo, CONSOLA_BANCOS - 1u)].secuencia,
	       atomic_load(&shm->banco_visto), c.us_ultimo, c.us_max);
	printk("supervisor: vueltas=%u bloques/periodo=%u detenido=%d detenciones=%u\n",
	       s.vueltas, s.bloques_ultimo_periodo, s.detenido, s.detenciones);
	printk("depuracion: generador=%u bandas=%u colgar=%u\n", atomic_load(&shm->generador),
	       atomic_load(&shm->bandas_activas), atomic_load(&shm->colgar));
}

static bool on_off(const char *arg, bool *valor)
{
	if (strcmp(arg, "on") == 0 || strcmp(arg, "off") == 0) {
		*valor = arg[1] == 'n';
		return true;
	}
	return false;
}

static void ejecutar(char *linea)
{
	struct consola_compartida *shm = consola_shm();
	bool v;

	if (strcmp(linea, "ayuda") == 0 || strcmp(linea, "help") == 0) {
		printk("comandos: estado, generador on|off, colgar, bandas N, hilos\n");
	} else if (strcmp(linea, "estado") == 0) {
		mostrar_estado();
	} else if (strncmp(linea, "generador ", 10) == 0 && on_off(linea + 10, &v)) {
		orden_appcpu(&shm->generador, v);
		printk("generador %s\n", v ? "on" : "off");
	} else if (strcmp(linea, "colgar") == 0) {
		orden_appcpu(&shm->colgar, 1u);
		printk("colgar: el watchdog debe morder en <= 30 ms\n");
	} else if (strncmp(linea, "bandas ", 7) == 0) {
		/* strtol y no atoi: "bandas x" no vale 0 y un número enorme no desborda. */
		char *fin;
		const long n = strtol(linea + 7, &fin, 10);

		if (fin != linea + 7 && *fin == '\0' && n >= 0 && n <= DSP_BANDAS_MAX) {
			orden_appcpu(&shm->bandas_activas, (uint32_t)n);
			printk("bandas = %ld\n", n);
		} else {
			printk("bandas: de 0 a %d\n", DSP_BANDAS_MAX);
		}
#ifdef CONFIG_THREAD_ANALYZER
	} else if (strcmp(linea, "hilos") == 0) {
		thread_analyzer_print(0);
#endif
	} else if (linea[0] != '\0') {
		printk("? (escriba ayuda)\n");
	}
}

static void consola(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);
	static char linea[LINEA_MAX];
	size_t n = 0;
	unsigned char ch;

	while (1) {
		while (uart_poll_in(consola_uart, &ch) == 0) {
			if (ch == '\r' || ch == '\n') {
				linea[n] = '\0';
				printk("\n");
				ejecutar(linea);
				n = 0;
			} else if (n < sizeof(linea) - 1) {
				linea[n++] = (char)ch;
				printk("%c", ch);
			}
		}
		k_msleep(CONFIG_CONSOLA_CONSOLA_MS);
	}
}
K_THREAD_DEFINE(consola_tid, 2048, consola, NULL, NULL, NULL, CONFIG_CONSOLA_PRIO_CONSOLA, 0, 0);
