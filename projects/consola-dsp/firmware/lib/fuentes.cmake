# Lista única de fuentes de la biblioteca portable.
#
# La incluyen las pruebas con gcc (tests/CMakeLists.txt), las suites ztest, y más
# adelante el firmware y el simulador. Así un módulo nuevo se agrega en un solo
# lugar y todos compilan exactamente las mismas fuentes.
#
# Define:
#   CONSOLA_LIB_DIR       raíz de la biblioteca (los #include van relativos a ella:
#                         "config/consola_config.h", "ringbuf/ringbuf.h")
#   CONSOLA_LIB_FUENTES   archivos .c
#
# eq_coef usa libm (sin, cos, pow); quien enlace la biblioteca fuera de Zephyr debe
# agregar la biblioteca matemática (`m`). dsp.c no la usa (ruta dura); generador.c solo al iniciar.

set(CONSOLA_LIB_DIR ${CMAKE_CURRENT_LIST_DIR})

set(CONSOLA_LIB_FUENTES
  ${CONSOLA_LIB_DIR}/config/consola_config.c
  ${CONSOLA_LIB_DIR}/ringbuf/ringbuf.c
  ${CONSOLA_LIB_DIR}/dsp/dsp.c
  ${CONSOLA_LIB_DIR}/dsp/generador.c
  ${CONSOLA_LIB_DIR}/dsp/ciclo.c
  ${CONSOLA_LIB_DIR}/eq_coef/eq_coef.c
  ${CONSOLA_LIB_DIR}/eq_coef/presets.c
  ${CONSOLA_LIB_DIR}/protocolo/crc16.c
  ${CONSOLA_LIB_DIR}/protocolo/cobs.c
  ${CONSOLA_LIB_DIR}/protocolo/protocolo.c
  ${CONSOLA_LIB_DIR}/protocolo/creditos.c
  ${CONSOLA_LIB_DIR}/protocolo/despacho.c
)
