#!/bin/bash
# ApiSens: secrets of one kit, generated at random on the device (F8, after
# S-01, decisions of the team on 27 Nov 2026). Run on the Pi as root:
#   sudo bash ~/apisens/kit_secrets.sh pin        technician PIN (6 digits) -> /etc/apisens/tech_pin
#   sudo bash ~/apisens/kit_secrets.sh wifi       factory Wi-Fi key of THIS kit (no shared default
#                                                 key, ETSI EN 303 645 §5.1) -> AP + /etc/apisens/ap_label_key
#   sudo bash ~/apisens/kit_secrets.sh restore    put the label key back on the AP (forgotten key, F9 reset)
# The values are printed ONCE on this terminal: write the Wi-Fi key on the
# device's label and the PIN on the support sheet. Do not paste them in chats,
# files of the project or git.
set -u
CON=ApiSens-AP
DIR=/etc/apisens

if [ "$(id -u)" -ne 0 ]; then echo "Esto necesita sudo."; exit 1; fi
umask 077
mkdir -p "$DIR"

# n random characters from an alphabet without look-alikes (no 0/O, 1/l/I)
rand_from() {
	local alphabet=$1 n=$2 out="" b
	while [ ${#out} -lt "$n" ]; do
		b=$(od -An -N1 -tu1 /dev/urandom | tr -d ' ')
		# reject the top values so every character is equally likely
		if [ "$b" -lt $((256 - 256 % ${#alphabet})) ]; then
			out+=${alphabet:$((b % ${#alphabet})):1}
		fi
	done
	printf '%s' "$out"
}

set_ap_key() { # $1 = key; via stdin of nmcli (printf is a builtin: not in ps)
	printf 'set wifi-sec.psk %s\nsave\nquit\n' "$1" | nmcli connection edit "$CON" > /dev/null
}

case "${1:-}" in
pin)
	if [ -s "$DIR/tech_pin" ] && [ "${2:-}" != "--nuevo" ]; then
		echo "Ya hay un PIN de técnico. Para cambiarlo: sudo bash $0 pin --nuevo"; exit 1
	fi
	P=$(rand_from 0123456789 6)
	printf '%s\n' "$P" > "$DIR/tech_pin.tmp" && chmod 600 "$DIR/tech_pin.tmp" && mv "$DIR/tech_pin.tmp" "$DIR/tech_pin"
	echo "PIN de técnico (anótelo en la hoja de soporte, NO en la etiqueta del usuario):"
	echo
	echo "    $P"
	echo
	echo "Se aplica al reiniciar el servicio: sudo systemctl restart apisensd"
	P=""
	;;
wifi)
	if ! nmcli -t -f NAME connection show | grep -qx "$CON"; then
		echo "No existe el perfil $CON (créelo con ap_test.sh up)."; exit 1
	fi
	if [ -s "$DIR/ap_label_key" ] && [ "${2:-}" != "--nuevo" ]; then
		echo "Este kit ya tiene clave de etiqueta. Para generar otra: sudo bash $0 wifi --nuevo"; exit 1
	fi
	K=$(rand_from abcdefghijkmnpqrstuvwxyz23456789 10)
	printf '%s\n' "$K" > "$DIR/ap_label_key.tmp" && chmod 600 "$DIR/ap_label_key.tmp" && mv "$DIR/ap_label_key.tmp" "$DIR/ap_label_key"
	set_ap_key "$K"
	SSID=$(nmcli -g 802-11-wireless.ssid connection show "$CON")
	echo "Red: $SSID"
	echo "Clave de fábrica de ESTE kit (escríbala en la etiqueta del equipo):"
	echo
	echo "    $K"
	echo
	K=""
	if nmcli -t -f NAME connection show --active | grep -qx "$CON"; then
		echo "Reiniciando la red: los celulares conectados se desconectan y deben usar la clave nueva."
		nmcli --wait 30 connection up "$CON" > /dev/null && echo "Red activa con la clave nueva."
	fi
	;;
restore)
	if [ ! -s "$DIR/ap_label_key" ]; then echo "No hay clave de etiqueta guardada (use 'wifi')."; exit 1; fi
	set_ap_key "$(head -n 1 "$DIR/ap_label_key")"
	echo "La red vuelve a la clave de la etiqueta."
	nmcli -t -f NAME connection show --active | grep -qx "$CON" && nmcli --wait 30 connection up "$CON" > /dev/null
	;;
*)
	echo "Uso: sudo bash $0 pin|wifi|restore [--nuevo]"; exit 2
	;;
esac
