/*
 * Batería de consola_config.h: que los valores derivados salgan de los primarios y que
 * la tabla de bandas sea coherente.
 *
 * No se comparan las cifras del diseño (5760 B, 10 ms) como constantes: cambiar la
 * configuración no debe obligar a tocar las pruebas. Lo que se comprueba son las
 * relaciones, que valen para cualquier configuración válida.
 */

#include "comun/prueba.h"
#include "config/consola_config.h"

#include <stddef.h>
#include <stdint.h>

SUITE(config);

PRUEBA(config, bloque_derivado_de_primarios)
{
	VERIFICAR_IGUAL(CONSOLA_BYTES_POR_BLOQUE,
			CONSOLA_MUESTRAS_POR_BLOQUE * CONSOLA_CANALES * CONSOLA_BYTES_POR_MUESTRA);
	VERIFICAR_IGUAL(CONSOLA_BUFER_BYTES, CONSOLA_BUFER_BLOQUES * CONSOLA_BYTES_POR_BLOQUE);
	/* Un bloque es un número entero de tramas estéreo de 24 bits. */
	VERIFICAR_IGUAL(CONSOLA_BYTES_POR_BLOQUE % (CONSOLA_CANALES * CONSOLA_BYTES_POR_MUESTRA),
			0);
}

PRUEBA(config, periodo_del_bloque)
{
	/* periodo × fs ≈ muestras × 10^6, con error menor que un fs (redondeo hacia abajo). */
	uint64_t producto = (uint64_t)CONSOLA_PERIODO_BLOQUE_US * CONSOLA_FS_HZ;
	uint64_t exacto = (uint64_t)CONSOLA_MUESTRAS_POR_BLOQUE * 1000000u;

	VERIFICAR(producto <= exacto);
	VERIFICAR(exacto - producto < CONSOLA_FS_HZ);
}

PRUEBA(config, arranque_a_la_mitad_del_bufer)
{
	VERIFICAR(CONSOLA_ARRANQUE_BLOQUES * 2 >= CONSOLA_BUFER_BLOQUES);
	VERIFICAR(CONSOLA_ARRANQUE_BLOQUES < CONSOLA_BUFER_BLOQUES);
}

PRUEBA(config, bandas_en_orden_y_tipos)
{
	VERIFICAR_IGUAL(consola_bandas[0].tipo, CONSOLA_BANDA_SHELF_BAJO);
	VERIFICAR_IGUAL(consola_bandas[CONSOLA_NUM_BANDAS - 1].tipo, CONSOLA_BANDA_SHELF_ALTO);
	for (int i = 1; i < CONSOLA_NUM_BANDAS - 1; i++) {
		VERIFICAR_IGUAL(consola_bandas[i].tipo, CONSOLA_BANDA_PICO);
	}
	for (int i = 1; i < CONSOLA_NUM_BANDAS; i++) {
		/* De graves a agudos. */
		VERIFICAR(consola_bandas[i].f0_def_hz > consola_bandas[i - 1].f0_def_hz);
	}
}

PRUEBA(config, rangos_de_cada_banda)
{
	for (int i = 0; i < CONSOLA_NUM_BANDAS; i++) {
		const struct consola_banda_def *b = &consola_bandas[i];

		VERIFICAR(b->nombre != NULL);
		VERIFICAR(b->f0_min_hz > 0u);
		VERIFICAR(b->f0_min_hz <= b->f0_def_hz);
		VERIFICAR(b->f0_def_hz <= b->f0_max_hz);
		/* Un filtro digital solo puede actuar por debajo de Nyquist. */
		VERIFICAR(2u * b->f0_max_hz < (uint32_t)CONSOLA_FS_HZ);
		VERIFICAR(b->q_min_mil <= b->q_def_mil);
		VERIFICAR(b->q_def_mil <= b->q_max_mil);
		VERIFICAR(b->q_min_mil > 0u);
		if (b->tipo != CONSOLA_BANDA_PICO) {
			/* Los shelf tienen Q fija. */
			VERIFICAR_IGUAL(b->q_min_mil, CONSOLA_Q_SHELF_MIL);
			VERIFICAR_IGUAL(b->q_max_mil, CONSOLA_Q_SHELF_MIL);
		}
	}
}

PRUEBA(config, bloque_cabe_en_buffer_dma)
{
	VERIFICAR(CONSOLA_BYTES_POR_BLOQUE < CONSOLA_ENLACE_RX_BYTES);
}
