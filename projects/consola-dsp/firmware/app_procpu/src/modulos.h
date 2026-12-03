/*
 * Interfaces entre los módulos del PROCPU. Cada módulo es dueño de su estado; los
 * demás lo leen con estas funciones (copias bajo candado del mismo núcleo).
 *
 *   bufer.c       región compartida (la inicia) y avisos IPM al APPCPU
 *   enlace.c      hilo enlace_rx: UART asíncrona, decodificador, despacho
 *   enlace_tx.c   hilo enlace_tx: CREDITO cada 10 ms, ACK, PONG, ESTADO, ALARMA
 *   coef.c        hilo coef: ajustes vigentes, cola de cambios, doble banco
 *   presets.c     presets del usuario en flash (settings) y su workqueue
 *   supervisor.c  hilo supervisor: el contador de bloques avanza; alarmas
 *   consola.c     hilo consola de depuración (USB)
 */

#ifndef CONSOLA_MODULOS_H_
#define CONSOLA_MODULOS_H_

#include <stdbool.h>
#include <stdint.h>

#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/uart.h>

#include "consola_ipm.h"
#include "eq_coef/eq_coef.h"
#include "protocolo/despacho.h"
#include "protocolo/protocolo.h"

/* ---- Medición: un GPIO por tarea, sube al entrar y baja al salir (docs/RET_final.md) -- */

#define INSTR(nodo) GPIO_DT_SPEC_GET_OR(DT_NODELABEL(nodo), gpios, {0})

static inline void instr_iniciar(const struct gpio_dt_spec *p)
{
	if (p->port != NULL) {
		(void)gpio_pin_configure_dt(p, GPIO_OUTPUT_INACTIVE);
	}
}

static inline void instr_set(const struct gpio_dt_spec *p, int v)
{
	if (p->port != NULL) {
		(void)gpio_pin_set_dt(p, v);
	}
}

/* ---- bufer.c ---------------------------------------------------------------------- */

/* Aviso IPM al APPCPU (timbre: el dato ya está en la memoria compartida). */
void appcpu_avisar(enum consola_ipm_id id, uint32_t valor);

/* ---- enlace.c --------------------------------------------------------------------- */

struct enlace_info {
	struct despacho_contadores despacho;
	struct proto_errores errores; /* del decodificador */
	uint32_t tramas;              /* tramas con CRC correcto */
	uint32_t rx_bytes;
	uint32_t rx_sobrecargas; /* la FIFO de la UART se desbordó (overrun) */
	uint32_t rx_perdidos;    /* trozos que no cupieron en la cola del hilo */
	uint32_t rx_reinicios;   /* activaciones de la recepción (la primera incluida) */
	uint32_t rx_fallas_activar; /* la UART no admite interrupciones */
};

/* Sesión, última seq y bloques escritos, tomados juntos entre dos tramas. */
void enlace_instantanea(struct despacho_instantanea *i);
void enlace_info(struct enlace_info *info);

/* ---- enlace_tx.c ------------------------------------------------------------------ */

/*
 * Encola una trama para el PC (ACK, PONG, ESTADO o ALARMA). Para ESTADO basta la
 * sesión: enlace_tx lo completa con los ajustes vigentes al enviarlo. No bloquea;
 * devuelve false si la cola está llena (se cuenta).
 */
bool tx_encolar(const struct proto_msg *m);
/* Eventos TX de la UART (los recibe el callback que instala enlace.c). */

struct tx_info {
	uint32_t tramas;
	uint32_t creditos;
	uint32_t descartadas; /* cola llena */
	uint32_t vencidas;    /* la UART no terminó a tiempo */
};
void tx_info(struct tx_info *info);

/* ---- coef.c ----------------------------------------------------------------------- */

/*
 * Aplica una orden validada a los ajustes vigentes y encola el cambio de banco.
 * Devuelve un enum proto_resultado (OCUPADO si la cola de cambios está llena; un
 * SILENCIO nunca se rechaza).
 */
int coef_orden(const struct proto_msg *m);
/* Copia de los ajustes vigentes y del preset al que corresponden. */
void coef_ajustes(struct eq_ajustes *aj, uint8_t *preset);
/* Tras guardar `bandas` como preset `n`: lo marca vigente si las bandas no cambiaron. */
void coef_marcar_preset(uint8_t n, const struct eq_banda bandas[CONSOLA_NUM_BANDAS]);

struct coef_info {
	uint32_t cambios;   /* órdenes aplicadas */
	uint32_t bancos;    /* bancos construidos (varios cambios seguidos dan uno) */
	uint32_t fallas;    /* eq_banco_construir falló: el banco activo sigue igual */
	uint32_t us_ultimo; /* cálculo del último banco */
	uint32_t us_max;
};
void coef_info(struct coef_info *info);

/* ---- presets.c -------------------------------------------------------------------- */

/* Copia los presets del usuario: CONSOLA_PRESETS_USUARIO × CONSOLA_NUM_BANDAS bandas. */
void presets_usuario(struct eq_banda *bandas);
/* Pide guardar las bandas vigentes como preset `numero`; el ACK sale después. */
int presets_guardar(uint16_t seq, uint8_t numero);

/* ---- supervisor.c ----------------------------------------------------------------- */

/* Despierta al supervisor antes de su periodo (aviso del APPCPU). Sirve desde una ISR. */
void supervisor_despertar(void);

struct supervisor_info {
	uint32_t vueltas;
	uint32_t detenciones; /* veces que el contador de bloques dejó de avanzar */
	bool detenido;
	uint32_t bloques_ultimo_periodo;
};
void supervisor_info(struct supervisor_info *info);

#endif /* CONSOLA_MODULOS_H_ */
