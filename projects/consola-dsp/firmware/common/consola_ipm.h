/*
 * Avisos IPM entre las dos imágenes.
 *
 * IPM da un solo espacio por sentido y un mensaje no leído se pisa con el siguiente.
 * Por eso IPM es solo un timbre: el estado vive en la memoria compartida
 * (compartida.h) y quien recibe el aviso lo lee de ahí. Perder un aviso nunca pierde
 * un dato; a lo sumo retrasa la reacción hasta el próximo bloque.
 *
 * El id también se pisa (ipm_esp32.c escribe un solo dest_cpu_msg_id): un BANCO justo
 * después de un SILENCIO borra el id SILENCIO. Por eso el APPCPU no depende del id: el
 * hilo de audio lee `silencio` y `banco_activo` de la memoria compartida al empezar
 * cada bloque. El id es solo diagnóstico.
 */

#ifndef CONSOLA_IPM_H_
#define CONSOLA_IPM_H_

enum consola_ipm_id {
	/* PROCPU → APPCPU */
	CONSOLA_IPM_SILENCIO = 1,   /* cambió `silencio`: lo aplica el bloque siguiente del audio */
	CONSOLA_IPM_BANCO = 2,      /* cambió `banco_activo` (se usa al empezar el bloque) */
	CONSOLA_IPM_DEPURACION = 3, /* cambió una orden de depuración (generador, colgar) */
	/* APPCPU → PROCPU */
	CONSOLA_IPM_ALARMA = 0x81, /* el audio contó un vacío del búfer: despierta al supervisor */
};

/* Carga de cada aviso: un uint32_t con el valor nuevo (solo diagnóstico). */
#define CONSOLA_IPM_CARGA_BYTES 4

#endif /* CONSOLA_IPM_H_ */
