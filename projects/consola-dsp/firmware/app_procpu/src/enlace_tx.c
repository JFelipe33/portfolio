/*
 * enlace_tx (hilo, prioridad 5): todo lo que la placa envía al PC.
 *
 * Espera en su cola hasta el próximo vencimiento de 10 ms: si llega una respuesta
 * (ACK, PONG, ESTADO, ALARMA) la envía en seguida; al vencer envía el CREDITO. El
 * CREDITO se arma con la instantánea que deja enlace_rx entre dos tramas (sesión,
 * última seq y bloques escritos, un par coherente) y con los bloques consumidos que
 * hay ahora (protocolo.md §7: el límite puede ser más nuevo, nunca más viejo).
 *
 * Es el único que envía por el USB: una trama a la vez (enlace_usb_enviar); las tramas
 * de la placa son cortas (≤ 70 B). Si el PC no está conectado, la trama se pierde y
 * se cuenta como fallida.
 */

#include <string.h>

#include <zephyr/device.h>
#include <zephyr/kernel.h>
#include <zephyr/spinlock.h>

#include "compartida.h"
#include "enlace_usb.h"
#include "modulos.h"

/* Un solo búfer de salida: la trama más larga de la placa es ESTADO. */
#define TX_LINEA_MAX (PROTO_COBS_MAX(PROTO_SOBRECARGA_BYTES + PROTO_CARGA_CONTROL_MAX) + 1u)

K_MSGQ_DEFINE(tx_cola, sizeof(struct proto_msg), CONFIG_CONSOLA_TX_COLA, 4);

static uint8_t tx_buf[TX_LINEA_MAX] __aligned(4);
static uint16_t tx_seq; /* solo este hilo */

static struct k_spinlock info_lock;
static struct tx_info info;

bool tx_encolar(const struct proto_msg *m)
{
	if (k_msgq_put(&tx_cola, m, K_NO_WAIT) == 0) {
		return true;
	}
	K_SPINLOCK(&info_lock) {
		info.descartadas++;
	}
	return false;
}

static const struct gpio_dt_spec instr_tx = INSTR(instr_tx); /* GPIO 8 */

static void enviar(struct proto_msg *m)
{
	instr_set(&instr_tx, 1);
	m->seq = tx_seq++;
	const size_t n = proto_codificar(m, tx_buf, sizeof(tx_buf));

	if (n == 0) {
		instr_set(&instr_tx, 0);
		return;
	}
	/* Espera corta: un hueco en la cola del USB se libera en 1 ms si el PC lee. */
	const bool fallo = enlace_usb_enviar(tx_buf, n, K_MSEC(2)) != 0;

	K_SPINLOCK(&info_lock) {
		info.tramas++;
		info.fallidas += fallo ? 1u : 0u;
		info.creditos += m->tipo == PROTO_CREDITO ? 1u : 0u;
	}
	instr_set(&instr_tx, 0);
}

/* Completa un ESTADO pedido por enlace_rx o presets con los ajustes vigentes. */
static void completar_estado(struct proto_msg *m)
{
	struct eq_ajustes aj;
	uint8_t preset;
	const uint32_t sesion = m->u.estado.sesion;

	coef_ajustes(&aj, &preset);
	despacho_estado(&aj, preset, sesion, &m->u.estado);
}

static void enlace_tx(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	const struct consola_rb *rb = &consola_shm()->rb;

	instr_iniciar(&instr_tx);
	int64_t proximo = k_uptime_ticks();
	const int64_t periodo = (int64_t)k_us_to_ticks_ceil64(CONSOLA_CREDITO_PERIODO_US);

	while (1) {
		struct proto_msg m;

		/* El CREDITO vencido va primero: una ráfaga de respuestas no lo atrasa. */
		if (k_uptime_ticks() < proximo &&
		    k_msgq_get(&tx_cola, &m, K_TIMEOUT_ABS_TICKS(proximo)) == 0) {
			if (m.tipo == PROTO_ESTADO) {
				completar_estado(&m);
			}
			enviar(&m);
			continue;
		}

		struct despacho_instantanea i;

		enlace_instantanea(&i);
		memset(&m, 0, sizeof(m));
		m.tipo = PROTO_CREDITO;
		despacho_credito(&i, rb, &m.u.credito);
		enviar(&m);

		proximo += periodo;
		/* Si el hilo se atrasó más de un periodo, no envía una ráfaga de créditos. */
		if (proximo < k_uptime_ticks()) {
			proximo = k_uptime_ticks() + periodo;
		}
	}
}
K_THREAD_DEFINE(enlace_tx_tid, 2048, enlace_tx, NULL, NULL, NULL, CONFIG_CONSOLA_PRIO_ENLACE_TX, 0,
		0);

void tx_info(struct tx_info *out)
{
	K_SPINLOCK(&info_lock) {
		*out = info;
	}
}
