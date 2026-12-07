/*
 * coef (hilo, prioridad 4): de los ajustes del usuario al banco de coeficientes que
 * usa el APPCPU (diseno.md §6, "Cómo llega un cambio al audio").
 *
 * Los ajustes vigentes (bandas, volumen, bypass, silencio, preset) viven aquí. Cada
 * orden válida se aplica a ellos en el acto, en el hilo que la recibe (así un ESTADO
 * posterior ya los refleja), y deja un cambio en la cola. El hilo coef toma los
 * cambios pendientes de una vez (varios seguidos dan un solo banco, calculado con los
 * ajustes más nuevos) y:
 *   1. elige el banco libre: ni el activo ni el que el APPCPU dijo usar
 *      (`banco_visto`); con tres bancos siempre hay uno y no espera;
 *   2. calcula el banco completo (RBJ en double, Q2.30, preamplificación en float)
 *      con eq_banco_construir, directo en ese banco de la memoria compartida;
 *   3. publica el índice en una sola escritura atómica con release (en Xtensa, `memw`
 *      antes del store): el APPCPU lo lee al empezar el bloque, así ningún bloque
 *      mezcla coeficientes (REQ-03);
 *   4. avisa al APPCPU por IPM.
 */

#include <stdatomic.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/init.h>
#include <zephyr/spinlock.h>

#include "compartida.h"
#include "modulos.h"

struct coef_cambio {
	uint8_t tipo; /* enum proto_tipo de la orden */
	uint16_t seq;
};
static const struct gpio_dt_spec instr_coef = INSTR(instr_coef);

K_MSGQ_DEFINE(coef_cola, sizeof(struct coef_cambio), CONFIG_CONSOLA_COEF_COLA, 4);


static struct k_spinlock lock;
static struct eq_ajustes ajustes; /* bajo lock */
static uint8_t preset;            /* bajo lock */
static struct coef_info info;     /* bajo lock */

static int coef_iniciar(void)
{
	eq_ajustes_por_omision(&ajustes);
	preset = 0; /* Plano */
	return 0;
}
/* Antes de que arranquen los hilos (APPLICATION corre antes que los K_THREAD_DEFINE). */
SYS_INIT(coef_iniciar, APPLICATION, 0);

int coef_orden(const struct proto_msg *m)
{
	struct eq_banda usuario[CONSOLA_PRESETS_USUARIO * CONSOLA_NUM_BANDAS];
	const struct eq_banda *u = NULL;
	enum proto_resultado r;

	/*
	 * Un solo productor (enlace_rx): ver espacio y después encolar no tiene carrera.
	 * Un SILENCIO se aplica aunque la cola esté llena: los cambios pendientes ya
	 * construirán un banco con los ajustes más nuevos, que lo incluyen.
	 */
	if (m->tipo != PROTO_SILENCIO && k_msgq_num_free_get(&coef_cola) == 0) {
		return PROTO_RES_OCUPADO;
	}
	if (m->tipo == PROTO_PRESET && m->u.preset.numero >= CONSOLA_PRESETS_FABRICA) {
		presets_usuario(usuario);
		u = usuario;
	}
	K_SPINLOCK(&lock) {
		r = despacho_aplicar(&ajustes, &preset, m, u);
		info.cambios += r == PROTO_RES_OK ? 1u : 0u;
	}
	if (r == PROTO_RES_OK) {
		const struct coef_cambio c = {m->tipo, m->seq};

		(void)k_msgq_put(&coef_cola, &c, K_NO_WAIT);
	}
	return r;
}

void coef_ajustes(struct eq_ajustes *aj, uint8_t *p)
{
	K_SPINLOCK(&lock) {
		*aj = ajustes;
		*p = preset;
	}
}

void coef_marcar_preset(uint8_t n, const struct eq_banda bandas[CONSOLA_NUM_BANDAS])
{
	K_SPINLOCK(&lock) {
		if (memcmp(ajustes.banda, bandas, sizeof(ajustes.banda)) == 0) {
			preset = n;
		}
	}
}

void coef_info(struct coef_info *out)
{
	K_SPINLOCK(&lock) {
		*out = info;
	}
}

/* Último ajuste publicado (solo lo toca coef_hilo): si solo cambió volumen o silencio,
 * reutilizamos los coeficientes y la preamplificación del banco activo sin recalcular. */
static struct eq_ajustes aj_publicado;
static bool hay_publicado;

static void construir_y_publicar(struct consola_compartida *shm)
{
	struct eq_ajustes aj;
	uint8_t p;
	/* coef es el único escritor de banco_activo. */
	const uint32_t activo = atomic_load_explicit(&shm->banco_activo, memory_order_relaxed);
	/* Mitad escritora del Dekker de lib/dsp/bancos.h: ni el activo ni el visto. */
	const uint32_t libre = bancos_libre(&shm->banco_activo, &shm->banco_visto);
	const uint32_t secuencia = shm->banco[activo].secuencia;

	coef_ajustes(&aj, &p); /* los más nuevos: varios cambios seguidos dan un banco */

	instr_set(&instr_coef, 1); /* GPIO 7 */
	const uint32_t t0 = k_cycle_get_32();
	struct dsp_banco *b = &shm->banco[libre];
	const bool solo_volumen = hay_publicado && aj.bypass == aj_publicado.bypass &&
				  memcmp(aj.banda, aj_publicado.banda, sizeof(aj.banda)) == 0;
	int rc;

	if (solo_volumen) {
		*b = shm->banco[activo];
		b->volumen = eq_volumen_ganancia(aj.volumen_pct, aj.silencio);
		rc = 0;
	} else {
		rc = eq_banco_construir(&aj, b);
	}

	if (rc == 0) {
		aj_publicado = aj;
		hay_publicado = true;
		/* 0 = "no iniciado" (el APPCPU lo trata como mudo): saltarlo al dar la vuelta. */
		b->secuencia = (secuencia + 1u != 0u) ? secuencia + 1u : 1u;
		bancos_publicar(&shm->banco_activo, libre); /* seq_cst: ver bancos.h */
	}
	const uint32_t us = (uint32_t)k_cyc_to_us_floor32(k_cycle_get_32() - t0);

	instr_set(&instr_coef, 0);


	K_SPINLOCK(&lock) {
		info.bancos += rc == 0 ? 1u : 0u;
		info.fallas += rc == 0 ? 0u : 1u;
		info.us_ultimo = us;
		info.us_max = MAX(info.us_max, us);
	}
	if (rc == 0) {
		appcpu_avisar(CONSOLA_IPM_BANCO, b->secuencia);
	}
}

static void coef_hilo(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	struct consola_compartida *shm = consola_shm();

	instr_iniciar(&instr_coef);
	eq_preamp_preparar(CONSOLA_FS_HZ); /* rejilla de la preamplificación, una vez */
	construir_y_publicar(shm); /* primer banco: ajustes por omisión */

	while (1) {
		struct coef_cambio c;

		(void)k_msgq_get(&coef_cola, &c, K_FOREVER);
		while (k_msgq_get(&coef_cola, &c, K_NO_WAIT) == 0) {
			/* se juntan: el banco sale de los ajustes vigentes */
		}
		construir_y_publicar(shm);
	}
}
/* Pila holgada: double emulado, los arreglos de eq_banco_construir y el marco de la FPU. */
K_THREAD_DEFINE(coef_tid, 4096, coef_hilo, NULL, NULL, NULL, CONFIG_CONSOLA_PRIO_COEF, 0, 0);
