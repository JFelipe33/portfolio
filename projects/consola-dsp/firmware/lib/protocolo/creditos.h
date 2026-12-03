/*
 * Control de flujo por créditos acumulados (protocolo.md §7).
 *
 * Por qué acumulados y no "bytes libres": un crédito de bytes libres ignora los bytes
 * que ya van en camino; si el PC lo sumara cada 10 ms desbordaría el búfer, y si lo
 * tomara como saldo, perder uno lo dejaría sin saber cuánto le queda. Aquí la placa
 * envía un límite absoluto en su propio contador de bytes de audio:
 *
 *   límite = bytes consumidos por el APPCPU + capacidad del búfer   (mod 2^32)
 *
 * junto con cuántos bytes de audio aceptó (`recibidos`) hasta la última trama del PC
 * que procesó (`ultima_seq`). El PC sabe cuánto audio envió después de esa trama, así
 * que conoce exactamente cuánto tendrá la placa cuando lleguen los bytes en tránsito y
 * nunca pasa el límite. Un CREDITO perdido no importa: el siguiente lo reemplaza. Una
 * trama de audio perdida tampoco: el siguiente CREDITO la descuenta. Un reinicio de la
 * placa o del PC se detecta por la sesión (CONECTAR).
 *
 * Toda la aritmética es módulo 2^32 y las diferencias se interpretan con signo (ver
 * proto_cred_diferencia): es correcta mientras las distancias reales sean menores que
 * 2^31 bytes, y el búfer tiene 44 100.
 *
 * Lado de la placa: proto_credito_placa(). Lado del PC: struct proto_cred_pc, el
 * algoritmo de referencia que reproduce la aplicación C# (y que las pruebas usan
 * como modelo del PC).
 */

#ifndef CONSOLA_CREDITOS_H_
#define CONSOLA_CREDITOS_H_

#include <stdbool.h>
#include <stdint.h>

#include "protocolo/protocolo.h"
#include "ringbuf/ringbuf.h"

/* a − b como entero con signo, para contadores de 32 bits que dan la vuelta. */
int32_t proto_cred_diferencia(uint32_t a, uint32_t b);

/* ---- Placa -------------------------------------------------------------------------- */

/*
 * Llena el CREDITO a partir de los contadores monótonos del búfer de audio:
 *   recibidos = bloques escritos × bytes por bloque
 *   límite    = (bloques leídos + capacidad) × bytes por bloque
 * (productos módulo 2^32: siguen siendo coherentes cuando los contadores de bloques dan
 * la vuelta). `sesion` y `ultima_seq` los lleva el hilo que recibe las tramas; deben
 * leerse junto con `recibidos` (los tres los escribe ese hilo, que es el productor del
 * búfer), para que `recibidos` cuente exactamente el audio hasta `ultima_seq`.
 */
void proto_credito_placa(const struct consola_rb *rb, uint32_t sesion, uint16_t ultima_seq,
			 struct proto_credito *c);

/* ---- PC (algoritmo de referencia) --------------------------------------------------- */

/*
 * Tramas recordadas: debe cubrir las tramas en tránsito (unas 25 de audio más las de
 * control en 250 ms); con más tramas sin CREDITO de por medio el PC deja de enviar
 * hasta el próximo, que es lo seguro.
 */
#define PROTO_CRED_HISTORIA 128u

struct proto_cred_pc_envio {
	uint16_t seq;
	uint32_t enviados; /* bytes de audio enviados contando esta trama */
};

struct proto_cred_pc {
	uint32_t sesion;   /* la del CONECTAR vigente (≠ 0) */
	uint32_t enviados; /* bytes de audio enviados, en el contador del PC */
	struct proto_cred_pc_envio hist[PROTO_CRED_HISTORIA];
	uint32_t n_hist;   /* entradas válidas */
	uint32_t pos;      /* próxima entrada a escribir */
	bool sincronizado; /* hay un CREDITO válido de esta sesión */
	uint32_t ajuste;   /* contador de la placa = contador del PC + ajuste */
	uint32_t limite;   /* último límite recibido, en el contador de la placa */
};

/*
 * Empieza una sesión (al abrir el enlace o al detectar un reinicio): olvida todo y
 * queda sin crédito hasta el primer CREDITO de esa sesión. Después hay que enviar
 * CONECTAR con la misma `sesion` y registrarlo con proto_cred_pc_enviada().
 * `enviados_inicial` es el valor arbitrario del contador del PC (las pruebas lo ponen
 * cerca de 2^32 para probar la vuelta).
 */
void proto_cred_pc_iniciar(struct proto_cred_pc *p, uint32_t sesion, uint32_t enviados_inicial);

/* Registra una trama enviada (de cualquier tipo). `bytes_audio`: 1764 en AUDIO, 0 en las demás. */
void proto_cred_pc_enviada(struct proto_cred_pc *p, uint16_t seq, uint32_t bytes_audio);

/*
 * Procesa un CREDITO recibido. Devuelve false si no sirve para esta sesión: sesión
 * distinta (la placa se reinició o atiende otra sesión: hay que volver a CONECTAR) o
 * `ultima_seq` que no está en la historia. En ese caso el PC queda sin crédito.
 */
bool proto_cred_pc_recibir(struct proto_cred_pc *p, const struct proto_credito *c);

/* Bytes de audio que el PC puede enviar ahora sin desbordar la placa (0 sin crédito). */
uint32_t proto_cred_pc_disponible(const struct proto_cred_pc *p);

#endif /* CONSOLA_CREDITOS_H_ */
