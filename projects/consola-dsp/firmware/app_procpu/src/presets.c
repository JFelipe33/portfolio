/*
 * presets: los 4 presets del usuario (números 4–7) en la flash, con el subsistema
 * settings de Zephyr sobre NVS en la partición `storage` de la placa.
 *
 * Los de fábrica (0–3: Plano, Voz, Graves+, Brillante) son constantes de
 * lib/eq_coef/presets.c. Al arrancar, los del usuario valen Plano y settings_load
 * los reemplaza por los guardados (claves consola/u0 … consola/u3); un valor guardado
 * que no mide lo esperado o se sale de los rangos se ignora.
 *
 * Guardar escribe la flash (milisegundos): no lo hace enlace_rx sino una workqueue
 * propia de prioridad 7, como la workqueue de firmware/kernel del curso. El ACK sale
 * cuando termina la escritura (OK o FALLA), seguido del ESTADO. Un segundo pedido
 * mientras otro se guarda recibe OCUPADO.
 *
 * Con el audio sonando no se guarda (OCUPADO; cargar sí, no escribe la flash): mientras
 * escribe, y sobre todo si NVS borra un sector (hasta ~400 ms), la flash apaga las
 * interrupciones no-IRAM del PROCPU y enlace_rx perdería tramas (RTA de S6,
 * tests/salidas/rta.md). Se comprueba al pedir y otra vez justo antes de escribir.
 * Ventana pendiente: si el audio empieza a sonar durante una escritura ya iniciada,
 * pueden perderse tramas al arrancar. En placa: guardar un preset y pulsar Reproducir
 * en seguida, 20 veces, mirando los vacíos y los contadores crc/perdidos de `estado`.
 *
 * Escribir la flash detiene la caché que comparten los dos núcleos (visto en placa):
 * por eso solo se guarda con el audio detenido y guardar() detiene el APPCPU mientras
 * escribe (esp_cpu_stall), con el watchdog en pausa.
 */

#include <errno.h>
#include <stdatomic.h>
#include <string.h>

#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/settings/settings.h>
#include <zephyr/spinlock.h>
#include <zephyr/sys/atomic.h>

#include <esp_cpu.h>
#include <hal/mwdt_ll.h>
#include <soc/timer_group_struct.h>

#include "compartida.h"
#include "modulos.h"

#define PRESETS_RAIZ "consola"
#define BANDAS_BYTES (CONSOLA_NUM_BANDAS * sizeof(struct eq_banda))

static struct k_spinlock lock;
static struct eq_banda usuario[CONSOLA_PRESETS_USUARIO][CONSOLA_NUM_BANDAS]; /* bajo lock */

static struct k_work_q presets_wq;
static K_THREAD_STACK_DEFINE(presets_pila, 2048);
static struct k_work guardar_trabajo;
static atomic_t guardando;
static uint16_t guardar_seq;  /* válidos mientras `guardando` = 1 */
static uint8_t guardar_numero;

/* ¿Las bandas están dentro de los rangos de la tabla? (eq_ajustes_limitar no corrige nada) */
static bool bandas_validas(const struct eq_banda *b)
{
	struct eq_ajustes aj;

	eq_ajustes_por_omision(&aj);
	memcpy(aj.banda, b, BANDAS_BYTES);
	return eq_ajustes_limitar(&aj) == 0;
}

static int presets_set(const char *nombre, size_t len, settings_read_cb leer, void *arg)
{
	struct eq_banda b[CONSOLA_NUM_BANDAS];

	for (unsigned int k = 0; k < CONSOLA_PRESETS_USUARIO; k++) {
		const char clave[] = {'u', (char)('0' + k), '\0'};

		if (!settings_name_steq(nombre, clave, NULL)) {
			continue;
		}
		if (len != BANDAS_BYTES || leer(arg, b, sizeof(b)) != (ssize_t)sizeof(b) ||
		    !bandas_validas(b)) {
			return 0; /* dato viejo o dañado: se queda el preset Plano */
		}
		K_SPINLOCK(&lock) {
			memcpy(usuario[k], b, sizeof(b));
		}
		return 0;
	}
	return -ENOENT;
}
SETTINGS_STATIC_HANDLER_DEFINE(consola, PRESETS_RAIZ, NULL, presets_set, NULL, NULL);

void presets_usuario(struct eq_banda *bandas)
{
	K_SPINLOCK(&lock) {
		memcpy(bandas, usuario, sizeof(usuario));
	}
}

static void responder(uint16_t seq, uint8_t resultado)
{
	struct proto_msg m = {.tipo = PROTO_ACK};
	struct despacho_instantanea i;

	m.u.ack = (struct proto_ack){seq, PROTO_PRESET, resultado};
	(void)tx_encolar(&m);
	if (resultado == PROTO_RES_OK) {
		enlace_instantanea(&i);
		m = (struct proto_msg){.tipo = PROTO_ESTADO, .u.estado.sesion = i.sesion};
		(void)tx_encolar(&m);
	}
}

static bool audio_sonando(void)
{
	return atomic_load_explicit(&consola_shm()->estado, memory_order_acquire) ==
	       CONSOLA_AUDIO_SONANDO;
}

static void guardar(struct k_work *w)
{
	ARG_UNUSED(w);
	struct eq_ajustes aj;
	uint8_t p;
	const unsigned int k = guardar_numero - CONSOLA_PRESETS_FABRICA;
	char clave[] = PRESETS_RAIZ "/u0";

	if (audio_sonando()) { /* empezó a sonar mientras esperaba en la cola */
		const uint16_t seq = guardar_seq;

		atomic_set(&guardando, 0);
		responder(seq, PROTO_RES_OCUPADO);
		return;
	}
	coef_ajustes(&aj, &p);
	clave[sizeof(clave) - 2] = (char)('0' + k);
	/*
	 * Escribir la flash corta la caché que comparten los dos núcleos: si el APPCPU
	 * ejecutara desde la flash en ese momento, se colgaría (visto en placa, 2026-12-01).
	 * Con el audio detenido (comprobado arriba) se detiene el APPCPU y se pausa su
	 * watchdog mientras dura la escritura; al volver sigue en el mismo bloque.
	 */
	mwdt_ll_write_protect_disable(&TIMERG0);
	mwdt_ll_disable(&TIMERG0);
	esp_cpu_stall(1);
	const int rc = settings_save_one(clave, aj.banda, BANDAS_BYTES);

	esp_cpu_unstall(1);
	mwdt_ll_feed(&TIMERG0);
	mwdt_ll_enable(&TIMERG0);
	mwdt_ll_write_protect_enable(&TIMERG0);

	if (rc == 0) {
		K_SPINLOCK(&lock) {
			memcpy(usuario[k], aj.banda, BANDAS_BYTES);
		}
		coef_marcar_preset(guardar_numero, aj.banda);
	}
	const uint16_t seq = guardar_seq;

	atomic_set(&guardando, 0);
	responder(seq, rc == 0 ? PROTO_RES_OK : PROTO_RES_FALLA);
}

int presets_guardar(uint16_t seq, uint8_t numero)
{
	if (numero < CONSOLA_PRESETS_FABRICA || numero >= PROTO_PRESETS_TOTAL) {
		return PROTO_RES_RANGO;
	}
	if (audio_sonando()) {
		return PROTO_RES_OCUPADO;
	}
	if (!atomic_cas(&guardando, 0, 1)) {
		return PROTO_RES_OCUPADO;
	}
	guardar_seq = seq;
	guardar_numero = numero;
	(void)k_work_submit_to_queue(&presets_wq, &guardar_trabajo);
	return DESPACHO_DIFERIDO;
}

static int presets_iniciar(void)
{
	const struct k_work_queue_config cfg = {.name = "presets_wq"};

	k_work_queue_start(&presets_wq, presets_pila, K_THREAD_STACK_SIZEOF(presets_pila),
			   CONFIG_CONSOLA_PRIO_PRESETS, &cfg);
	k_work_init(&guardar_trabajo, guardar);
	return 0;
}
SYS_INIT(presets_iniciar, APPLICATION, 1);

/*
 * Leer la flash también corta la caché compartida: los presets se cargan antes de que
 * arranque el APPCPU (POST_KERNEL, CONFIG_KERNEL_INIT_PRIORITY_DEFAULT = 40), con el
 * driver de la flash adelantado (CONFIG_FLASH_INIT_PRIORITY en prj.conf).
 */
static int presets_cargar_flash(void)
{
	for (unsigned int k = 0; k < CONSOLA_PRESETS_USUARIO; k++) {
		memcpy(usuario[k], eq_presets[0].banda, BANDAS_BYTES);
	}
	if (settings_subsys_init() != 0 || settings_load_subtree(PRESETS_RAIZ) != 0) {
		printk("presets: sin settings; los del usuario valen Plano\n");
	}
	return 0;
}
BUILD_ASSERT(CONFIG_FLASH_INIT_PRIORITY < 39, "la flash debe estar lista antes de cargar los presets");
SYS_INIT(presets_cargar_flash, POST_KERNEL, 39);
