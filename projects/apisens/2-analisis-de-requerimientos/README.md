# Análisis de requerimientos

## Método

Los requisitos se escribieron con dos referencias del curso:

- **Robertson, *Requirements Truths*:** partir del problema del dueño del producto; escribir los funcionales con un verbo activo, los no funcionales como atributos de calidad y las restricciones como límites globales.
- **Laplante / IEEE 830, *Eliciting Good Requirements*:** cada requisito debe ser correcto, no ambiguo, completo, consistente, priorizado, verificable, modificable y trazable.

En la práctica, eso significa:

- Cada requisito tiene un identificador único, un criterio de aceptación medible y una fuente.
- Cada requisito tiene al menos una prueba en la [matriz de verificación](../3-matriz-de-verificacion/).
- Prioridad: **A** (alta, imprescindible para el producto) o **M** (media).

## Partes interesadas

| Parte | Necesidad |
|---|---|
| Apicultor pequeño o mediano (cliente y usuario) | Saber cómo está la colmena sin ir al apiario; instalar y usar el equipo sin conocimientos técnicos |
| Técnico de soporte | Diagnosticar el equipo sin abrirlo ni usar una terminal |
| Curso de Linux Embebido | Cumplir los elementos mínimos del enunciado |

## Elementos mínimos del enunciado

| ID | Exigencia | Cómo la cumple ApiSens | Requisitos |
|---|---|---|---|
| L-01 | Comunicación SBC – microcontrolador | Raspberry ↔ ESP32-C6 (RCP) por UART con Spinel; Raspberry ↔ nodos ESP32-C6 por Thread con CoAP/DTLS | RF-03, RF-04, RF-05 |
| L-02 | Sensado de una variable física | Temperatura (DS18B20) y peso (celda de carga + HX711) | RF-01, RF-02 |
| L-03 | Bring-up con manual de usuario | Red Wi-Fi propia, portal cautivo, asistente web con autoprueba y manual de una hoja | RF-09 |
| L-04 | Factory reset que vuelve al bring-up | Borrado total desde la web con confirmación escrita | RF-10 |
| L-05 | Interfaz gráfica, o LEDs con seguimiento web | LED RGB en cada nodo y página web con vista de apicultor y de técnico | RF-07, RF-08 |
| L-06 | Caja o carcasa prototipo | Carcasa del gateway y de los nodos con acceso a USB, LED y cables | RF-15 |
| L-07 | Instrumentación soft: memoria, CPU, periféricos y red | Panel del técnico con CPU, memoria, disco, tráfico por interfaz, puertos y estado de los nodos | RF-11 |
| L-R | Herramientas nativas con pocas capas; lenguaje compilado | Servicio en C con bibliotecas de Debian (libcoap, SQLite); sin Docker ni intérpretes en la Raspberry | RNF-02, R-03 |

## Requisitos funcionales

El sistema debe:

| ID | Requisito | Criterio de aceptación | P |
|---|---|---|---|
| RF-01 | Medir la temperatura de la colmena | Valor en °C con marca de tiempo; diferencia con un termómetro de referencia ≤ ±0,5 °C | A |
| RF-02 | Medir el peso de la colmena | Error ≤ ±50 g en el rango de 0,5 a 0,8 kg frente a masas conocidas, después de la tara y la calibración. La calibración se conserva tras reiniciar | A |
| RF-03 | Comunicar la Raspberry con la radio Thread (RCP) | El Border Router reconoce el RCP e informa su versión; enlace estable sin errores | A |
| RF-04 | Formar la red Thread con los nodos | Los nodos se unen solos a la red guardada; ping IPv6 entre la Raspberry y cada nodo | A |
| RF-05 | Obtener los datos de los nodos por CoAP/CBOR cifrado | La Raspberry recibe `/env/temp` y `/env/weight` por DTLS, decodificados y asociados a su nodo | A |
| RF-06 | Guardar mediciones y eventos | Los datos siguen disponibles después de un reinicio o de un corte de energía | A |
| RF-07 | Mostrar el estado, el historial y los avisos en una página web | La página carga desde un celular conectado a la red del equipo, sin Internet | A |
| RF-08 | Indicar el estado con LED | El LED de cada nodo muestra la conexión a la red y parpadea en rojo cuando hay un aviso | A |
| RF-09 | Ofrecer un bring-up guiado | Una persona que no construyó el equipo lo deja operando con el manual y el celular, sin terminal | A |
| RF-10 | Ofrecer un factory reset | Una acción web confirmada borra los datos y la configuración del usuario y devuelve el equipo al bring-up | A |
| RF-11 | Instrumentar los recursos y la red | CPU, RAM, disco, estado de los periféricos, tráfico de entrada y salida y puertos en uso, visibles en la web | A |
| RF-12 | Detectar fallas sin bloquearse | Distingue un dato inválido, un dato obsoleto, un sensor desconectado y un nodo inalcanzable; la web sigue respondiendo | M |
| RF-13 | Generar avisos con reglas configurables | Avisos de temperatura por umbral y de peso respecto a una referencia de la colmena, con límites configurables; cada aviso queda registrado y visible | M |
| RF-14 | Mantener la hora sin Internet | Después de reiniciar sin red, las mediciones nuevas no quedan con una fecha anterior a las ya guardadas | A |
| RF-15 | Proteger el hardware en una carcasa | Los componentes quedan dentro de una caja con acceso a los conectores USB y a la vista del LED | M |
| RF-16 | Calibrar la báscula desde la web | Ajuste de cero y calibración con masa conocida; solo se guardan lecturas estables y, si el proceso se interrumpe, se conserva la calibración anterior | M |

## Requisitos no funcionales

El sistema debe ser:

| ID | Atributo | Criterio | P |
|---|---|---|---|
| RNF-01 | Autónomo | Todo arranca solo al encender; si el servicio falla, systemd lo reinicia en ≤ 5 s | A |
| RNF-02 | Liviano | En operación normal, el servicio usa ≤ 20 MiB de RSS y ≤ 2 % de CPU en promedio; el muestreo de métricas usa ≤ 1 % de un núcleo | A |
| RNF-03 | Local | Funciona completo sin Internet y sin el Wi-Fi del sitio | A |
| RNF-04 | Sin fugas de memoria | Valgrind no reporta memoria perdida en las pruebas | A |
| RNF-05 | Recuperable | Después de apagar la Raspberry o un nodo, la web vuelve a mostrar datos frescos en ≤ 120 s | M |
| RNF-06 | Seguro | Tráfico de los nodos cifrado; claves únicas por kit y fuera del repositorio; PIN para la vista técnica; confirmación para el reset | A |
| RNF-07 | Mantenible | Módulos separados con pruebas unitarias propias | M |
| RNF-08 | Usable | Manual de una hoja; ningún paso del usuario requiere terminal | A |
| RNF-09 | Estable | En una prueba continua de 5 minutos con el servicio instalado, no hay reinicios no planeados y la memoria se mantiene estable | A |

## Restricciones

| ID | Restricción |
|---|---|
| R-01 | Raspberry Pi Zero 2 W: 415 MiB de RAM disponibles, microSD de 16 GB, sin radio IEEE 802.15.4 y sin reloj con batería |
| R-02 | La UART de la Raspberry queda ocupada por el RCP a 460800 baudios sin control de flujo, por lo que no hay consola serial de rescate |
| R-03 | El servicio de la Raspberry se escribe en C; Python solo se usa en el PC para pruebas |
| R-04 | La celda de carga es de 10 kg, por lo que el prototipo se prueba sobre una maqueta y no con una colmena real |
| R-05 | Equipo de cuatro personas y entrega a inicios de diciembre de 2026 |

## Fuera de alcance

Audio de la colmena, energía solar, LoRaWAN, gestión remota o en la nube, actualización remota del firmware y varias colmenas por equipo.

## Decisiones de diseño principales

| Decisión | Razón |
|---|---|
| La Raspberry actúa como Border Router (OTBR) y usa una ESP32-C6 como radio | La Raspberry no tiene radio 802.15.4 y debe ser el centro del producto |
| CoAP + DTLS con libcoap y un decodificador CBOR propio | Biblioteca nativa de Debian; los mensajes son pequeños y un decodificador de unas 200 líneas, con pruebas, evita otra dependencia |
| SQLite en modo WAL con escritura sincrónica | Los datos sobreviven a cortes de energía |
| Red Wi-Fi propia siempre disponible, con portal cautivo | Un apiario rural puede no tener Wi-Fi; la página se abre sola al conectarse |
| Clave Wi-Fi única por kit, que el usuario puede cambiar | Una clave común a todos los equipos es insegura; el usuario quería poner la suya |
| Vista del apicultor separada de la vista del técnico (con PIN) | En la prueba de bring-up, la información técnica confundía al usuario |
| Factory reset solo desde la web, sin botón | Menos hardware y cableado; la confirmación escrita evita borrados accidentales |
| Hora del sistema guardada por `systemd-timesyncd` más la hora del celular | La Raspberry no tiene reloj con batería y el apiario puede no tener Internet |
