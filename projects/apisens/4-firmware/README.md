# Códigos del proyecto

```
4-firmware/
├── nodos/                         # las tres ESP32-C6, con Zephyr RTOS
│   ├── common/                    # código que comparten los dos nodos: CoAPS, salud, LED y avisos
│   ├── node_temp/                 # nodo de temperatura: lectura del DS18B20 y /env/temp
│   ├── node_weight/               # nodo de peso: HX711, báscula, /env/weight y calibración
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

El sistema usa tres ESP32-C6: dos nodos con sensor y una que funciona como radio de la Raspberry. Los dos nodos compilan el mismo código de `common/` y solo agregan lo propio de su sensor.

**Entorno:** Zephyr (commit `bf226c622b16`), Zephyr SDK 1.0.1, West 1.5.0 y OpenThread incluido en Zephyr. Los nodos parten de los laboratorios del curso de IoT (`lab4_sensors`, `lab5_rcp` y `lab8_golden`). Antes de compilar se ejecuta una vez `west blobs fetch hal_espressif`.

**Clave del kit:** `node_temp` y `node_weight` necesitan un `secrets.conf` local. `provisionar_kit.sh` lo genera con una clave nueva para cada kit; para compilar a mano se copia `secrets.conf.example` y se escribe la clave del kit. Git ignora ese archivo y la clave nunca se sube al repositorio.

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

**LED:** los nodos muestran verde (conectado), rojo tenue (buscando la red), rojo intermitente (aviso, o el propio sensor lleva 10 s sin mediciones) y rojo intermitente rápido (30 s sin consultas de la Raspberry), ambos vigilados en `common/src/gateway.c`, con el brillo mínimo. En su consola, `led <r> <g> <b>` fija un color para probar el LED en fábrica y `led auto` vuelve al estado normal. El RCP muestra azul fijo mientras la Raspberry transmite por él y recibe tramas de los nodos, y rojo intermitente si falta cualquiera de las dos durante 30 s. Para saberlo, intercepta al enlazar (`--wrap`) las funciones `otPlatRadioTxDone` y `otPlatRadioReceiveDone` de OpenThread.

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
sudo touch /etc/cloud/cloud-init.disabled   # cloud-init solo retrasa el arranque del equipo
```

El Border Router (`otbr-agent`) se compila desde `ot-br-posix` en la propia Raspberry. Se usa la versión compatible con el RCP, sin enrutamiento a `wlan0`, NAT64, firewall ni mDNS, porque el sistema solo necesita la red Thread local. El script `herramientas/otbr_run_build.sh` compila con un solo proceso y registra el uso de RAM, ya que la Raspberry tiene 415 MiB.

**Red Wi-Fi propia y portal cautivo** (`systemd/apisens-ap/`):

| Archivo | Función |
|---|---|
| `apisens-ap`, `apisens-ap.service` | Crean la interfaz `uap0` y levantan la red `ApiSens-XXXX` al arrancar |
| `captive.nft`, `apisens-captive.conf` | Redirigen el puerto 80 y todas las consultas DNS de la red propia a la página del equipo |
| `apisens-ap-key.*` | Aplican la clave Wi-Fi nueva que el usuario pide desde la web |
| `apisens-ap-reset.*` | Restauran la clave de la etiqueta después de un factory reset |

**Preparación de fábrica de cada kit:** `herramientas/provisionar_kit.sh` deja un kit listo en un solo paso, desde el PC de fábrica con los dos nodos por USB y la Raspberry por SSH:

1. Genera el número de serie y una clave DTLS nueva, y compila y flashea los dos nodos con ella.
2. Crea una red Thread nueva en la Raspberry y la carga en los nodos.
3. Genera la clave Wi-Fi de la etiqueta y el PIN del técnico (`kit_secrets.sh`) y borra los datos de usuario, así el equipo arranca en modo instalación.
4. Comprueba que los dos nodos entregan datos.
5. Anota el kit en un registro de fábrica que guarda solo huellas SHA-256 de los secretos y rechaza cualquier valor repetido, y deja la etiqueta (red, clave y código QR) y la hoja de soporte (PIN) listas para imprimir.

**Dónde se genera cada clave:**

| Clave | Dónde se genera | Dónde queda |
|---|---|---|
| Número de serie y clave DTLS (PSK) | PC de fábrica, al azar (`/dev/urandom`) | La PSK, compilada en el firmware de los nodos (`secrets.conf` local) y en la Raspberry (`/etc/apisens/psk`, root 600) |
| Red Thread (dataset) | Raspberry, con el Border Router | Raspberry y flash de los nodos; se pasa a los nodos por su consola USB sin guardarse en el PC |
| Clave Wi-Fi de la etiqueta y PIN del técnico | Raspberry, al azar (`kit_secrets.sh`) | Raspberry (`/etc/apisens/`, root 600) y la etiqueta y la hoja de soporte del kit |

Todo lo que genera el script queda en `4-firmware/fabrica/` (`registro_kits.csv`, `logs/` y `etiquetas/`), que git ignora. Los secretos no se muestran en pantalla ni se suben al repositorio.

## Herramientas

| Script | Uso |
|---|---|
| `provisionar_kit.sh` | Preparación de fábrica de un kit completo (claves, red Thread, nodos, etiqueta y registro) |
| `kit_secrets.sh` | Genera el PIN del técnico y la clave Wi-Fi de cada kit; restaura la clave de la etiqueta |
| `node_console.py` | Envía comandos a la consola USB de un nodo |
| `ap_test.sh`, `captive_test.sh` | Activan la red propia y el portal cautivo con reversión automática, para probar sin perder el acceso |
| `ap_watch.sh` | Muestra los celulares conectados a la red propia |
| `soak.sh`, `recovery_watch.sh` | Registran el estado y los recursos del servicio durante las pruebas continuas y de recuperación |
| `otbr_run_build.sh` | Compila el Border Router en la Raspberry con bajo uso de memoria |
| `spinel_probe.py`, `coap_get.py` | Comprueban el RCP por la UART y consultan un nodo por CoAP |
| `i07_compare.py` | Compara la instrumentación de la web con las herramientas del sistema |
| `temp_logger.py`, `weight_logger.py`, `i02_masas.py`, `console_log.py` | Registran las lecturas y la consola de un nodo durante las pruebas de exactitud de temperatura y peso |
