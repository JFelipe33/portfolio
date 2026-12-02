# ApiSens: guía rápida

**ApiSens vigila la temperatura y el peso de su colmena y le avisa en el celular, sin Internet.**

## Contenido de la caja

- Equipo ApiSens (la caja con la Raspberry) y su cargador de 5 V.
- Sensor de temperatura, que va dentro de la colmena, y base de peso, que va debajo.
- Esta hoja.

## Instalación (una sola vez, unos 10 minutos)

1. **Coloque** la base de peso bajo la colmena y la sonda de temperatura entre los panales. Conecte los sensores a su cargador USB.
2. **Encienda** el equipo ApiSens y espere 2 minutos.
3. **Conecte su celular** a la red Wi-Fi **ApiSens-XXXX** con la clave de la etiqueta del equipo. Cada equipo tiene una clave distinta.
4. **La página se abre sola.** El celular muestra «Iniciar sesión en la red» o abre la página de inmediato. Si no se abre, escriba en el navegador: **10.42.0.1:8080**
5. **Siga los pasos** del asistente: nombre del apiario, nombre de la colmena, cuándo avisarle y la comprobación final. Pulse **Terminar**.
6. **Recomendado:** pulse **Cambiar la clave Wi-Fi** y escriba una clave propia. Anótela y vuelva a conectar el celular con ella.

## Uso diario

Cuando esté cerca del apiario, conéctese a la red **ApiSens-XXXX** y la página se abrirá sola. En ella verá si todo está normal, la temperatura, el peso, cómo han cambiado y los avisos.

Para encontrar la página más rápido, en el navegador elija **«Agregar a pantalla de inicio»**. Así tendrá el ícono de ApiSens como una aplicación.

## Báscula

En la página, en la sección **Calibración de la báscula**:

- **Ajustar cero:** si la báscula vacía no marca 0, retire todo de la plataforma y pulse este botón. No toque la plataforma hasta que termine.
- **Modo Usuario:** sirve para calibrar la báscula con un objeto de peso conocido. Siga los pasos de la pantalla.
- **Establecer nueva referencia:** con la colmena ya colocada, guarda su peso actual. Desde ese momento la página muestra cuánto ha ganado o perdido la colmena y le avisa si el peso cambia de golpe. El aviso de exceso de peso funciona siempre, con o sin referencia.

## La luz de los sensores

| Luz | Qué significa |
| --- | --- |
| Verde fija | Todo bien, conectado |
| Roja tenue fija | Buscando la red: espere o acerque el sensor al equipo |
| **Roja parpadeando** | **Hay un aviso** de ese sensor, o el sensor no está midiendo: abra la página para ver cuál |
| **Roja parpadeando rápido** | **El sensor no se comunica con el equipo ApiSens**: revise que el equipo esté encendido |
| Apagada | Sin energía |

Dentro del equipo ApiSens hay otra luz: **azul** quiere decir que todo funciona; **roja parpadeando**, que el equipo no está recibiendo datos de los sensores. En ese caso, desconecte el equipo, espere 10 segundos y vuelva a conectarlo; si sigue igual, llame a soporte.

## Si algo falla

| Problema | Qué hacer |
| --- | --- |
| No aparece la red ApiSens-XXXX | Revise que el equipo esté enchufado y espere 2 minutos. |
| La página dice «Sin conexión con el equipo» | Vuelva a conectar el celular a ApiSens-XXXX. |
| «Sensor sin conexión» | Revise que el sensor esté encendido y a menos de 10 m del equipo. |
| «Sensor sin medición» | El sensor está encendido, pero su cable no hace buen contacto: revise el cable de la sonda o de la báscula. |
| La báscula vacía no marca 0 | Use **Ajustar cero**. |
| Quiere cambiar los nombres, los avisos o la clave Wi-Fi | Al final de la página, en **Ajustes**. |
| Olvidó la clave Wi-Fi que puso | Llame a soporte: el técnico vuelve el equipo a la clave de la etiqueta. |

La opción **Soporte técnico**, al final de la página, es para el técnico de mantenimiento y pide un PIN. Usted no la necesita.

## Borrar todo (volver al estado de fábrica)

En la página, vaya a **Ajustes → Borrar todos los datos**, escriba BORRAR y confirme. Se borran sus datos y su configuración, el equipo vuelve al paso «Instalación» y la red Wi-Fi vuelve a la clave de la etiqueta. Los sensores siguen emparejados con el equipo.

*Los avisos señalan cambios de temperatura o de peso según los valores que usted eligió. No son un diagnóstico de la colmena.*
