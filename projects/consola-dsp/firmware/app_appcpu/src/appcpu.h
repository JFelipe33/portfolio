/*
 * Interfaces internas del APPCPU.
 *
 *   pines (aquí): los pines de medición por los registros del GPIO (gpio_ll): la
 *     especificación y el driver GPIO viven en la flash, así que el número de pin se
 *     copia a la RAM al iniciar y la ruta dura escribe el registro directo.
 *   seguridad.c: watchdog de hardware e ISR del IPM.
 *   audio.c: el hilo de audio.
 */

#ifndef CONSOLA_APPCPU_H_
#define CONSOLA_APPCPU_H_

#include <stdbool.h>
#include <stdint.h>

#include <hal/gpio_ll.h>

enum pin {
	PIN_AUDIO, /* GPIO 4: sube al empezar el bloque, baja al entregarlo (medición) */
	PIN_ISR,   /* GPIO 5: ISR del IPM (medición) */
	PIN_VACIO, /* GPIO 17: pulso por cada vacío del búfer (medición) */
	N_PINES,
};

extern uint32_t pin_num[N_PINES];
extern bool pin_ok[N_PINES];

/* Configura los pines como salida en bajo y copia sus números a la RAM. */
void pines_iniciar(void);

/* Siempre en línea: una copia suelta quedaría en la flash (scripts/comprobar_iram.py). */
static inline __attribute__((always_inline)) void pin_set(enum pin p, int v)
{
	if (pin_ok[p]) {
		gpio_ll_set_level(&GPIO, pin_num[p], v);
	}
}

/* ---- seguridad.c ------------------------------------------------------------------- */

/* ISR del IPM y watchdog instalado (sin arrancar). */
int seguridad_iniciar(void);
/* Arranca el watchdog: desde aquí, el audio debe alimentarlo cada bloque sano. */
int seguridad_wdt_arrancar(void);
void seguridad_alimentar(void);
/* Pide al hilo `avisos` el aviso IPM de vacío (la ruta dura no llama a ipm_send). */
void seguridad_avisar_vacio(void);

#endif /* CONSOLA_APPCPU_H_ */
