# Lista única de baterías de prueba de firmware/lib.
#
# La incluyen los dos niveles: tests/CMakeLists.txt (gcc del PC) y las suites ztest
# (tests/ztest/lib, en native_sim). Un módulo nuevo agrega aquí su archivo de casos y
# queda probado en los dos niveles sin tocar nada más.
#
# Define:
#   PRUEBAS_DIR           raíz de tests/ (los #include van relativos a ella)
#   PRUEBAS_BATERIAS      archivos de casos
#   PRUEBAS_GENERADO_DIR  carpeta de los archivos generados al configurar (va en los
#                         #include): vectores_protocolo.inc, la transcripción a C de
#                         los vectores dorados tests/vectores/*.json
#
# Requiere un intérprete de Python: PYTHON_EXECUTABLE (lo define Zephyr) o
# Python3_EXECUTABLE (find_package(Python3) antes de incluir este archivo).

set(PRUEBAS_DIR ${CMAKE_CURRENT_LIST_DIR})

set(PRUEBAS_BATERIAS
  ${PRUEBAS_DIR}/config/casos_config.c
  ${PRUEBAS_DIR}/ringbuf/casos_ringbuf.c
  ${PRUEBAS_DIR}/dsp/casos_dsp.c
  ${PRUEBAS_DIR}/dsp/casos_audio.c
  ${PRUEBAS_DIR}/dsp/casos_bancos.c
  ${PRUEBAS_DIR}/protocolo/casos_protocolo.c
  ${PRUEBAS_DIR}/protocolo/casos_vectores.c
  ${PRUEBAS_DIR}/protocolo/casos_despacho.c
)

# ---- Vectores dorados del protocolo -------------------------------------------------
# Se transcriben al configurar; si cambia un JSON o el script, CMake vuelve a configurar.
set(PRUEBAS_GENERADO_DIR ${CMAKE_BINARY_DIR}/generado)
if(PYTHON_EXECUTABLE)
  set(PRUEBAS_PYTHON ${PYTHON_EXECUTABLE})
elseif(Python3_EXECUTABLE)
  set(PRUEBAS_PYTHON ${Python3_EXECUTABLE})
else()
  message(FATAL_ERROR "baterias.cmake necesita Python para transcribir los vectores dorados")
endif()
file(GLOB PRUEBAS_VECTORES_JSON ${PRUEBAS_DIR}/vectores/*.json)
if(NOT PRUEBAS_VECTORES_JSON)
  message(FATAL_ERROR "faltan los vectores dorados en ${PRUEBAS_DIR}/vectores")
endif()
execute_process(
  COMMAND ${PRUEBAS_PYTHON} ${PRUEBAS_DIR}/protocolo/vectores_a_c.py ${PRUEBAS_DIR}/vectores
          ${PRUEBAS_GENERADO_DIR}/vectores_protocolo.inc
  RESULT_VARIABLE PRUEBAS_VECTORES_RC)
if(NOT PRUEBAS_VECTORES_RC EQUAL 0)
  message(FATAL_ERROR "vectores_a_c.py falló (${PRUEBAS_VECTORES_RC})")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
  ${PRUEBAS_VECTORES_JSON} ${PRUEBAS_DIR}/protocolo/vectores_a_c.py)
