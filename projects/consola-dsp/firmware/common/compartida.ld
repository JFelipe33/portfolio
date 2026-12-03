/*
 * Comprobación al enlazar: la memoria de la imagen no pisa la región compartida.
 *
 * La región no se declara en el linker del SoC (no usa LINKER_DT_REGIONS) y en el
 * PROCPU el segmento dram0_0_seg cubre toda la SRAM1, también la del APPCPU. Lo que
 * importa es dónde terminan de verdad los datos de cada imagen:
 *   - PROCPU: IRAM y DRAM van seguidas desde el inicio de SRAM1 y terminan en `_end`;
 *   - APPCPU: ocupa [appcpu_dram_org, appcpu_dram_org + appcpu_dram_len).
 * Lo incluye zephyr_linker_sources(SECTIONS ...) desde el CMakeLists de cada imagen.
 */

#if defined(CONFIG_SOC_ESP32S3_APPCPU)
ASSERT(appcpu_dram_org >= DT_REG_ADDR(DT_NODELABEL(consola_shm)) +
			  DT_REG_SIZE(DT_NODELABEL(consola_shm)) ||
	       appcpu_dram_org + appcpu_dram_len <= DT_REG_ADDR(DT_NODELABEL(consola_shm)),
       "APPCPU: la imagen pisa la memoria compartida consola_shm")
#else
ASSERT(_end <= DT_REG_ADDR(DT_NODELABEL(consola_shm)),
       "PROCPU: los datos de la imagen llegan a la memoria compartida consola_shm")
#endif
