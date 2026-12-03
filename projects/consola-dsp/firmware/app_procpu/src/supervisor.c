/*
 * supervisor (hilo, prioridad 6, cada 50 ms): vigila que el audio avance
 * (diseno.md §9, punto 3).
 *
 * El APPCPU entrega un bloque cada 10 ms aunque el búfer esté vacío (entonces
 * silencio), así que en 50 ms el contador de bloques debe avanzar unos 5. Si no
 * avanza, el audio está detenido: ALARMA "audio detenido" una vez por detención. Si
 * crece el contador de vacíos, ALARMA "búfer vacío" con el contador. El APPCPU puede
 * despertarlo antes con un aviso IPM para que la alarma de vacío salga en el acto.
 *
 * La vigilancia del contador empieza cuando avanzó por primera vez: antes, el audio
 * puede no haber arrancado. Quien muerde ante un audio colgado es el watchdog de
 * hardware, que alimenta solo el APPCPU (S5); el supervisor solo lo reporta.
 */

#include <stdatomic.h>

#include <zephyr/kernel.h>
#include <zephyr/spinlock.h>

#include "compartida.h"
#include "modulos.h"

static K_SEM_DEFINE(despertar, 0, 1);
static struct k_spinlock lock;
static struct supervisor_info info; /* bajo lock */

void supervisor_despertar(void)
{
	k_sem_give(&despertar);
}

void supervisor_info(struct supervisor_info *out)
{
	K_SPINLOCK(&lock) {
		*out = info;
	}
}

static void alarma(uint8_t codigo, uint32_t contador)
{
	struct proto_msg m = {.tipo = PROTO_ALARMA};

	m.u.alarma = (struct proto_alarma){codigo, contador};
	(void)tx_encolar(&m);
}

static void supervisor(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	struct consola_compartida *shm = consola_shm();
	uint32_t bloques_ant = atomic_load_explicit(&shm->bloques, memory_order_acquire);
	uint32_t vacios_ant = atomic_load_explicit(&shm->vacios, memory_order_acquire);
	bool vigilando = false;
	bool detenido = false;
	int64_t proximo = k_uptime_get() + CONFIG_CONSOLA_SUPERVISOR_MS;

	while (1) {
		const bool periodo = k_sem_take(&despertar, K_TIMEOUT_ABS_MS(proximo)) != 0;
		const uint32_t vacios = atomic_load_explicit(&shm->vacios, memory_order_acquire);

		if (vacios != vacios_ant) {
			vacios_ant = vacios;
			alarma(PROTO_ALARMA_BUFER_VACIO, vacios);
		}
		if (!periodo) {
			continue; /* despertado por el APPCPU: el periodo sigue igual */
		}
		proximo += CONFIG_CONSOLA_SUPERVISOR_MS;

		const uint32_t bloques = atomic_load_explicit(&shm->bloques, memory_order_acquire);
		const uint32_t avance = bloques - bloques_ant;

		bloques_ant = bloques;
		vigilando = vigilando || avance != 0;
		const bool ahora_detenido = vigilando && avance == 0;

		K_SPINLOCK(&lock) {
			info.vueltas++;
			info.bloques_ultimo_periodo = avance;
			info.detenido = ahora_detenido;
			info.detenciones += (ahora_detenido && !detenido) ? 1u : 0u;
		}
		if (ahora_detenido && !detenido) {
			struct supervisor_info s;

			supervisor_info(&s);
			alarma(PROTO_ALARMA_AUDIO_DETENIDO, s.detenciones);
		}
		detenido = ahora_detenido;
	}
}
K_THREAD_DEFINE(supervisor_tid, 1024, supervisor, NULL, NULL, NULL, CONFIG_CONSOLA_PRIO_SUPERVISOR,
		0, 0);
