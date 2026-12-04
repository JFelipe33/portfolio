/*
 * Modelo del PC para las pruebas de créditos (protocolo.md §7): el mismo algoritmo que
 * CreditosPc.cs de la aplicación. Antes estaba en la biblioteca del firmware, pero la
 * placa no lo usa.
 */

#ifndef PRUEBAS_MODELO_PC_H_
#define PRUEBAS_MODELO_PC_H_

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "protocolo/creditos.h"

/*
 * Tramas recordadas: debe cubrir las tramas en tránsito (unas 18 de audio más las de
 * control en 180 ms); con más tramas sin CREDITO de por medio el PC deja de enviar
 * hasta el próximo, que es lo seguro.
 */
#define MODELO_PC_HISTORIA 128u

struct modelo_pc_envio {
	uint16_t seq;
	uint32_t enviados; /* bytes de audio enviados contando esta trama */
};

struct modelo_pc {
	uint32_t sesion;   /* la del CONECTAR vigente (≠ 0) */
	uint32_t enviados; /* bytes de audio enviados, en el contador del PC */
	struct modelo_pc_envio hist[MODELO_PC_HISTORIA];
	uint32_t n_hist;   /* entradas válidas */
	uint32_t pos;      /* próxima entrada a escribir */
	bool sincronizado; /* hay un CREDITO válido de esta sesión */
	uint32_t ajuste;   /* contador de la placa = contador del PC + ajuste */
	uint32_t limite;   /* último límite recibido, en el contador de la placa */
};

/*
 * Empieza una sesión (al abrir el enlace o al detectar un reinicio): olvida todo y
 * queda sin crédito hasta el primer CREDITO de esa sesión. Después hay que enviar
 * CONECTAR con la misma `sesion` y registrarlo con modelo_pc_enviada().
 * `enviados_inicial` es el valor arbitrario del contador del PC (las pruebas lo ponen
 * cerca de 2^32 para probar la vuelta).
 */

/* Registra una trama enviada (de cualquier tipo). `bytes_audio`: 5760 en AUDIO, 0 en las demás. */

/*
 * Procesa un CREDITO recibido. Devuelve false si no sirve para esta sesión: sesión
 * distinta (la placa se reinició o atiende otra sesión: hay que volver a CONECTAR) o
 * `ultima_seq` que no está en la historia. En ese caso el PC queda sin crédito.
 */

/* Bytes de audio que el PC puede enviar ahora sin desbordar la placa (0 sin crédito). */

static inline void modelo_pc_iniciar(struct modelo_pc *p, uint32_t sesion, uint32_t enviados_inicial)
{
	memset(p, 0, sizeof(*p));
	p->sesion = sesion;
	p->enviados = enviados_inicial;
}

static inline void modelo_pc_enviada(struct modelo_pc *p, uint16_t seq, uint32_t bytes_audio)
{
	p->enviados += bytes_audio;
	p->hist[p->pos].seq = seq;
	p->hist[p->pos].enviados = p->enviados;
	p->pos = (p->pos + 1u) % MODELO_PC_HISTORIA;
	if (p->n_hist < MODELO_PC_HISTORIA) {
		p->n_hist++;
	}
}

static inline bool modelo_pc_recibir(struct modelo_pc *p, const struct proto_credito *c)
{
	if (c->sesion != p->sesion) {
		p->sincronizado = false;
		return false;
	}
	/* De la más reciente a la más antigua: la secuencia no se repite en la historia. */
	for (uint32_t k = 0; k < p->n_hist; k++) {
		const uint32_t i = (p->pos + MODELO_PC_HISTORIA - 1u - k) % MODELO_PC_HISTORIA;

		if (p->hist[i].seq == c->ultima_seq) {
			/*
			 * Hasta esa trama la placa aceptó `recibidos` bytes y el PC había
			 * enviado hist[i].enviados: la diferencia traduce un contador al
			 * otro y descuenta el audio que se perdió en el camino.
			 */
			p->ajuste = c->recibidos - p->hist[i].enviados;
			p->limite = c->limite;
			p->sincronizado = true;
			return true;
		}
	}
	p->sincronizado = false;
	return false;
}

static inline uint32_t modelo_pc_disponible(const struct modelo_pc *p)
{
	int32_t d;

	if (!p->sincronizado) {
		return 0u;
	}
	d = proto_cred_diferencia(p->limite, p->enviados + p->ajuste);
	return (d > 0) ? (uint32_t)d : 0u;
}

#endif /* PRUEBAS_MODELO_PC_H_ */
