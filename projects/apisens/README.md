# ApiSens

Monitoreo local de colmenas: mide la temperatura y el peso de la colmena, guarda el historial en una Raspberry Pi y avisa al apicultor en su celular, sin depender de Internet.

| | |
|---|---|
| **Estado** | ✅ Prototipo terminado y verificado (video en preparación) |
| **Curso** | Linux Embebido (proyecto final) |
| **Equipo** | Phillip Santiago Adarmes Aldana · Juan Felipe Pachón Restrepo · Juan Eduardo Páez Galviz · Luis Alejandro Pérez Muñoz |
| **Hardware** | Raspberry Pi Zero 2 W · 3 × ESP32-C6 (nodo de temperatura, nodo de peso y radio Thread) · DS18B20 · celda de carga de 10 kg + HX711 |
| **Software** | Debian 13 · systemd · OpenThread Border Router · servicio propio en C (`apisensd`) con SQLite y libcoap · Zephyr RTOS en los nodos |
| **Inicio** | 2026-11 |

## Entregables

| # | Entregable solicitado | Dónde está |
|---|---|---|
| 1 | Descripción del sistema (incluye el manual de usuario del bring-up) | [1-descripcion-del-sistema](1-descripcion-del-sistema/) |
| 2 | Análisis de requerimientos | [2-analisis-de-requerimientos](2-analisis-de-requerimientos/) |
| 3 | Matriz de verificación, con las pruebas unitarias y de integración, incluidas las de bring-up y factory reset | [3-matriz-de-verificacion](3-matriz-de-verificacion/) |
| 4 | Repositorio de GitHub con los códigos del proyecto | [4-firmware](4-firmware/) |
| 5 | Reporte de roles, actividades y aportes de cada miembro del equipo | [5-roles-y-aportes](5-roles-y-aportes/) |
| 6 | Declaración explícita de uso de IA | [6-declaracion-uso-ia](6-declaracion-uso-ia/) |
| 7 | Video explicativo del funcionamiento del sistema | [7-video](7-video/) |

## Estructura

```
apisens/
├── README.md
├── 1-descripcion-del-sistema/
│   ├── README.md                 # problema, arquitectura, componentes y funcionamiento
│   ├── manual-de-usuario.md      # guía de una hoja para el apicultor
│   ├── analisis-de-consumo.md    # consumo estimado con las hojas de datos
│   └── img/
├── 2-analisis-de-requerimientos/
│   └── README.md                 # requisitos funcionales, no funcionales y restricciones
├── 3-matriz-de-verificacion/
│   ├── README.md                 # matriz de pruebas
│   └── evidencia/                # registros, mediciones y capturas por área
├── 4-firmware/
│   ├── README.md                 # cómo compilar, probar e instalar
│   ├── nodos/                    # firmware de las tres ESP32-C6 (Zephyr), con el código común de los nodos
│   ├── raspberry/apisensd/       # servicio en C, interfaz web y unidades systemd
│   ├── herramientas/             # scripts de prueba y de preparación del kit
│   └── entorno/                  # parche de placa para Zephyr
├── 5-roles-y-aportes/
├── 6-declaracion-uso-ia/
└── 7-video/
```
