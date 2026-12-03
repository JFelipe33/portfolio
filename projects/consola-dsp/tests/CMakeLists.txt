# Pruebas de firmware/lib con gcc del PC (nivel 1). Las ejecuta CTest y, a través de
# él, scripts/verificar_todo.py (etapa "gcc").
#
# La misma batería (baterias.cmake) se compila en varias variantes:
#   pruebas_lib             Q31, -O2, como correría en un programa real
#   pruebas_lib_asan        Q31 con AddressSanitizer + UndefinedBehaviorSanitizer:
#                           accesos fuera de límites, desbordes con signo, alineación
#   pruebas_lib_tsan        Q31 con ThreadSanitizer: carreras de datos en la prueba de
#                           hilos (valida que el orden acquire/release es suficiente)
#   pruebas_lib_float       procesamiento en float (experimento), -O2
#   pruebas_lib_float_asan  float con ASan + UBSan
# Una variante de sanitizador se omite, con aviso, si el compilador no la soporta.
#
# Protocolo (firmware/lib/protocolo): la batería de cada variante incluye casos_vectores.c,
# que compara contra los vectores dorados de tests/vectores (transcritos a C al
# configurar, ver baterias.cmake); protocolo_python prueba la referencia que los genera.
#
# Comparación con la referencia independiente (Python + scipy, tests/ref):
#   exportar_dsp / exportar_dsp_float  escriben los vectores (JSON) en la carpeta de
#                                      compilación
#   referencia_python                  pytest sobre los dos archivos; deja la gráfica
#                                      y el resumen en tests/salidas/
# Los fixtures de CTest fuerzan el orden: pytest corre después de exportar.
#
# Todo con -Wall -Wextra -Werror: una advertencia rompe la compilación (primera
# barrera; verificar_todo.py cuenta además las advertencias del registro).

cmake_minimum_required(VERSION 3.20)
project(consola_dsp_pruebas C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

find_package(Threads REQUIRED)
# El intérprete del entorno virtual del workspace (VIRTUAL_ENV), que tiene numpy y scipy.
# Va antes de baterias.cmake, que lo usa para transcribir los vectores dorados.
set(Python3_FIND_VIRTUALENV FIRST)
find_package(Python3 REQUIRED COMPONENTS Interpreter)

include(${CMAKE_CURRENT_LIST_DIR}/../firmware/lib/fuentes.cmake)
include(${CMAKE_CURRENT_LIST_DIR}/baterias.cmake)
include(CheckCSourceCompiles)

set(AVISOS -Wall -Wextra -Werror -Wpedantic -Wshadow -Wstrict-prototypes
    -Wmissing-prototypes -Wcast-align -Wpointer-arith)

set(FUENTES_PRUEBA
  ${CONSOLA_LIB_FUENTES}
  ${PRUEBAS_BATERIAS}
  ${PRUEBAS_DIR}/marco/marco.c
  ${PRUEBAS_DIR}/comun/hilos_posix.c
)

enable_testing()

# ejecutable(<nombre> <fuentes> <opciones de compilación y enlace>...)
function(ejecutable nombre fuentes)
  add_executable(${nombre} ${fuentes})
  target_include_directories(${nombre} PRIVATE ${CONSOLA_LIB_DIR} ${PRUEBAS_DIR}
                             ${PRUEBAS_GENERADO_DIR})
  target_compile_options(${nombre} PRIVATE ${AVISOS} -g ${ARGN})
  target_link_options(${nombre} PRIVATE ${ARGN})
  # libm: eq_coef (y las pruebas) usan sin, cos y pow.
  target_link_libraries(${nombre} PRIVATE Threads::Threads m)
endfunction()

# variante(<nombre> <opciones>...): la batería completa, registrada en CTest.
function(variante nombre)
  ejecutable(${nombre} "${FUENTES_PRUEBA}" ${ARGN})
  add_test(NAME ${nombre} COMMAND ${nombre})
endfunction()

# soporta(<variable> <opciones>): ¿compila y enlaza un programa con esas opciones?
function(soporta variable opciones)
  set(CMAKE_REQUIRED_FLAGS "${opciones}")
  set(CMAKE_REQUIRED_LINK_OPTIONS "${opciones}")
  check_c_source_compiles("int main(void) { return 0; }" ${variable})
endfunction()

set(FLOAT -DCONSOLA_DSP_FLOAT=1)
set(SAN_DIRECCIONES -fsanitize=address,undefined -fno-sanitize-recover=all
    -fno-omit-frame-pointer)

variante(pruebas_lib -O2)
variante(pruebas_lib_float -O2 ${FLOAT})

soporta(HAY_ASAN "-fsanitize=address,undefined")
if(HAY_ASAN)
  variante(pruebas_lib_asan -O1 ${SAN_DIRECCIONES})
  variante(pruebas_lib_float_asan -O1 ${FLOAT} ${SAN_DIRECCIONES})
else()
  message(STATUS "Sin ASan/UBSan en este compilador: se omiten las variantes _asan")
endif()

soporta(HAY_TSAN "-fsanitize=thread")
if(HAY_TSAN)
  variante(pruebas_lib_tsan -O1 -fsanitize=thread)
  # Cualquier carrera detectada termina el programa con error.
  set_tests_properties(pruebas_lib_tsan PROPERTIES ENVIRONMENT "TSAN_OPTIONS=halt_on_error=1")
else()
  message(STATUS "Sin TSan en este compilador: se omite pruebas_lib_tsan")
endif()

# ---- Comparación con la referencia en Python ---------------------------------------

set(FUENTES_EXPORTAR ${CONSOLA_LIB_FUENTES} ${PRUEBAS_DIR}/dsp/exportar_dsp.c)
set(VECTORES_Q31 ${CMAKE_BINARY_DIR}/vectores_dsp_q31.json)
set(VECTORES_FLOAT ${CMAKE_BINARY_DIR}/vectores_dsp_float.json)

ejecutable(exportar_dsp "${FUENTES_EXPORTAR}" -O2)
ejecutable(exportar_dsp_float "${FUENTES_EXPORTAR}" -O2 ${FLOAT})
add_test(NAME exportar_dsp COMMAND exportar_dsp ${VECTORES_Q31})
add_test(NAME exportar_dsp_float COMMAND exportar_dsp_float ${VECTORES_FLOAT})
set_tests_properties(exportar_dsp exportar_dsp_float PROPERTIES FIXTURES_SETUP vectores_dsp)

add_test(NAME referencia_python
  COMMAND ${Python3_EXECUTABLE} -m pytest -q -p no:cacheprovider ${PRUEBAS_DIR}/ref
          --vectores ${VECTORES_Q31} --vectores ${VECTORES_FLOAT}
          --salidas ${PRUEBAS_DIR}/salidas)
set_tests_properties(referencia_python PROPERTIES FIXTURES_REQUIRED vectores_dsp)

# ---- Protocolo: referencia independiente en Python y vectores dorados ----------------
# La batería C compara contra tests/vectores (casos_vectores.c, en todas las variantes).
# Aquí se prueba la referencia misma (CRC y COBS frente a datos publicados) y que los
# vectores del repositorio son exactamente los que genera, de forma determinista,
# tests/ref_protocolo/generar_vectores.py.
add_test(NAME protocolo_python
  COMMAND ${Python3_EXECUTABLE} -m pytest -q -p no:cacheprovider ${PRUEBAS_DIR}/ref_protocolo)
set_tests_properties(protocolo_python PROPERTIES ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")
