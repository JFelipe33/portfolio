/*
 * enlace (hilo enlace_rx, prioridad 2): recepción del PC por el USB nativo.
 *
 * La clase USB (enlace_usb.c) me entrega cada transferencia recibida (hasta 4 KiB) en
 * el hilo de la pila USB; yo la copio en un búfer circular de CONSOLA_ENLACE_RX_BYTES
 * y despierto al hilo. El hilo decodifica (COBS, CRC)
 * con lib/protocolo y despacha cada trama con lib/protocolo/despacho:
 *   - AUDIO al búfer circular compartido (este hilo es su único productor);
 *   - SILENCIO: marca en la memoria compartida y aviso IPM en el acto, antes de
 *     cualquier otra cosa (GPIO 18 mide su llegada);
 *   - el resto de las órdenes a coef o a presets; las respuestas a enlace_tx.
 * Tras cada lote deja una instantánea (sesión, última seq, bloques escritos) para el
 * CREDITO que arma enlace_tx (protocolo.md §7).
 *
 * Por qué USB y no la UART: la UART del puente CH343 no pasaba de 4 Mbaud en Windows
 * (400 kB/s), y 96 kHz con 24 bits necesitan 580 kB/s. El USB nativo, con la clase
 * propia, dio 812 kB/s en la placa. Además el USB tiene control de flujo: si no hay
 * transferencias en cola, el PC espera (NAK) en vez de perder bytes.
 */

#include <stdatomic.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/kernel.h>
#include <zephyr/spinlock.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/ring_buffer.h>

#include "compartida.h"
#include "enlace_usb.h"
#include "modulos.h"

/* Lo que el hilo procesa de una vez. */
#define RX_TROZO 256u

static const struct gpio_dt_spec instr_enlace = INSTR(instr_enlace);     /* GPIO 6 */
static const struct gpio_dt_spec instr_rx_usb = INSTR(instr_rx_usb);     /* GPIO 9 */
static const struct gpio_dt_spec instr_silencio = INSTR(instr_silencio); /* GPIO 18 */

RING_BUF_DECLARE(rx_rb, CONSOLA_ENLACE_RX_BYTES);
static struct k_spinlock rx_lock; /* pila USB (productor) y hilo (consumidor) del rx_rb */
static K_SEM_DEFINE(rx_sem, 0, 1);

static uint8_t trama[PROTO_TRAMA_MAX];
static struct proto_decodificador dec;
static struct despacho desp;

static struct k_spinlock info_lock;
static struct despacho_instantanea inst; /* bajo info_lock */
static struct enlace_info info;          /* bajo info_lock (copia para la consola) */
/* perdidos: bytes que no cupieron en rx_rb. */
static atomic_t rx_perdidos, rx_reinicios, rx_fallas_activar;

/* Tope de la espera inicial al APPCPU antes de recibir. */
#define ENLACE_ESPERA_APPCPU_MS 500u

/* ---- Recepción USB (hilo de la pila USB) ----------------------------------------- */

static void al_recibir(const uint8_t *datos, size_t n)
{
	instr_set(&instr_rx_usb, 1);
	K_SPINLOCK(&rx_lock) {
		const uint32_t puestos = ring_buf_put(&rx_rb, datos, (uint32_t)n);

		if (puestos < (uint32_t)n) {
			atomic_add(&rx_perdidos, (atomic_val_t)(n - puestos));
		}
	}
	k_sem_give(&rx_sem);
	instr_set(&instr_rx_usb, 0);
}

/* ---- Despacho: órdenes y respuestas --------------------------------------------- */

static int orden(void *ctx, const struct proto_msg *m)
{
	ARG_UNUSED(ctx);

	if (m->tipo == PROTO_SILENCIO) {
		struct consola_compartida *shm = consola_shm();
		const uint32_t activo = m->u.silencio.activo ? 1u : 0u;

		/* Primero el estado seguro: marca y aviso; los ajustes y el banco, después. */
		instr_set(&instr_silencio, 1);
		atomic_store_explicit(&shm->silencio, activo, memory_order_release);
		appcpu_avisar(CONSOLA_IPM_SILENCIO, activo);
		instr_set(&instr_silencio, 0);
	} else if (m->tipo == PROTO_PRESET && m->u.preset.operacion == PROTO_PRESET_GUARDAR) {
		if (m->u.preset.numero < CONSOLA_PRESETS_FABRICA) {
			return PROTO_RES_RANGO;
		}
		return presets_guardar(m->seq, m->u.preset.numero);
	}
	return coef_orden(m);
}

static void responder(void *ctx, const struct proto_msg *m)
{
	ARG_UNUSED(ctx);

	if (m->tipo == PROTO_PONG) {
		struct proto_msg r = *m;

		r.u.pong.tiempo_placa_us = (uint32_t)k_cyc_to_us_floor64(k_cycle_get_64());
		(void)tx_encolar(&r);
		return;
	}
	(void)tx_encolar(m);
	/* PRESET cargado: el ESTADO va después del ACK (protocolo.md §5). */
	if (m->tipo == PROTO_ACK && m->u.ack.tipo == PROTO_PRESET &&
	    m->u.ack.resultado == PROTO_RES_OK) {
		struct proto_msg e = {.tipo = PROTO_ESTADO, .u.estado.sesion = desp.sesion};

		(void)tx_encolar(&e);
	}
}

static const struct despacho_ops ops = {orden, responder};

/* ---- Hilo ----------------------------------------------------------------------- */

static void procesar(const uint8_t *p, size_t n)
{
	while (n > 0) {
		struct proto_trama tr;
		bool hay = false;
		const size_t k = proto_dec_alimentar(&dec, p, n, &tr, &hay);

		p += k;
		n -= k;
		if (hay) {
			despacho_trama(&desp, &tr);
		}
	}
}

static void enlace_rx(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	instr_iniciar(&instr_enlace);
	instr_iniciar(&instr_rx_usb);
	instr_iniciar(&instr_silencio);

	(void)proto_dec_iniciar(&dec, trama, sizeof(trama));
	despacho_iniciar(&desp, &consola_shm()->rb, &ops, NULL);

	/*
	 * Esperamos a que el APPCPU arranque su audio (estado != INICIO), con tope: así la
	 * carga de los presets desde la flash ya terminó y no corta la recepción.
	 */
	for (uint32_t ms = 0; ms < ENLACE_ESPERA_APPCPU_MS &&
			      atomic_load_explicit(&consola_shm()->estado, memory_order_acquire) ==
				      CONSOLA_AUDIO_INICIO;
	     ms += 10u) {
		k_msleep(10);
	}
	if (enlace_usb_iniciar(al_recibir) != 0) {
		printk("enlace: el USB no arrancó\n");
		atomic_inc(&rx_fallas_activar);
		return;
	}
	atomic_inc(&rx_reinicios);

	while (1) {
		uint32_t bytes = 0;

		(void)k_sem_take(&rx_sem, K_FOREVER);
		instr_set(&instr_enlace, 1);
		while (1) {
			uint8_t *p;
			uint32_t n;

			K_SPINLOCK(&rx_lock) {
				n = ring_buf_get_claim(&rx_rb, &p, RX_TROZO);
			}
			if (n == 0) {
				break;
			}
			procesar(p, n);
			bytes += n;
			K_SPINLOCK(&rx_lock) {
				(void)ring_buf_get_finish(&rx_rb, n);
			}
		}
		K_SPINLOCK(&info_lock) {
			despacho_instantanea(&desp, &inst);
			info.despacho = desp.cont;
			info.errores = dec.errores;
			info.tramas = dec.tramas;
			info.rx_bytes += bytes;
		}
		instr_set(&instr_enlace, 0);
	}
}
K_THREAD_DEFINE(enlace_rx_tid, 2048, enlace_rx, NULL, NULL, NULL, CONFIG_CONSOLA_PRIO_ENLACE_RX, 0,
		0);

/* ---- Consultas desde otros hilos -------------------------------------------------- */

void enlace_instantanea(struct despacho_instantanea *i)
{
	K_SPINLOCK(&info_lock) {
		*i = inst;
	}
}

void enlace_info(struct enlace_info *out)
{
	K_SPINLOCK(&info_lock) {
		*out = info;
	}
	out->rx_perdidos = (uint32_t)atomic_get(&rx_perdidos);
	out->rx_reinicios = (uint32_t)atomic_get(&rx_reinicios);
	out->rx_fallas_activar = (uint32_t)atomic_get(&rx_fallas_activar);
}
