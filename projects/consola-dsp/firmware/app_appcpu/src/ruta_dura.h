/*
 * Se incluye antes de cada fuente de esta imagen (-include en CMakeLists), también de
 * las de lib/: con CONFIG_APP_HARD_PATH_IRAM, CONSOLA_RUTA_DURA pone las funciones marcadas en IRAM
 * (el linker del APPCPU lleva *(.iram1.*) a iram0_1_seg). Sin esa opción queda vacío
 * y la biblioteca usa su valor por omisión (consola_config.h).
 */

#ifndef CONSOLA_RUTA_DURA_H_
#define CONSOLA_RUTA_DURA_H_

#ifdef CONFIG_APP_HARD_PATH_IRAM
#define CONSOLA_RUTA_DURA __attribute__((section(".iram1.consola")))
#else
#define CONSOLA_RUTA_DURA
#endif

#endif /* CONSOLA_RUTA_DURA_H_ */
