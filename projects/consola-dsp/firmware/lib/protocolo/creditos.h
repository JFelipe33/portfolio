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
 * 2^31 bytes, y el búfer tiene 103 680.
 *
 * Aquí está el lado de la placa, proto_credito_placa(). El lado del PC está en la
 * aplicación C# (CreditosPc.cs); las pruebas en C usan un modelo del PC propio
 * (tests/protocolo/modelo_pc.h).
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

#endif /* CONSOLA_CREDITOS_H_ */
