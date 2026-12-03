/* Enlace con el PC por el USB nativo (clase CDC ACM propia, ver enlace_usb.c). */
#ifndef ENLACE_USB_H_
#define ENLACE_USB_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <zephyr/kernel.h>

/* VID de pruebas del proyecto Zephyr y un PID propio: solo para desarrollo. */
#define ENLACE_USB_VID 0x2FE3
#define ENLACE_USB_PID 0x00D5

/* Recibe los bytes tal cual llegaron por USB. Corre en el hilo de la pila USB. */
typedef void (*enlace_usb_rx_t)(const uint8_t *datos, size_t n);

int enlace_usb_iniciar(enlace_usb_rx_t al_recibir);
/* Envía hasta 1024 B al PC. Espera un hueco en la cola hasta 'espera'. */
int enlace_usb_enviar(const uint8_t *datos, size_t n, k_timeout_t espera);
bool enlace_usb_conectado(void);

#endif
