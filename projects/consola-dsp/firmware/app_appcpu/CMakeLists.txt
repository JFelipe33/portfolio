# Imagen del APPCPU: la ruta dura del audio (I2S, cadena de lib/dsp, watchdog).
cmake_minimum_required(VERSION 3.20.0)

set(CONSOLA_FW ${CMAKE_CURRENT_LIST_DIR}/..)
list(APPEND EXTRA_DTC_OVERLAY_FILE ${CONSOLA_FW}/boards/esp32s3_devkitc_appcpu.overlay)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(app_appcpu)

include(${CONSOLA_FW}/lib/fuentes.cmake)

# Solo lo que usa la ruta dura: sin protocolo ni eq_coef (los coeficientes llegan hechos).
target_sources(app PRIVATE
  src/main.c
  src/audio.c
  src/seguridad.c
  ${CONSOLA_LIB_DIR}/config/consola_config.c
  ${CONSOLA_LIB_DIR}/ringbuf/ringbuf.c
  ${CONSOLA_LIB_DIR}/dsp/dsp.c
  ${CONSOLA_LIB_DIR}/dsp/generador.c
  ${CONSOLA_LIB_DIR}/dsp/ciclo.c
)
target_include_directories(app PRIVATE src ${CONSOLA_FW}/common ${CONSOLA_LIB_DIR})
# CONSOLA_RUTA_DURA (IRAM con CONFIG_APP_HARD_PATH_IRAM) también para las fuentes de lib/.
target_compile_options(app PRIVATE "SHELL:-include ${CMAKE_CURRENT_LIST_DIR}/src/ruta_dura.h")

zephyr_linker_sources(SECTIONS ${CONSOLA_FW}/common/compartida.ld)

# Con CONFIG_APP_HARD_PATH_IRAM (prj.conf), i2s_esp32_write (lo llama el audio cada bloque) también a IRAM. El SoC
# no admite zephyr_code_relocate y el linker del APPCPU no tiene ganchos en .iram0.text,
# pero sí lleva *(.iram1.*) a IRAM: se renombran sus secciones en la biblioteca del
# driver (-ffunction-sections les da nombre propio). El resto del driver que corre en
# el bloque (callbacks del DMA y del I2S) ya es IRAM_ATTR; el núcleo ya está en IRAM.
if(CONFIG_APP_HARD_PATH_IRAM)
  # Probado con Zephyr bf226c622b16 (i2s_esp32.c compilado con -ffunction-sections):
  # si el driver cambia de nombres, scripts/comprobar_iram.py (etapa firmware de
  # verificar_todo.py) falla porque i2s_esp32_write queda fuera de IRAM.
  # Un objetivo propio: add_custom_command(TARGET) no admite objetivos de otra carpeta.
  # Corre después de compilar el driver y antes de enlazar (app depende de él).
  add_custom_target(i2s_iram
    COMMAND ${CMAKE_OBJCOPY}
      --rename-section .text.i2s_esp32_write=.iram1.i2s_esp32_write
      --rename-section .literal.i2s_esp32_write=.iram1.literal.i2s_esp32_write
      $<TARGET_FILE:drivers__i2s>
    COMMENT "i2s_esp32_write a IRAM (CONFIG_APP_HARD_PATH_IRAM)")
  add_dependencies(i2s_iram drivers__i2s)

  # La ISR del GDMA (i2s_esp32_tx_callback -> i2s_esp32_tx_compl_transfer) recarga el
  # siguiente bloque I2S cada 10 ms con solo ~83 us de FIFO a 96 kHz. Sus llamadas al
  # driver DMA, cache y HAL GDMA tambien deben vivir en IRAM para no disputar la cache
  # compartida de flash cuando el PROCPU recalcula filtros.
  add_custom_target(dma_iram
    COMMAND ${CMAKE_OBJCOPY}
      --rename-section .text.dma_esp32_reload=.iram1.dma_esp32_reload
      --rename-section .literal.dma_esp32_reload=.iram1.literal.dma_esp32_reload
      --rename-section .text.dma_esp32_start=.iram1.dma_esp32_start
      --rename-section .literal.dma_esp32_start=.iram1.literal.dma_esp32_start
      --rename-section .text.dma_esp32_cache_flush_data=.iram1.dma_esp32_cache_flush_data
      --rename-section .literal.dma_esp32_cache_flush_data=.iram1.literal.dma_esp32_cache_flush_data
      --rename-section .text.dma_esp32_cache_invd_data=.iram1.dma_esp32_cache_invd_data
      --rename-section .literal.dma_esp32_cache_invd_data=.iram1.literal.dma_esp32_cache_invd_data
      $<TARGET_FILE:drivers__dma>
    COMMAND ${CMAKE_OBJCOPY}
      --rename-section .text.cache_data_flush_range=.iram1.cache_data_flush_range
      --rename-section .literal.cache_data_flush_range=.iram1.literal.cache_data_flush_range
      --rename-section .text.cache_data_invd_range=.iram1.cache_data_invd_range
      --rename-section .literal.cache_data_invd_range=.iram1.literal.cache_data_invd_range
      $<TARGET_FILE:drivers__cache>
    COMMAND ${CMAKE_OBJCOPY}
      --rename-section .text.gdma_hal_read_intr_status=.iram1.gdma_hal_read_intr_status
      --rename-section .literal.gdma_hal_read_intr_status=.iram1.literal.gdma_hal_read_intr_status
      --rename-section .text.gdma_hal_clear_intr=.iram1.gdma_hal_clear_intr
      --rename-section .literal.gdma_hal_clear_intr=.iram1.literal.gdma_hal_clear_intr
      --rename-section .text.gdma_hal_reset=.iram1.gdma_hal_reset
      --rename-section .literal.gdma_hal_reset=.iram1.literal.gdma_hal_reset
      --rename-section .text.gdma_hal_enable_intr=.iram1.gdma_hal_enable_intr
      --rename-section .literal.gdma_hal_enable_intr=.iram1.literal.gdma_hal_enable_intr
      --rename-section .text.gdma_hal_start_with_desc=.iram1.gdma_hal_start_with_desc
      --rename-section .literal.gdma_hal_start_with_desc=.iram1.literal.gdma_hal_start_with_desc
      --rename-section .text.gdma_ahb_hal_read_intr_status=.iram1.gdma_ahb_hal_read_intr_status
      --rename-section .literal.gdma_ahb_hal_read_intr_status=.iram1.literal.gdma_ahb_hal_read_intr_status
      --rename-section .text.gdma_ahb_hal_clear_intr=.iram1.gdma_ahb_hal_clear_intr
      --rename-section .literal.gdma_ahb_hal_clear_intr=.iram1.literal.gdma_ahb_hal_clear_intr
      --rename-section .text.gdma_ahb_hal_reset=.iram1.gdma_ahb_hal_reset
      --rename-section .literal.gdma_ahb_hal_reset=.iram1.literal.gdma_ahb_hal_reset
      --rename-section .text.gdma_ahb_hal_enable_intr=.iram1.gdma_ahb_hal_enable_intr
      --rename-section .literal.gdma_ahb_hal_enable_intr=.iram1.literal.gdma_ahb_hal_enable_intr
      --rename-section .text.gdma_ahb_hal_start_with_desc=.iram1.gdma_ahb_hal_start_with_desc
      --rename-section .literal.gdma_ahb_hal_start_with_desc=.iram1.literal.gdma_ahb_hal_start_with_desc
      $<TARGET_FILE:zephyr>
    COMMENT "Ruta ISR GDMA/I2S a IRAM (CONFIG_APP_HARD_PATH_IRAM)")
  add_dependencies(dma_iram drivers__dma drivers__cache zephyr)
  add_dependencies(app i2s_iram dma_iram)
endif()
