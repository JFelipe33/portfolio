# Matriz de verificación

Cada prueba se relaciona con los requisitos del [análisis de requerimientos](../2-analisis-de-requerimientos/) y tiene su evidencia en [`evidencia/`](evidencia/), organizada por área. La implementación y las pruebas se hicieron entre todos los integrantes del equipo.

**Tipos de prueba:**
- **U:** unitaria. Corre en el PC y en la Raspberry.
- **I:** integración entre componentes.
- **S:** integración de sistema con el hardware completo. Aquí están el bring-up y el factory reset.

**Estados:**
- **Aprobada:** la prueba se ejecutó y cumple el criterio, con evidencia guardada.
- **Reportada:** el equipo ejecutó la prueba y confirmó el resultado; no se guardó un registro.
- **Programada:** la prueba está definida y se ejecutará en la siguiente etapa.

## Pruebas unitarias

| ID | Req. | Qué se comprueba | Herramienta | Resultado | Implementa | Prueba | Estado | Evidencia |
|---|---|---|---|---|---|---|---|---|
| U-01 | RF-05 | Decodificador CBOR con los vectores del contrato y cargas malformadas | minitest + Valgrind | 7 pruebas, 68 comprobaciones, 0 fallas | Equipo | Equipo | Aprobada | [wsl](evidencia/05-servicio-apisensd/2026-11-27_U-01_02_03_05_wsl.log), [pi](evidencia/05-servicio-apisensd/2026-11-27_U-01_02_03_05_pi.log) |
| U-02 | RF-12 | Validación de rango, frescura y estado del nodo | minitest + Valgrind | 5 pruebas, 45 comprobaciones, 0 fallas | Equipo | Equipo | Aprobada | ídem |
| U-03 | RF-13 | Reglas de alerta: umbral, histéresis y tasa de cambio | minitest + Valgrind | 8 pruebas, 387 comprobaciones, 0 fallas | Equipo | Equipo | Aprobada | ídem |
| U-04 | RF-02, RF-12, RF-16 | Peso desde lecturas crudas, estabilidad del cero y detección de HX711 ausente (firmware del nodo) | ztest (Zephyr, `native_sim`) | 16 pruebas, 0 fallas | Equipo | Equipo | Aprobada | [log](evidencia/02-peso/2026-12-01_integracion_U-01_a_U-12_y_U-04.log) |
| U-05 | RF-09, RF-10 | Configuración del kit y del usuario, bandera de equipo configurado y borrado del reset | minitest + Valgrind | 9 pruebas, 71 comprobaciones, 0 fallas | Equipo | Equipo | Aprobada | [log](evidencia/02-peso/2026-12-01_integracion_U-01_a_U-12_y_U-04.log) |
| U-06 | RF-06, RF-14 | SQLite: inserción, consulta, transacciones, comprobación de escritura y orden por hora | minitest + Valgrind | 6 pruebas, 48 comprobaciones, 0 fallas, sin fugas | Equipo | Equipo | Aprobada | [log](evidencia/08-bring-up/2026-11-27_correccion_autoprueba.log) |
| U-07 | RF-07 | Servidor HTTP: peticiones, consultas, JSON, archivos estáticos, POST, cabeceras y redirecciones | minitest + Valgrind | 7 pruebas, 108 comprobaciones, 0 fallas | Equipo | Equipo | Aprobada | [log](evidencia/06-web-led-alertas/2026-11-27_U-07_valgrind_apisensd_web.log) |
| U-08 | RF-11 | Métricas leídas de `/proc` y `/sys` | minitest + Valgrind | 6 pruebas, 55 comprobaciones, 0 fallas | Equipo | Equipo | Aprobada | [log](evidencia/07-instrumentacion/2026-11-27_U-08_valgrind_apisensd_metricas.log) |
| U-09 | RNF-06 | PIN del técnico: sesión, intentos fallidos, bloqueo tras 5 errores | minitest + Valgrind | 5 pruebas, 48 comprobaciones, 0 fallas | Equipo | Equipo | Aprobada | [log](evidencia/08-bring-up/2026-11-27_tras_S-01_pruebas_pi.log) |
| U-10 | RF-07, RF-09, RF-16 | Rutas web: portal cautivo, rutas del técnico, avisos (incluido un sensor sin conexión), cambio de clave Wi-Fi y pedidos de calibración | minitest + Valgrind | 9 pruebas, 91 comprobaciones, 0 fallas | Equipo | Equipo | Aprobada | [log](evidencia/10-robustez/2026-12-02_tema4_pruebas_U-10.log) |
| U-11 | RNF-01 | Avisos de estado y watchdog de systemd | minitest | 4 pruebas, 17 comprobaciones, 0 fallas | Equipo | Equipo | Aprobada | [log](evidencia/10-robustez/2026-11-27_watchdog_systemd.log) |
| U-12 | RF-13, RF-16 | Estabilidad de lecturas, calibración y avisos de peso: cambio brusco (se ignoran el aumento gradual, los picos cortos y los datos perdidos) y exceso de peso | minitest + Valgrind | 13 pruebas, 73 comprobaciones, 0 fallas | Equipo | Equipo | Aprobada | [log](evidencia/02-peso/2026-12-02_pi_pruebas_E8.log) |

## Pruebas de integración

| ID | Req. | Qué se comprueba | Herramienta | Resultado | Implementa | Prueba | Estado | Evidencia |
|---|---|---|---|---|---|---|---|---|
| I-01 | RF-01, RF-12 | DS18B20 → nodo → CoAP: exactitud y desconexión del sensor | Termómetro de referencia, consola del nodo, cliente CoAP | Diferencia máxima 0,28 °C (criterio ±0,5 °C). Sin sensor, el nodo responde `5.03` y se recupera solo al reconectarlo | Equipo | Equipo | Aprobada | [exactitud](evidencia/01-temperatura/2026-11-25_I-01_exactitud_resultado.csv), [desconexión](evidencia/01-temperatura/2026-11-25_I-01_desconexion.log), [desde la Pi](evidencia/04-extremo-a-extremo/2026-11-27_I-01_503_desde_pi.log) |
| I-02 | RF-02 | Celda + HX711 → nodo con 3 masas conocidas × 5 colocaciones | Masas pesadas en balanza de referencia, consola del nodo | Peor error 36,0 g (criterio ±50 g). La calibración se conserva tras reiniciar | Equipo | Equipo | Aprobada | [datos](evidencia/02-peso/2026-11-30_I-02.csv), [resumen](evidencia/02-peso/2026-11-30_I-02_resumen.csv), [reinicio](evidencia/02-peso/2026-11-30_tara_tras_reinicio.log) |
| I-03 | RF-03 | Raspberry ↔ RCP por UART (Spinel) | `otbr-agent`, `ot-ctl` | Enlace estable durante 5 min sin errores; versión del RCP reconocida | Equipo | Equipo | Aprobada | [agente](evidencia/03-raspberry-rcp/2026-11-27_I-03_otbr_agent.log), [ot-ctl](evidencia/03-raspberry-rcp/2026-11-27_I-03_ot-ctl.log) |
| I-04 | RF-04 | Nodos en la red Thread y ping IPv6 | `ot-ctl`, `ping` | 10/10 respuestas, 20,7 ms en promedio | Equipo | Equipo | Aprobada | [log](evidencia/04-extremo-a-extremo/2026-11-27_I-04_y_GET_desde_pi.log) |
| I-05 | RF-05, RF-06 | Sensor → Thread → `apisensd` → SQLite → web | `journalctl`, `sqlite3`, API web | Temperatura y peso llegan cifrados y se guardan; el valor de la web coincide con el del nodo (diferencia ≤ 1,7 g) | Equipo | Equipo | Aprobada | [servicio](evidencia/05-servicio-apisensd/2026-11-27_apisensd_alerta_caida_sigterm.log), [peso](evidencia/02-peso/2026-12-01_E4_tres_estados.csv) |
| I-06 | RF-07, RF-08 | Web desde un celular y LED de aviso en el nodo | Navegador, observación del LED | La página carga en el celular; el LED parpadea en rojo con el aviso y vuelve a su color al terminar | Equipo | Equipo | Aprobada | [log](evidencia/06-web-led-alertas/2026-11-27_PUT_act_alert.log), [captura](evidencia/06-web-led-alertas/2026-11-27_web_celular_arriba.jpg) |
| I-07 | RF-11, RNF-02 | Métricas de la web comparadas con las del sistema y costo del muestreo | `top`, `free`, `df`, `ip`, `ss`, `strace` | Valores dentro de la tolerancia definida; el muestreo usa 0,105 % de un núcleo | Equipo | Equipo | Aprobada | [comparación](evidencia/07-instrumentacion/2026-11-27_I-07_comparacion.log), [costo](evidencia/07-instrumentacion/2026-11-27_TBD-06_tras_optimizar.log), [strace](evidencia/07-instrumentacion/2026-11-27_strace_perfil_apisensd.log) |
| I-08 | RNF-06 | Clave DTLS correcta conecta; clave incorrecta es rechazada sin detener el servicio | Logs del nodo y de `apisensd` | Con la clave incorrecta no hay datos y el servicio sigue leyendo los demás nodos | Equipo | Equipo | Aprobada | [log](evidencia/05-servicio-apisensd/2026-11-27_I-08_con_servicio_y_recursos.log) |
| I-09 | RF-16 | «Ajustar cero» desde la web: guardado, cancelación, lectura inestable y corte de comunicación | Navegador, consola del nodo, `journalctl` | Guarda solo con lectura estable; cancelar o una lectura inestable conservan el cero anterior; tras un corte, el nodo termina el ajuste y la Raspberry lo confirma al reconectar | Equipo | Equipo | Aprobada | [corte](evidencia/02-peso/2026-12-01_E5_corte_comunicacion.log), [inestable](evidencia/02-peso/2026-12-01_E5_inestable.log), [persistencia](evidencia/02-peso/2026-12-01_E5_persistencia_reinicio.log) |
| I-10 | RF-16 | Calibración desde la web (Modo Usuario) y prueba de precisión (Modo Desarrollador) | Navegador, masas conocidas, informe CSV | Calibración guardada y recuperada tras reiniciar; un mensaje inválido es rechazado y conserva la calibración activa; error medio de 0,6 g con 806 g y de 5,4 g con 687 g | Equipo | Equipo | Aprobada | [usuario](evidencia/02-peso/2026-12-01_E6_usuario_recorrido2_seguimiento.log), [persistencia](evidencia/02-peso/2026-12-01_E6_usuario_persistencia_reinicio.log), [precisión](evidencia/02-peso/2026-12-01_E6_desarrollador_precision.csv) |
| I-11 | RF-13 | Peso de referencia de la colmena y aviso de cambio de peso | Navegador, `journalctl` | Aviso al retirar carga durante más de 60 s; se rearma al volver; la referencia se recupera al reiniciar `apisensd` | Equipo | Equipo | Aprobada | [log 1](evidencia/02-peso/2026-12-01_E6_referencia_seguimiento.log), [log 2](evidencia/02-peso/2026-12-01_E6_referencia_seguimiento2.log) |
| I-12 | RF-13 | Avisos «cambio brusco de peso» y «exceso de peso» con la báscula y masas conocidas | Navegador | El aviso aparece al poner una masa y se normaliza al retirarla | Equipo | Equipo | Reportada | — |

## Pruebas de sistema (incluye bring-up y factory reset)

| ID | Req. | Qué se comprueba | Herramienta | Resultado | Implementa | Prueba | Estado | Evidencia |
|---|---|---|---|---|---|---|---|---|
| S-01 | RF-09, RNF-08 | **Bring-up:** un usuario sin conocimientos técnicos deja el equipo operando solo con el manual y su celular | Manual, celular, `journalctl` | El usuario terminó el asistente sin ayuda. Sus observaciones llevaron a la vista del apicultor, el portal cautivo y la clave Wi-Fi propia, verificados después con tres celulares a la vez | Equipo | Equipo | Aprobada | [S-01](evidencia/08-bring-up/2026-11-27_S-01_primera_persona.log), [portal](evidencia/08-bring-up/2026-11-27_portal_varios_celulares.log), [red al arranque](evidencia/08-bring-up/2026-11-27_AP_al_arranque.log) |
| S-02 | RF-10 | **Factory reset** desde la web, 3 veces seguidas | Navegador, `journalctl`, `sqlite3` | 3/3: el equipo vuelve al modo instalación con la base vacía, la red regresa a la clave de la etiqueta y el acceso se mantiene | Equipo | Equipo | Aprobada | [servicio real](evidencia/09-factory-reset/2026-11-27_S-02_servicio_real.log), [con Valgrind](evidencia/09-factory-reset/2026-11-27_S-02_instancia_prueba.log) |
| S-03 | RNF-01, RF-06 | Reinicio del servicio (`kill -9` y proceso congelado) y arranque en frío | `systemctl`, `journalctl`, `systemd-analyze` | Servicio activo de nuevo en unos 2 s (criterio ≤ 5 s); el watchdog reinicia un proceso congelado; tras desconectar y reconectar la energía, todo arranca solo y hay datos a los 20 s. Repetida con la versión final: 2,7 s tras `kill -9`; tras un corte de energía, los dos nodos con datos 51 s después de arrancar el servicio | Equipo | Equipo | Aprobada | [kill -9](evidencia/05-servicio-apisensd/2026-11-27_servicio_instalado_y_kill9.log), [versión final](evidencia/10-robustez/2026-12-02_S-03_kill9_y_reinicio.log), [corte de energía](evidencia/10-robustez/2026-12-02_corte_energia_DS18B20_y_hora.log), [watchdog](evidencia/10-robustez/2026-11-27_watchdog_systemd.log), [arranque en frío](evidencia/02-peso/2026-12-01_E6_arranque_en_frio.log), [arranque](evidencia/10-robustez/2026-11-27_arranque_ordenado.log) |
| S-04 | RNF-05 | Detener un nodo o reiniciar la Raspberry y medir el tiempo hasta tener datos frescos | `esptool`, web, `systemctl` | Nodo de peso detenido 60 s (firmware parado, radio apagada): la web lo marca «sin conexión» a los 19 s y vuelve a tener datos 10 a 12 s después de que el nodo arranca. Raspberry reiniciada: datos de los dos nodos a los 58 s (criterio ≤ 120 s) | Equipo | Equipo | Aprobada | [nodo](evidencia/10-robustez/2026-12-02_S-05_nodo_caido_web.log), [Raspberry](evidencia/10-robustez/2026-12-02_S-03_kill9_y_reinicio.log) |
| S-05 | RF-12 | Sensor desconectado y nodo inalcanzable | Consola del nodo, web, `journalctl` | DS18B20 y HX711 desconectados se detectan como falla y no publican datos falsos; un nodo fuera de la red pasa a «inalcanzable», la web sigue respondiendo y el apicultor ve en sus avisos «Sensor de peso sin conexión» y «de nuevo conectado», o «Sensor de temperatura sin medición» al soltar el DATA del DS18B20 | Equipo | Equipo | Aprobada | [web](evidencia/10-robustez/2026-12-02_S-05_nodo_caido_web.log), [captura](evidencia/10-robustez/2026-12-02_S-05_web_nodo_peso_caido.jpg), [DS18B20 en la web](evidencia/10-robustez/2026-12-02_celular_tras_corte_energia.jpg), [DS18B20](evidencia/01-temperatura/2026-11-25_I-01_desconexion.log), [HX711](evidencia/02-peso/2026-12-01_RF12_sensor_ausente.log), [nodo](evidencia/05-servicio-apisensd/2026-11-27_apisensd_alerta_caida_sigterm.log) |
| S-06 | RNF-02, RNF-04, RNF-09 | Recursos en operación continua durante 5 min y memoria con Valgrind | `ps`, `/proc`, Valgrind | Sin reinicios; RSS entre 9,1 y 9,3 MiB; CPU entre 0,13 % y 0,15 %; Valgrind sin fugas | Equipo | Equipo | Aprobada | [prueba continua](evidencia/10-robustez/2026-11-27_soak_5min.csv), [Valgrind](evidencia/08-bring-up/2026-11-27_valgrind_asistente.log) |
| S-07 | RNF-03, RF-14 | Operación y hora correctas sin Internet ni Wi-Fi del sitio, tras reiniciar | Celular en la red propia, `timedatectl` | Tras un corte de energía y 9 min sin red externa, la página funcionó en el celular con datos y avisos. La Raspberry arrancó con la última hora guardada (9 min atrasada); al abrir la página toma la hora del celular y queda igual a la del PC, sin sincronización por red | Equipo | Equipo | Aprobada | [log](evidencia/10-robustez/2026-12-02_corte_energia_DS18B20_y_hora.log), [captura](evidencia/10-robustez/2026-12-02_celular_tras_corte_energia.jpg) |
| S-08 | RF-15 | Carcasa: acceso a USB, LED visible y cables protegidos | Inspección visual | Acceso a los USB, LED de los nodos visible y cables del sensor protegidos | Equipo | Equipo | Reportada | — |

## Herramientas de inspección

| Herramienta | Uso |
|---|---|
| minitest (`4-firmware/raspberry/apisensd/tests/minitest.h`) | Framework mínimo de pruebas en C, propio del proyecto, para los módulos de `apisensd` |
| ztest (Zephyr) | Pruebas unitarias del firmware de peso en `native_sim`, sin hardware |
| Valgrind memcheck | Fugas y accesos inválidos de memoria en las pruebas y en `apisensd` en ejecución |
| AddressSanitizer / UBSan | Compilación de las pruebas en el PC con detección de errores de memoria y comportamiento indefinido |
| `strace` | Perfil de llamadas al sistema del servicio. Se usó para reducir el costo del muestreo de métricas y confirmar las escrituras de SQLite. Se eligió en lugar de SystemTap porque la imagen de la Raspberry no trae símbolos de depuración del kernel y `strace` cubre el análisis de un solo proceso |
| `systemctl`, `journalctl`, `systemd-analyze` | Estado de los servicios, registro de eventos y tiempos de arranque |
| `ot-ctl`, `ping`, cliente CoAP | Estado de la red Thread y consultas directas a los nodos |
| `top`, `free`, `df`, `ip -s link`, `ss` | Referencia para comparar la instrumentación de la web |
| `sqlite3` | Contenido de la base de datos tras las pruebas |
| Termómetro, balanza de referencia y masas conocidas | Exactitud de temperatura y peso |

Los comandos para ejecutar las pruebas unitarias están en [4-firmware](../4-firmware/).
