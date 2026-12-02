# Declaración de uso de inteligencia artificial

El equipo usó inteligencia artificial como herramienta de apoyo. El diseño del sistema, las decisiones técnicas, el montaje del hardware y las pruebas fueron trabajo del equipo.

## Mecanismo

Se usó **Claude Code** (Anthropic), un asistente de IA que funciona en la terminal del computador. El equipo le planteaba preguntas y tareas concretas en español. El asistente respondía con explicaciones, propuestas de código o pasos de diagnóstico, y el equipo las revisaba antes de incorporarlas al proyecto.

## Momentos y propósitos

| Momento | Propósito |
|---|---|
| Planeación | Revisar que los requisitos fueran medibles y estuvieran completos frente al enunciado |
| Desarrollo | Consultar el uso de bibliotecas y APIs (Zephyr, libcoap, SQLite, systemd) y agilizar la escritura de código y de pruebas unitarias |
| Depuración | Analizar registros de error y proponer hipótesis sobre fallas del hardware y de la red, que luego el equipo comprobaba |
| Documentación | Dar formato y redacción a los entregables |

## Verificación

1. **Revisión conjunta.** Todo el equipo discutía cada propuesta antes de aceptarla y decidía qué se usaba, qué se cambiaba y qué recomendaciones se seguían.
2. **Pruebas automáticas.** El código se aceptaba solo si compilaba sin advertencias y pasaba sus pruebas unitarias, también bajo Valgrind.
3. **Pruebas en el hardware real.** Cada función se comprobó en los equipos físicos, con instrumentos de referencia como un termómetro y masas conocidas.
4. **Evidencia.** Un resultado se dio por válido solo si quedaba registrado. Los registros están en la [matriz de verificación](../3-matriz-de-verificacion/).
5. **Fuentes técnicas.** Las propuestas se contrastaron con las hojas de datos de los componentes, la documentación oficial y el material del curso. Cuando una propuesta resultó incorrecta, el equipo la corrigió y la volvió a probar.
