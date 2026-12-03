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
