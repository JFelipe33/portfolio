# Descripción del sistema

## Propósito

ApiSens es un equipo de monitoreo para colmenas, orientado a un apicultor pequeño o mediano que no sabe de sistemas embebidos. El equipo mide la temperatura dentro de la colmena y su peso, guarda el historial en una Raspberry Pi y muestra el estado y los avisos en el celular del apicultor, sin depender de Internet.

Con el historial y los avisos, el apicultor puede decidir cuándo vale la pena ir al apiario, en lugar de revisar las colmenas solo durante las visitas. Los avisos señalan cambios en las mediciones; no constituyen un diagnóstico de la colmena.

## Arquitectura

![Arquitectura](img/arquitectura.svg)

| Bloque | Componente | Función |
|---|---|---|
| Nodo de temperatura | ESP32-C6 + sonda DS18B20 | Mide la temperatura dentro de la colmena |
| Nodo de peso | ESP32-C6 + celda de carga de 10 kg + HX711 | Mide el peso de la colmena sobre una plataforma |
| Radio Thread (RCP) | ESP32-C6 conectada por UART a la Raspberry | Da a la Raspberry la radio IEEE 802.15.4 que no tiene |
| Gateway | Raspberry Pi Zero 2 W con Debian 13 | Forma la red Thread, recoge y guarda los datos, genera los avisos y sirve la página web |
| Usuario | Celular conectado a la red Wi-Fi propia del equipo | Consulta el estado, el historial y los avisos |

En el producto, cada colmena lleva **un solo nodo con los dos sensores**. En este prototipo, la temperatura y el peso van en nodos separados a propósito, para validar la red Thread con varios nodos: malla, una sesión cifrada por nodo y el comportamiento cuando un nodo cae mientras el otro sigue. La misma arquitectura permite crecer a varias colmenas: se agrega un nodo por colmena a la red del mismo gateway.

## Elementos mínimos del proyecto

### 1. Comunicación SBC – microcontrolador

La Raspberry Pi (SBC) se comunica con tres microcontroladores ESP32-C6 en dos niveles:

- **Raspberry ↔ RCP:** UART a 460800 baudios (GPIO14/15 de la Raspberry, GPIO4/5 de la ESP32-C6) con el protocolo Spinel. Este enlace lo usa el OpenThread Border Router (`otbr-agent`), que corre en la Raspberry.
- **Raspberry ↔ nodos:** red Thread (IPv6 sobre IEEE 802.15.4) a través del RCP. Los datos viajan como mensajes CoAP con carga CBOR, cifrados con DTLS-PSK.
- **Malla de varios saltos:** los nodos actúan como routers. Cada uno mide la calidad de los enlaces con sus vecinos y elige la ruta de menor costo hasta la Raspberry. Si un nodo no alcanza la Raspberry, sus datos llegan a través de otro nodo; en la prueba, la red encontró la ruta nueva en menos de 2 minutos.

### 2. Sensado de variables físicas

| Variable | Sensor | Conexión | Detalle |
|---|---|---|---|
| Temperatura | DS18B20 (1-Wire) | GPIO18, pull-up de 4,7 kΩ | Exactitud de ±0,5 °C según su hoja de datos; una lectura cada 2 s |
| Peso | Celda de 10 kg + HX711 (24 bits, 10 Hz) | DT en GPIO19, SCK en GPIO20 | Tara y factor de calibración guardados en la flash del nodo |

Cada nodo descarta los valores fuera de rango y detecta cuándo el sensor está desconectado. En ese caso deja de publicar el dato y responde `5.03` en lugar de entregar un valor falso.

La báscula se calibra desde la página web, y la Raspberry envía cada operación al nodo por el canal cifrado:

- **Ajustar cero:** con la plataforma vacía, el nodo guarda un cero nuevo solo cuando la lectura es estable.
- **Modo Usuario:** calibra con una masa conocida y guarda la tara y el factor juntos.
- **Modo Desarrollador:** mide la precisión con varias masas, cinco ciclos por masa, y genera un informe CSV.

### 3. Bring-up

El equipo sale de fábrica con el sistema instalado y los nodos ya emparejados, pero sin configuración de usuario. El procedimiento de puesta en marcha no requiere terminal:

1. Al encender, `apisensd` detecta que no hay configuración y arranca en **modo instalación**. La Raspberry abre su red Wi-Fi `ApiSens-XXXX`, con una clave única impresa en la etiqueta del equipo.
2. El usuario conecta su celular a esa red y un portal cautivo abre el asistente automáticamente.
3. El asistente pide el nombre del apiario y de la colmena, y los límites de los avisos.
4. Una autoprueba revisa la radio, los dos nodos, las lecturas y la escritura en la base de datos. Si algo falla, indica qué revisar.
5. Al terminar, el equipo queda operando. Desde la página, el usuario puede cambiar la clave Wi-Fi por una propia.

El procedimiento para el usuario está en el [manual de usuario](manual-de-usuario.md).

<p align="center">
  <img src="img/asistente-instalacion.png" width="280" alt="Asistente: datos del apiario">
  <img src="img/asistente-avisos.png" width="280" alt="Asistente: límites de los avisos">
</p>

### 4. Factory reset

El usuario entra en **Ajustes → Borrar todos los datos** y escribe `BORRAR` para confirmar. Entonces el equipo:

1. Borra la base de datos, la configuración del usuario, la referencia de la báscula y los pedidos pendientes.
2. Devuelve la red Wi-Fi a la clave de la etiqueta.
3. Reinicia el servicio en modo instalación, es decir, regresa al bring-up.

No se borran el sistema operativo, el firmware ni el emparejamiento de los nodos, así que el equipo queda como nuevo. La confirmación escrita evita borrados accidentales.

<p align="center"><img src="img/factory-reset.png" width="280" alt="Confirmación del factory reset"></p>

### 5. Interfaz de usuario: LEDs y seguimiento web

**LED de los nodos y de la radio (RCP):**

| Patrón | Significado |
|---|---|
| Verde fijo | Nodo conectado a la red |
| Rojo tenue fijo | Nodo buscando la red |
| Rojo intermitente | Hay un aviso activo de ese sensor, enviado por la Raspberry, o el sensor del nodo lleva 10 s sin entregar mediciones (desconectado o dañado) |
| Rojo intermitente rápido | El nodo lleva 30 s sin recibir consultas de la Raspberry: la Raspberry, su radio o el servicio no están funcionando |
| Azul fijo, en la placa de radio (RCP) | La Raspberry está usando la radio y llegan datos de los nodos |
| Rojo intermitente, en el RCP | Durante 30 s la Raspberry no ha usado la radio (apagada o sin servicio de red) o no ha llegado ningún dato de los nodos |

Los LED usan el brillo mínimo: basta con verlos de cerca.

**Página web de seguimiento.** La sirve `apisensd` en la red propia del equipo y funciona sin Internet. Tiene dos vistas:

| Vista | Para quién | Contenido |
|---|---|---|
| Apicultor | Usuario final | Estado general en lenguaje sencillo, temperatura, peso, gráficas del historial, ajustes, calibración de la báscula y avisos: temperatura alta o baja, exceso o cambio brusco de peso, y sensor sin conexión o sin medición, con los límites que el usuario elige |
| Técnico | Mantenimiento, con PIN | Instrumentación, registro completo de eventos y detalle de la autoprueba |

<p align="center">
  <img src="img/vista-apicultor.png" width="300" alt="Vista del apicultor con un aviso de peso">
  <img src="img/vista-tecnico.png" width="300" alt="Vista del técnico con la instrumentación">
</p>

A la izquierda, la vista del apicultor con un aviso de peso activo y la gráfica de temperatura. A la derecha, la vista del técnico con la instrumentación del equipo.

### 6. Caja o carcasa prototipo

La carcasa prototipo está diseñada para alojar la Raspberry con su RCP y, por separado, cada nodo con su sensor. Debe dejar acceso a los conectores USB de alimentación, el LED de los nodos a la vista y los cables del sensor protegidos.

### 7. Instrumentación soft

`apisensd` mide sus propios recursos y los del sistema, y los muestra en la vista del técnico:

| Qué | Fuente |
|---|---|
| Uso del procesador (sistema y proceso) | `/proc/stat`, `/proc/self/stat` |
| Uso de memoria (RAM disponible, RSS del proceso, swap) | `/proc/meminfo`, `/proc/self/status` |
| Disco y tamaño de la base de datos | `statvfs()` |
| Uso del canal de red: bytes y paquetes de entrada y salida por interfaz (`wlan0`, `wpan0`) | `/proc/net/dev` |
| Puertos en uso | `/proc/net/tcp6`, `/proc/net/udp6` |
| Acceso a periféricos: radio Thread y UART, estado de cada nodo y sensor, salud de los nodos (tiempo encendido, señal, fallas de DTLS) | `otbr-agent` y el recurso `/sys/health` de los nodos |

Durante las pruebas, estas lecturas se compararon con las herramientas del sistema (`top`, `free`, `df`, `ip`, `ss`). Además, se usaron Valgrind para la memoria y `strace` para las llamadas al sistema.

## Herramientas y lenguaje

Como recomienda el enunciado, el equipo prefirió herramientas nativas, con pocas capas de abstracción y un lenguaje compilado, para reducir el uso de recursos:

- **Servicio de la Raspberry:** un solo proceso en C (`apisensd`) con bibliotecas de Debian: libcoap para CoAP/DTLS y SQLite para el almacenamiento. Incluye su propio servidor HTTP embebido. No usa Docker, intérpretes ni servidores web externos. En operación usa unos 9 MiB de memoria y menos del 0,2 % de CPU.
- **Arranque y supervisión:** systemd inicia `otbr-agent`, `apisensd` y la red Wi-Fi propia. Si `apisensd` falla o deja de responder, su watchdog lo reinicia.
- **Nodos:** firmware en C sobre Zephyr RTOS, adaptado de los laboratorios del curso de IoT.
- **Pruebas:** un framework mínimo de pruebas en C para `apisensd`, ztest para el firmware de Zephyr, Valgrind y `strace`. El detalle está en la [matriz de verificación](../3-matriz-de-verificacion/).

## Consideraciones para un prototipo más avanzado

- **Periodos de medición y envío.** En este prototipo, los nodos leen sus sensores cada 1 a 2 s y la Raspberry consulta cada nodo cada 5 s. Así el funcionamiento se puede ver en pocos minutos durante una demostración. La temperatura y el peso de una colmena cambian en minutos u horas, así que en un producto convendría medir cada 30 s y enviar cada 5 min, o de inmediato ante un cambio grande. Eso reduce el tráfico de radio, las escrituras en la base de datos y el consumo de energía.
- **Reloj con pila.** La Raspberry no tiene reloj propio: sin Internet, al arrancar toma la hora de la última medición guardada y la corrige cuando un celular abre la página; al corregirla, vuelve a fechar las mediciones de ese arranque con su reloj interno. Un módulo RTC con pila (por ejemplo, DS3231 por I2C) daría la hora exacta incluso después de un corte largo.
- **Consumo de energía.** Los periodos más largos abren la posibilidad de nodos con batería, que duermen entre envíos. La estimación del consumo de cada parte, hecha con las hojas de datos de los componentes, está en el [análisis de consumo](analisis-de-consumo.md).
