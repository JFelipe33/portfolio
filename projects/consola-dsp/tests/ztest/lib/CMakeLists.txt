# Pruebas de firmware/lib como suites ztest (nivel 2), en native_sim.
# Compila exactamente las mismas fuentes y baterías que el nivel gcc (fuentes.cmake y
# baterias.cmake); solo cambian el marco (ztest) y los hilos (de Zephyr).
#   west twister -p native_sim -T consola-dsp/tests

cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(consola_lib_ztest)

include(${CMAKE_CURRENT_LIST_DIR}/../../../firmware/lib/fuentes.cmake)
include(${CMAKE_CURRENT_LIST_DIR}/../../baterias.cmake)

target_sources(app PRIVATE
  ${CONSOLA_LIB_FUENTES}
  ${PRUEBAS_BATERIAS}
  ${PRUEBAS_DIR}/comun/hilos_zephyr.c
)
target_include_directories(app PRIVATE ${CONSOLA_LIB_DIR} ${PRUEBAS_DIR} ${PRUEBAS_GENERADO_DIR})
