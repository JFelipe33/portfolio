# Códigos del proyecto

```
4-firmware/
├── nodos/                         # las tres ESP32-C6, con Zephyr RTOS
│   ├── node_temp/                 # nodo de temperatura (DS18B20)
│   ├── node_weight/               # nodo de peso (celda de carga + HX711)
│   │   └── tests/                 # prueba unitaria U-04 (ztest)
│   └── rcp/                       # radio Thread de la Raspberry (RCP por UART)
├── raspberry/apisensd/            # servicio de la Raspberry Pi
│   ├── src/  include/apisens/     # módulos en C
│   ├── tests/                     # pruebas unitarias U-01 a U-12
│   ├── web/                       # página web (HTML, CSS y JavaScript sin dependencias externas)
│   ├── systemd/                   # unidades de otbr-agent, apisensd y la red Wi-Fi propia
│   ├── Makefile
│   └── apisens.conf.example       # configuración del kit
├── herramientas/                  # scripts de preparación del kit y de prueba
└── entorno/                       # parche de placa para Zephyr
```

## Nodos ESP32-C6

El sistema usa tres ESP32-C6: dos nodos con sensor y una que funciona como radio de la Raspberry.

**Entorno:** Zephyr (commit `bf226c622b16`), Zephyr SDK 1.0.1, West 1.5.0 y OpenThread incluido en Zephyr. Los nodos parten de los laboratorios del curso de IoT (`lab4_sensors`, `lab5_rcp` y `lab8_golden`). Antes de compilar se ejecuta una vez `west blobs fetch hal_espressif`.

**Clave del kit:** `node_temp` y `node_weight` necesitan un `secrets.conf` local. Se crea copiando `secrets.conf.example` y escribiendo la clave del kit. Git ignora ese archivo y la clave nunca se sube al repositorio.

```bash
# Nodo de temperatura
cd nodos/node_temp
west build -p always -b esp32c6_devkitc/esp32c6/hpcore -d build . -- \
  "-DEXTRA_DTC_OVERLAY_FILE=sensors/ds18b20.overlay;usb_console.overlay" \
  "-DEXTRA_CONF_FILE=usb_console.conf;secrets.conf"

# Nodo de peso
cd nodos/node_weight
west build -p always -b esp32c6_devkitc/esp32c6/hpcore -d build . -- \
  "-DEXTRA_DTC_OVERLAY_FILE=sensors/hx711.overlay;usb_console.overlay" \
  "-DEXTRA_CONF_FILE=usb_console.conf;secrets.conf"

# Radio Thread (RCP)
cd nodos/rcp
west build -p always -b esp32c6_devkitc/esp32c6/hpcore -d build .

# Flasheo (por el USB nativo de la placa)
west flash -d build --esp-device /dev/ttyACM0

# Prueba unitaria del nodo de peso (U-04), sin hardware
cd nodos/node_weight/tests
west build -p always -b native_sim/native/64 -d build . && ./build/zephyr/zephyr.exe
```

El nodo de peso se calibra una vez desde su consola USB (`apisens tare` con la plataforma vacía y `apisens cal <kg>` con una masa conocida) o desde la página web. La calibración queda guardada en la flash del nodo.

## Servicio de la Raspberry (`apisensd`)

**Sistema:** Raspberry Pi OS / Debian 13 (aarch64). Dependencias:

```bash
sudo apt install build-essential pkg-config libcoap3-dev libsqlite3-dev valgrind
```

**Compilar y probar:**

```bash
cd raspberry/apisensd
make              # build/apisensd
make test         # pruebas unitarias de los módulos
make test-store   # U-06 (SQLite)
make test-web     # U-10 (rutas web)
make valgrind     # pruebas bajo Valgrind
```

**Instalar:**

```bash
sudo install -m 755 build/apisensd /usr/local/sbin/apisensd
sudo install -D -m 644 apisens.conf.example /etc/apisens/apisens.conf   # editar las direcciones de los nodos
sudo install -D -m 600 <archivo con la clave del kit> /etc/apisens/psk
sudo install -d /usr/share/apisens/web && sudo install -m 644 web/* /usr/share/apisens/web/
sudo install -m 644 systemd/apisensd.service systemd/otbr-agent.service /etc/systemd/system/
sudo systemctl daemon-reload && sudo systemctl enable --now otbr-agent apisensd
```

El Border Router (`otbr-agent`) se compila desde `ot-br-posix` en la propia Raspberry. Se usa la versión compatible con el RCP, sin enrutamiento a `wlan0`, NAT64, firewall ni mDNS, porque el sistema solo necesita la red Thread local. El script `herramientas/otbr_run_build.sh` compila con un solo proceso y registra el uso de RAM, ya que la Raspberry tiene 415 MiB.

**Red Wi-Fi propia y portal cautivo** (`systemd/apisens-ap/`):

| Archivo | Función |
|---|---|
| `apisens-ap`, `apisens-ap.service` | Crean la interfaz `uap0` y levantan la red `ApiSens-XXXX` al arrancar |
| `captive.nft`, `apisens-captive.conf` | Redirigen el puerto 80 y todas las consultas DNS de la red propia a la página del equipo |
| `apisens-ap-key.*` | Aplican la clave Wi-Fi nueva que el usuario pide desde la web |
| `apisens-ap-reset.*` | Restauran la clave de la etiqueta después de un factory reset |

**Preparación de cada kit** (una sola vez, como root): `herramientas/kit_secrets.sh pin` genera el PIN del técnico y `herramientas/kit_secrets.sh wifi` genera la clave Wi-Fi de la etiqueta. Ambos se generan al azar en la Raspberry y se muestran una sola vez.

## Herramientas

| Script | Uso |
|---|---|
| `kit_secrets.sh` | Genera el PIN del técnico y la clave Wi-Fi del kit; restaura la clave de la etiqueta |
| `ap_test.sh`, `captive_test.sh` | Activan la red propia y el portal cautivo con reversión automática a los 5 minutos, para probar sin perder el acceso |
| `ap_watch.sh` | Muestra los celulares conectados a la red propia |
| `soak.sh` | Registra cada 10 s el estado, la memoria y la CPU del servicio durante una prueba continua |
| `recovery_watch.sh` | Mide cuánto tarda cada nodo en volver a tener datos frescos después de una falla |
| `otbr_run_build.sh` | Compila el Border Router en la Raspberry con bajo uso de memoria |
| `spinel_probe.py` | Comprueba el RCP por la UART sin el Border Router |
| `coap_get.py` | Consulta CoAP simple a un nodo |
| `console_log.py`, `node_console.py`, `temp_logger.py`, `weight_logger.py` | Registro de la consola USB de los nodos |
| `i02_masas.py` | Resumen de la prueba de peso con masas conocidas (I-02) |
| `i07_compare.py` | Compara la instrumentación de la web con las herramientas del sistema (I-07) |
