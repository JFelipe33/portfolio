#!/bin/bash
# ApiSens: preparación de fábrica de un kit completo, en un solo paso.
# Corre en el PC de fábrica (Linux/WSL con Zephyr) con las dos placas de nodo por
# USB y la Raspberry accesible por SSH con sudo sin contraseña.
#
#   bash provisionar_kit.sh --temp <puerto nodo temperatura> --peso <puerto nodo peso>
#                           [--pi <alias ssh>] [--nodos <carpeta de firmware de nodos>]
#
# Qué hace:
#   1. Genera un número de serie y una clave DTLS (PSK) nuevos.
#   2. Compila node_temp y node_weight con esa PSK y los flashea.
#   3. Crea una red Thread nueva en la Raspberry y la carga en los dos nodos.
#   4. Instala la PSK en la Raspberry, escribe las direcciones nuevas de los nodos,
#      genera la clave Wi-Fi de la etiqueta y el PIN del técnico (kit_secrets.sh) y
#      borra los datos de usuario: el equipo queda en modo instalación.
#   5. Comprueba que los dos nodos entregan datos.
#   6. Anota el kit en el registro de fábrica y deja la etiqueta lista para imprimir.
#
# Salidas: <proyecto>/fabrica (registro_kits.csv, logs/ y etiquetas/). Git ignora esa carpeta.
# Unicidad: el registro guarda solo huellas
# SHA-256 de la PSK, la clave Wi-Fi y la red Thread. Si alguna ya existe, el kit no
# se registra y el script termina con error: hay que volver a correrlo.
# Los secretos nunca se imprimen en pantalla: van a la etiqueta (clave Wi-Fi), a la
# hoja de soporte (PIN) y a la Raspberry (/etc/apisens, root 600).
set -euo pipefail

PI=apisens-pi
TEMP_PORT="" PESO_PORT=""
HERE=$(cd "$(dirname "$0")" && pwd)
NODOS=""
FAB=${APISENS_FABRICA:-}
BOARD=esp32c6_devkitc/esp32c6/hpcore

while [ $# -gt 0 ]; do
	case $1 in
	--temp) TEMP_PORT=$2; shift 2 ;;
	--peso) PESO_PORT=$2; shift 2 ;;
	--pi) PI=$2; shift 2 ;;
	--nodos) NODOS=$2; shift 2 ;;
	*) sed -n '2,10p' "$0"; exit 2 ;;
	esac
done
[ -n "$TEMP_PORT" ] && [ -n "$PESO_PORT" ] || { sed -n '2,10p' "$0"; exit 2; }
if [ -z "$NODOS" ]; then # repositorio: 4-firmware/herramientas -> 4-firmware/nodos; carpeta de trabajo: tools -> firmware
	for d in "$HERE/../nodos" "$HERE/../firmware"; do [ -d "$d/node_temp" ] && NODOS=$(cd "$d" && pwd) && break; done
fi
[ -d "$NODOS/node_temp" ] && [ -d "$NODOS/node_weight" ] || { echo "No encuentro el firmware de los nodos (--nodos)."; exit 2; }
# Salidas de fábrica dentro del proyecto, junto al firmware: <proyecto>/fabrica (git la ignora)
[ -n "$FAB" ] || FAB=$(cd "$NODOS/.." && pwd)/fabrica
CONSOLE="$HERE/node_console.py"
[ -f "$CONSOLE" ] || { echo "Falta node_console.py junto a este script."; exit 2; }

paso() { echo; echo "== $(date +%T) $*"; }
pi() { ssh -o ConnectTimeout=20 "$PI" "$@"; }
sha() { printf '%s' "$1" | sha256sum | cut -c1-64; }
rand() { # $1 alfabeto, $2 largo, sin sesgo
	local a=$1 n=$2 out="" b
	while [ ${#out} -lt "$n" ]; do
		b=$(od -An -N1 -tu1 /dev/urandom | tr -d ' ')
		[ "$b" -lt $((256 - 256 % ${#a})) ] && out+=${a:$((b % ${#a})):1}
	done
	printf '%s' "$out"
}
consola() { # $1 puerto, resto comandos; la salida nunca se muestra entera (puede llevar el dataset)
	local port=$1; shift
	python "$CONSOLE" --port "$port" "$@"
}

# ---------------------------------------------------------------- 0. comprobaciones
paso "Comprobaciones"
for p in "$TEMP_PORT" "$PESO_PORT"; do [ -e "$p" ] || { echo "No existe el puerto $p"; exit 1; }; done
command -v west > /dev/null || { echo "Active el entorno de Zephyr (west)."; exit 1; }
pi 'sudo -n true' || { echo "La Raspberry ($PI) no responde o sudo pide contraseña."; exit 1; }
pi 'systemctl is-active --quiet otbr-agent && nmcli -t -f NAME connection show | grep -qx ApiSens-AP' ||
	{ echo "En la Raspberry falta otbr-agent activo o el perfil Wi-Fi ApiSens-AP."; exit 1; }
mkdir -p "$FAB/etiquetas" "$FAB/logs" && chmod 700 "$FAB" "$FAB/etiquetas"
REG="$FAB/registro_kits.csv"
[ -f "$REG" ] || echo "serie,fecha,red_wifi,sha256_psk,sha256_clave_wifi,sha256_red_thread" > "$REG"
echo "Firmware: $NODOS"
echo "Registro de fábrica: $REG"

# ---------------------------------------------------------------- 1. serie y PSK
paso "Número de serie y clave DTLS"
for _ in 1 2 3 4 5; do
	SERIE="AS-$(date +%Y%m%d)-$(rand 0123456789ABCDEF 4)"
	grep -q "^$SERIE," "$REG" || break
done
grep -q "^$SERIE," "$REG" && { echo "No se pudo generar una serie nueva."; exit 1; }
PSK=$(rand abcdefghijkmnpqrstuvwxyzABCDEFGHJKLMNPQRSTUVWXYZ23456789 24)
grep -q ",$(sha "$PSK")," "$REG" && { echo "PSK repetida en el registro: vuelva a correr el script."; exit 1; }
echo "Serie: $SERIE"

# ---------------------------------------------------------------- 2. compilar y flashear
for n in node_temp node_weight; do
	paso "Compilar $n con la PSK del kit"
	( umask 077; printf 'CONFIG_LAB_PSK="%s"\n' "$PSK" > "$NODOS/$n/secrets.conf" )
	ov=sensors/ds18b20.overlay; [ $n = node_weight ] && ov=sensors/hx711.overlay
	( cd "$NODOS/$n" && west build -p always -b $BOARD -d build . -- \
		"-DEXTRA_DTC_OVERLAY_FILE=$ov;usb_console.overlay" "-DEXTRA_CONF_FILE=usb_console.conf;secrets.conf" \
		> "$FAB/logs/$SERIE.$n.build.log" 2>&1 ) || { echo "Falló la compilación: $FAB/logs/$SERIE.$n.build.log"; exit 1; }
	grep -E "FLASH:" "$FAB/logs/$SERIE.$n.build.log"
	paso "Flashear $n"
	port=$TEMP_PORT; [ $n = node_weight ] && port=$PESO_PORT
	( cd "$NODOS/$n" && west flash -d build --esp-device "$port" > "$FAB/logs/$SERIE.$n.flash.log" 2>&1 ) ||
		{ echo "Falló el flasheo: $FAB/logs/$SERIE.$n.flash.log"; exit 1; }
	grep -q "Hash of data verified" "$FAB/logs/$SERIE.$n.flash.log" && echo "Hash of data verified"
done

# ---------------------------------------------------------------- 3. red Thread nueva
paso "Red Thread nueva en la Raspberry"
pi 'set -e
sudo -n systemctl stop apisensd
for c in "thread stop" "ifconfig down" "dataset init new" "dataset commit active" "ifconfig up" "thread start"; do
	sudo -n ot-ctl $c > /dev/null
done
for i in $(seq 1 30); do s=$(sudo -n ot-ctl state | head -1 | tr -d "\r"); [ "$s" = leader ] && break; sleep 2; done
echo "Raspberry: $s; canal $(sudo -n ot-ctl channel | head -1 | tr -d "\r")"'
DATASET=$(pi 'sudo -n ot-ctl dataset active -x' | tr -d '\r' | grep -oE '^[0-9a-f]{40,}$' || true)
[ -n "$DATASET" ] || { echo "No se pudo leer el dataset nuevo."; exit 1; }
grep -q ",$(sha "$DATASET")$" "$REG" && { echo "Red Thread repetida en el registro: vuelva a correr el script."; exit 1; }

declare -A ADDR
for n in temp peso; do
	port=$TEMP_PORT; [ $n = peso ] && port=$PESO_PORT
	paso "Cargar la red en el nodo de $n"
	consola "$port" "ot thread stop" "ot ifconfig down" "ot dataset set active $DATASET" "ot ifconfig up" \
		"ot thread start" > /dev/null
	a=""
	for i in $(seq 1 12); do
		out=$(consola "$port" "ot state" "ot ipaddr mleid" | tr -d '\r')
		st=$(echo "$out" | grep -oE '^(child|router|leader)$' | head -1 || true)
		a=$(echo "$out" | grep -oE '^fd[0-9a-f]{1,4}(:[0-9a-f]{0,4}){2,7}$' | head -1 || true)
		[ -n "$st" ] && [ -n "$a" ] && break
		sleep 5
	done
	[ -n "$st" ] && [ -n "$a" ] || { echo "El nodo de $n no se unió a la red nueva."; exit 1; }
	echo "Nodo de $n: $st, $a"
	ADDR[$n]=$a
done
DATASET_SHA=$(sha "$DATASET"); DATASET=""

# ---------------------------------------------------------------- 4. Raspberry
paso "Clave DTLS, direcciones y datos de usuario en la Raspberry"
printf '%s\n' "$PSK" | pi 'sudo -n sh -c "umask 077; cat > /etc/apisens/psk.tmp && mv /etc/apisens/psk.tmp /etc/apisens/psk"'
PSK_SHA=$(sha "$PSK"); PSK=""
pi "set -e
sudo -n sed -i -e 's/^apiary = .*/apiary = Apiario/' -e 's/^hive = .*/hive = Colmena/' \
	-e 's/^node_temp = .*/node_temp = ${ADDR[temp]}/' -e 's/^node_weight = .*/node_weight = ${ADDR[peso]}/' \
	/etc/apisens/apisens.conf
printf '%s\n' '$SERIE' | sudo -n tee /etc/apisens/serial > /dev/null
sudo -n sh -c 'cd /var/lib/apisens && rm -f apisens.db apisens.db-wal apisens.db-shm user.conf configured \
	reference.conf precision.csv ap_key.request ap_reset.request && ls -A'
echo 'Datos de usuario borrados; configuración del kit:'; grep -E '^(apiary|hive|node_)' /etc/apisens/apisens.conf"
scp -q "$HERE/kit_secrets.sh" "$PI:/tmp/kit_secrets.sh"
pi 'sudo -n bash /tmp/kit_secrets.sh wifi --nuevo > /dev/null && sudo -n bash /tmp/kit_secrets.sh pin --nuevo > /dev/null; rm -f /tmp/kit_secrets.sh'
KEY=$(pi 'sudo -n head -n 1 /etc/apisens/ap_label_key')
PIN=$(pi 'sudo -n head -n 1 /etc/apisens/tech_pin')
SSID=$(pi 'nmcli -g 802-11-wireless.ssid connection show ApiSens-AP')
grep -q ",$(sha "$KEY")," "$REG" && { echo "Clave Wi-Fi repetida en el registro: vuelva a correr el script."; exit 1; }
echo "Red Wi-Fi: $SSID (clave y PIN nuevos generados en la Raspberry)"

# ---------------------------------------------------------------- 5. comprobación
paso "Arranque y comprobación"
pi 'sudo -n systemctl restart apisensd'
ok=""
for i in $(seq 1 40); do
	s=$(pi 'curl -s -m 2 http://127.0.0.1:8080/api/status' 2>/dev/null || true)
	if echo "$s" | grep -q '"kind":"temp"[^}]*"state":"ok"' && echo "$s" | grep -q '"kind":"weight"[^}]*"state":"ok"'; then
		ok=1; break
	fi
	sleep 3
done
[ -n "$ok" ] || { echo "Los nodos no entregan datos: revise y vuelva a correr el script."; exit 1; }
echo "$s" | grep -q '"configured":false' || { echo "El equipo no quedó en modo instalación."; exit 1; }
echo "Los dos nodos entregan datos; el equipo está en modo instalación."

# ---------------------------------------------------------------- 6. registro y etiqueta
paso "Registro de fábrica y etiqueta"
echo "$SERIE,$(date -Iseconds),$SSID,$PSK_SHA,$(sha "$KEY"),$DATASET_SHA" >> "$REG"
ET="$FAB/etiquetas/$SERIE"
( umask 077
  printf 'ApiSens  ·  %s\n\nRed Wi-Fi:  %s\nClave:      %s\nPágina:     http://10.42.0.1:8080/\n' "$SERIE" "$SSID" "$KEY" > "$ET.etiqueta.txt"
  printf 'ApiSens %s - hoja de soporte (no va en la etiqueta)\nPIN del técnico: %s\n' "$SERIE" "$PIN" > "$ET.soporte.txt"
  if command -v qrencode > /dev/null; then
	qrencode -o "$ET.qr.png" "WIFI:T:WPA;S:$SSID;P:$KEY;;"
  fi )
KEY="" PIN=""
echo "Etiqueta:        $ET.etiqueta.txt$( [ -f "$ET.qr.png" ] && echo " y $ET.qr.png")"
echo "Hoja de soporte: $ET.soporte.txt"
echo
echo "Kit $SERIE listo."
