# Imagen del APPCPU: la ruta dura del audio (I2S, cadena de lib/dsp, XSMT, watchdog).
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
  add_dependencies(app i2s_iram)
endif()
