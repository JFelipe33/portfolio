# Imagen del APPCPU: se compila primero porque el PROCPU necesita su dirección de carga
# (igual que firmware/amp_node/app_procpu/sysbuild.cmake del curso).
ExternalZephyrProject_Add(
	APPLICATION app_appcpu
	SOURCE_DIR ${APP_DIR}/../app_appcpu
	BOARD esp32s3_devkitc/esp32s3/appcpu
)
add_dependencies(${DEFAULT_IMAGE} app_appcpu)
sysbuild_add_dependencies(CONFIGURE ${DEFAULT_IMAGE} app_appcpu)

if(SB_CONFIG_BOOTLOADER_MCUBOOT)
	sysbuild_add_dependencies(FLASH app_appcpu mcuboot)
endif()

# La forma de la memoria compartida depende de esta opción: la misma en las dos imágenes.
foreach(imagen ${DEFAULT_IMAGE} app_appcpu)
	set_config_bool(${imagen} CONFIG_CONSOLA_DSP_FLOAT "${SB_CONFIG_CONSOLA_DSP_FLOAT}")
endforeach()

# En float, gcc emite instrucciones de la FPU de simple precisión (no la emula): el
# APPCPU necesita la FPU habilitada y sus registros guardados en el cambio de contexto.
# El PROCPU no la usa (eq_coef calcula en double, por software).
set_config_bool(app_appcpu CONFIG_FPU "${SB_CONFIG_CONSOLA_DSP_FLOAT}")
set_config_bool(app_appcpu CONFIG_FPU_SHARING "${SB_CONFIG_CONSOLA_DSP_FLOAT}")
