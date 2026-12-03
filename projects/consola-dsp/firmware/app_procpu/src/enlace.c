/*
 * enlace (hilo enlace_rx, prioridad 2): recepción del PC por la UART0 a 4 Mbaud.
 *
 * La UART recibe por interrupciones: la ISR vacía la FIFO de la UART en un búfer
 * circular de CONSOLA_UART_RX_BYTES y despierta al hilo; el hilo decodifica (COBS, CRC)
 * con lib/protocolo y despacha cada trama con lib/protocolo/despacho:
 *   - AUDIO al búfer circular compartido (este hilo es su único productor);
 *   - SILENCIO: marca en la memoria compartida y aviso IPM en el acto, antes de
 *     cualquier otra cosa (GPIO 18 mide su llegada);
 *   - el resto de las órdenes a coef o a presets; las respuestas a enlace_tx.
 * Tras cada lote deja una instantánea (sesión, última seq, bloques escritos) para el
 * CREDITO que arma enlace_tx (protocolo.md §7).
 *
 * Por qué no DMA: en placa (2026-12-01), con la API asíncrona del driver de ESP32 y la
 * línea llena a 3 Mbaud, los datos llegaban sobrescritos (errores de COBS y CRC) y el
 * audio no pasaba de ~50 bloques/s. Con interrupciones la ISR solo copia de la FIFO
 * (umbral CONFIG_UART_ESP32_RX_FIFO_THRESH) y el búfer circular absorbe la latencia
 * del hilo: CONSOLA_UART_RX_BYTES a 400 kB/s son 20 ms.
 */

#include <stdatomic.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/kernel.h>
#include <zephyr/spinlock.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/ring_buffer.h>

#include "compartida.h"
#include "modulos.h"

BUILD_ASSERT(DT_PROP(DT_NODELABEL(uart0), current_speed) == CONSOLA_UART_BAUDIOS,
	     "la velocidad de uart0 en el overlay no es CONFIG_CONSOLA_UART_BAUDIOS");

/* Lo que el hilo procesa de una vez (y lo que la ISR lee de la FIFO por vuelta). */
#define RX_TROZO 256u

static const struct device *const uart = DEVICE_DT_GET(DT_NODELABEL(uart0));
static const struct gpio_dt_spec instr_enlace = INSTR(instr_enlace);     /* GPIO 6 */
static const struct gpio_dt_spec instr_isr_uart = INSTR(instr_isr_uart); /* GPIO 9 */
static const struct gpio_dt_spec instr_silencio = INSTR(instr_silencio); /* GPIO 18 */

RING_BUF_DECLARE(rx_rb, CONSOLA_UART_RX_BYTES);
static struct k_spinlock rx_lock; /* ISR (productor) y hilo (consumidor) del rx_rb */
static K_SEM_DEFINE(rx_sem, 0, 1);

static uint8_t trama[PROTO_TRAMA_MAX];
static struct proto_decodificador dec;
static struct despacho desp;

static struct k_spinlock info_lock;
static struct despacho_instantanea inst; /* bajo info_lock */
static struct enlace_info info;          /* bajo info_lock (copia para la consola) */
/* sobrecargas: la FIFO de la UART se desbordó; perdidos: bytes que no cupieron en rx_rb. */
static atomic_t rx_sobrecargas, rx_perdidos, rx_reinicios, rx_fallas_activar;

/* Tope de la espera inicial al APPCPU antes de recibir. */
#define ENLACE_ESPERA_APPCPU_MS 500u

/* ---- ISR de la UART ------------------------------------------------------------- */

static void uart_isr(const struct device *dev, void *user_data)
{
	ARG_UNUSED(user_data);
	uint8_t tmp[RX_TROZO];
	bool hubo = false;

	instr_set(&instr_isr_uart, 1);
	uart_irq_update(dev);
	while (uart_irq_rx_ready(dev)) {
		const int n = uart_fifo_read(dev, tmp, sizeof(tmp));

		if (n <= 0) {
			break;
		}
		K_SPINLOCK(&rx_lock) {
			const uint32_t puestos = ring_buf_put(&rx_rb, tmp, (uint32_t)n);

			if (puestos < (uint32_t)n) {
				atomic_add(&rx_perdidos, (atomic_val_t)(n - (int)puestos));
			}
		}
		hubo = true;
	}
	if (uart_err_check(dev) & UART_ERROR_OVERRUN) {
		atomic_inc(&rx_sobrecargas);
	}
	if (hubo) {
		k_sem_give(&rx_sem);
	}
	instr_set(&instr_isr_uart, 0);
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
	instr_iniciar(&instr_isr_uart);
	instr_iniciar(&instr_silencio);

	(void)proto_dec_iniciar(&dec, trama, sizeof(trama));
	despacho_iniciar(&desp, &consola_shm()->rb, &ops, NULL);

	if (!device_is_ready(uart)) {
		printk("enlace: la UART0 no admite recepción por interrupciones\n");
		atomic_inc(&rx_fallas_activar);
		return;
	}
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
	uart_irq_callback_user_data_set(uart, uart_isr, NULL);
	uart_irq_rx_enable(uart);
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
	out->rx_sobrecargas = (uint32_t)atomic_get(&rx_sobrecargas);
	out->rx_perdidos = (uint32_t)atomic_get(&rx_perdidos);
	out->rx_reinicios = (uint32_t)atomic_get(&rx_reinicios);
	out->rx_fallas_activar = (uint32_t)atomic_get(&rx_fallas_activar);
}
