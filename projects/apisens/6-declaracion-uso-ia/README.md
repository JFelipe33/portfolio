# Declaración de uso de inteligencia artificial

El equipo usó inteligencia artificial como asistente de ingeniería durante todo el proyecto. Las decisiones, la verificación y la responsabilidad del resultado fueron siempre del equipo.

## Mecanismos

| | |
|---|---|
| **Herramienta** | Claude Code (Anthropic), un agente de IA que trabaja desde la terminal del computador |
| **Forma de trabajo** | Conversación en español. El agente leía el código y los documentos del proyecto, proponía cambios, los aplicaba y ejecutaba compilaciones y pruebas en el computador. Con autorización del equipo, también trabajaba en la Raspberry por SSH |
| **Reglas fijadas por el equipo** | Toda acción con privilegios de administrador (`sudo`) y toda acción física la ejecutaba una persona del equipo: cablear, conectar placas, observar el LED o usar el celular. Los cambios de red o de arranque de la Raspberry debían tener un plan de reversión. El agente no podía dar por ocurrido un resultado que no se hubiera observado ni escribir claves en archivos o en la conversación |
| **Registro** | Cada avance quedó anotado en un documento de seguimiento del proyecto, con su estado y su evidencia |

## Momentos y propósitos

| Momento | Propósito |
|---|---|
| Planeación | Organizar los requisitos del enunciado, redactarlos con criterios medibles y proponer el plan de trabajo y la matriz de pruebas |
| Firmware de los nodos | Adaptar los laboratorios del curso a los sensores del proyecto, agregar el LED de aviso y la calibración de la báscula, y diagnosticar fallas de hardware |
| Comunicación Raspberry – microcontrolador | Compilar el Border Router en la Raspberry con poca memoria y encontrar la causa de un fallo de cifrado en el RCP |
| Servicio `apisensd` | Escribir los módulos en C y sus pruebas unitarias |
| Interfaz web | Construir la vista del apicultor, la del técnico, el asistente de instalación y la calibración |
| Bring-up y factory reset | Diseñar la red Wi-Fi propia, el portal cautivo y el borrado con regreso al asistente |
| Instrumentación y robustez | Medir recursos y red, configurar el watchdog de systemd y preparar las pruebas de recuperación |
| Documentación | Ordenar y redactar los entregables a partir de lo que el equipo hizo y verificó |

## Resultados

El trabajo con la IA dio como resultado el código de este repositorio, las pruebas unitarias y los scripts de prueba. También aportó diagnósticos que el equipo comprobó en el hardware:

- El HX711 se apagaba porque el bus SPI dejaba la línea de reloj en alto entre lecturas.
- Con el HX711 desconectado, el driver devolvía ceros que parecían un peso válido.
- El RCP cifraba las tramas de Thread sin clave por una opción de configuración faltante.

Todo lo que aportó la IA pasó por la verificación descrita a continuación.

## Verificación

1. **Revisión en conjunto.** El equipo revisó cada propuesta del agente conversando con él, para entender qué hacía y por qué. Entre todos decidió qué aceptar, qué cambiar y qué recomendaciones seguir, y todos los integrantes estuvieron al tanto de esas decisiones. Varias decisiones de diseño salieron de esa revisión y de lo observado en las pruebas; por ejemplo, separar la vista del apicultor de la del técnico.
2. **Pruebas automáticas.** El código en C se aceptó solo si compilaba sin advertencias (`-Wall -Wextra -Werror`) y pasaba sus pruebas unitarias, también bajo Valgrind y AddressSanitizer. El firmware de peso se probó con ztest.
3. **Pruebas con el hardware real.** Cada función se comprobó en los equipos físicos. Las mediciones se contrastaron con instrumentos de referencia: un termómetro y masas pesadas en una balanza. La instalación, el borrado y la recuperación se probaron con el servicio instalado y con celulares reales.
4. **Evidencia guardada.** Un resultado se dio por bueno solo si quedaba un registro: logs, mediciones o capturas. Esa evidencia está en la [matriz de verificación](../3-matriz-de-verificacion/).
5. **Corrección de los errores de la IA.** Las pruebas también encontraron errores en lo que propuso el agente: una palabra reservada que rompía la regla del firewall, un perfil Wi-Fi que algunos celulares rechazaban y textos de la página que no correspondían al hardware. El equipo los corrigió y volvió a probarlos antes de aceptarlos.
6. **Contraste con fuentes técnicas.** El equipo confirmó lo que proponía el agente con las hojas de datos de los componentes, la documentación de Zephyr y OpenThread, y el material del curso.
