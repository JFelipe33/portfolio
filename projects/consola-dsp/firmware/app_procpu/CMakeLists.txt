# Imagen del PROCPU: enlace con el PC, búfer compartido, coeficientes, presets,
# supervisor y consola. Con --sysbuild compila también la imagen del APPCPU
# (sysbuild.cmake), como firmware/amp_node del curso.
cmake_minimum_required(VERSION 3.20.0)

set(CONSOLA_FW ${CMAKE_CURRENT_LIST_DIR}/..)
# Overlay por núcleo desde firmware/boards: los pines de cada imagen en un solo lugar.
list(APPEND EXTRA_DTC_OVERLAY_FILE ${CONSOLA_FW}/boards/esp32s3_devkitc_procpu.overlay)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(app_procpu)

include(${CONSOLA_FW}/lib/fuentes.cmake)

target_sources(app PRIVATE
  src/main.c
  src/bufer.c
  src/enlace.c
  src/enlace_tx.c
  src/enlace_usb.c
  src/coef.c
  src/presets.c
  src/supervisor.c
  src/consola.c
  ${CONSOLA_LIB_FUENTES}
)
target_include_directories(app PRIVATE src ${CONSOLA_FW}/common ${CONSOLA_LIB_DIR})

# Falla el enlace si los datos de la imagen llegan a la región compartida.
zephyr_linker_sources(SECTIONS ${CONSOLA_FW}/common/compartida.ld)
