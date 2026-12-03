/*
 * Reparto del GDMA entre las dos imágenes.
 *
 * El GDMA es uno solo y cada imagen tiene su propio driver: el PROCPU usa el canal 0
 * (UART0, celdas <&dma 0> y <&dma 1>) y el APPCPU el canal 1 (I2S0 TX, celda
 * <&dma 3>). Iniciar el driver en el segundo núcleo no reinicia el módulo: en el
 * ESP32-S3 (sin AXI) dma_esp32_init no llama a gdma_ll_reset_register, y
 * clock_control_on solo habilita el reloj y quita el reset si estaba puesto.
 *
 * Pero cada driver conecta en SU núcleo las interrupciones de TODOS los canales del
 * devicetree, y su ISR lee y borra el estado del canal. La interrupción del canal del
 * otro núcleo llegaría a los dos y el que no es dueño podría borrarla antes de que el
 * dueño la vea. Por eso cada imagen, después de iniciar los drivers, desconecta en su
 * matriz de interrupciones las fuentes del canal ajeno (las manda a la interrupción
 * 6, ETS_INVALID_INUM, la que usa el propio intc_esp32 para "deshabilitada").
 * Comprobado en placa: audio por el I2S y enlace con el PC funcionando a la vez.
 */

#ifndef CONSOLA_GDMA_REPARTO_H_
#define CONSOLA_GDMA_REPARTO_H_

#include <stdint.h>

#include <esp_cpu.h>
#include <esp_rom_sys.h>
#include <zephyr/dt-bindings/interrupt-controller/esp32s3-xtensa-intmux.h>

#define GDMA_CANAL_PROCPU 0u /* UART0 del enlace */
#define GDMA_CANAL_APPCPU 1u /* I2S0 del audio */
#define GDMA_INT_DESCONECTADA 6u

BUILD_ASSERT(DMA_IN_CH1_INTR_SOURCE == DMA_IN_CH0_INTR_SOURCE + 1 &&
		     DMA_OUT_CH1_INTR_SOURCE == DMA_OUT_CH0_INTR_SOURCE + 1,
	     "las fuentes de interrupción del GDMA no son consecutivas");

/* Desconecta en este núcleo las interrupciones (entrada y salida) de un canal ajeno. */
static inline void gdma_soltar_canal(uint32_t canal)
{
	const int nucleo = esp_cpu_get_core_id();

	esp_rom_route_intr_matrix(nucleo, DMA_IN_CH0_INTR_SOURCE + canal, GDMA_INT_DESCONECTADA);
	esp_rom_route_intr_matrix(nucleo, DMA_OUT_CH0_INTR_SOURCE + canal, GDMA_INT_DESCONECTADA);
}

#endif /* CONSOLA_GDMA_REPARTO_H_ */
