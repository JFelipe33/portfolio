#!/bin/bash
# ApiSens F8: prueba del punto de acceso propio "ApiSens-XXXX" (MASTER §15.21).
# Corre en la Pi, como root (sudo), desde una terminal interactiva:
#   sudo bash ~/apisens/ap_test.sh up      crea el AP; se revierte solo a los 5 min
#   sudo bash ~/apisens/ap_test.sh keep    cancela la reversión (el AP dura hasta reiniciar)
#   sudo bash ~/apisens/ap_test.sh down    quita el AP ya
#   bash ~/apisens/ap_test.sh status       solo lectura
# Qué toca: una interfaz virtual uap0 (no sobrevive a un reinicio) y un perfil de
# NetworkManager "ApiSens-AP" con autoconnect=no. No toca wlan0, sus redes
# guardadas, config.txt ni el arranque. Mientras el AP está arriba, NetworkManager
# (ipv4.method shared) activa el reenvío IP y NAT hacia la red de wlan0.
# La clave del AP se escribe a mano y no se muestra ni pasa por la línea de comandos.
set -u
CON=ApiSens-AP
IF=uap0
REVERT=apisens-ap-revert
IW=/usr/sbin/iw

status() {
	echo "== $(date '+%F %T') estado =="
	$IW dev | grep -E "Interface|type|channel|ssid"
	nmcli -t -f NAME,DEVICE,STATE connection show --active
	ip -4 -brief addr show 2>/dev/null | grep -E "wlan0|$IF" || true
	systemctl list-timers --all --no-pager 2>/dev/null | grep "$REVERT" || echo "sin reversion programada"
}

need_root() {
	if [ "$(id -u)" -ne 0 ]; then echo "Esto necesita sudo."; exit 1; fi
}

remove_ap() {
	nmcli connection delete "$CON" 2>/dev/null
	$IW dev "$IF" del 2>/dev/null
}

case "${1:-status}" in
status)
	status
	;;
up)
	need_root
	if $IW dev | grep -q "Interface $IF" || nmcli -t -f NAME connection show | grep -qx "$CON"; then
		echo "Ya existe $IF o el perfil $CON: use 'down' primero."; exit 1
	fi
	CH=$($IW dev wlan0 info | awk '/channel/ {print $2; exit}')
	MAC=$(cat /sys/class/net/wlan0/address)
	SSID="ApiSens-$(echo "$MAC" | tr -d ':' | tail -c 5 | tr 'a-f' 'A-F')"
	if [ -z "$CH" ]; then echo "wlan0 no está conectada: no sé qué canal usar. No se cambió nada."; exit 1; fi
	echo "Red: $SSID, canal $CH (el de wlan0), 10.42.0.1/24."
	echo "Ahora invente la clave NUEVA de esta red (no es la de Linux ni la de otra red): la pedirá el celular."
	read -r -s -p "Clave nueva del punto de acceso (8 a 63 caracteres): " K; echo
	read -r -s -p "Repítala: " K2; echo
	if [ "$K" != "$K2" ] || [ ${#K} -lt 8 ] || [ ${#K} -gt 63 ]; then
		unset K K2; echo "Las claves no coinciden o el largo no sirve. No se cambió nada."; exit 1
	fi
	unset K2
	# 1) la reversión, antes de tocar nada
	systemd-run --quiet --on-active=5min --unit="$REVERT" /bin/sh -c \
		"nmcli connection delete $CON; $IW dev $IF del" || { unset K; echo "No se pudo programar la reversión. No se cambió nada."; exit 1; }
	echo "Reversión automática programada en 5 min ($REVERT.timer)."
	# 2) interfaz virtual (desaparece al reiniciar)
	if ! $IW dev wlan0 interface add "$IF" type __ap; then
		unset K; systemctl stop "$REVERT.timer"; echo "No se pudo crear $IF. No se cambió nada más."; exit 1
	fi
	sleep 2
	# 3) perfil del AP; la clave entra por stdin de nmcli (printf es interno de bash: no aparece en ps)
	if ! nmcli connection add type wifi ifname "$IF" con-name "$CON" autoconnect no ssid "$SSID" \
		mode ap 802-11-wireless.band bg 802-11-wireless.channel "$CH" \
		ipv4.method shared ipv4.addresses 10.42.0.1/24 ipv6.method disabled \
		wifi-sec.key-mgmt wpa-psk wifi-sec.proto rsn wifi-sec.pairwise ccmp wifi-sec.group ccmp \
		wifi-sec.pmf disable > /dev/null; then
		unset K; remove_ap; systemctl stop "$REVERT.timer"; echo "No se pudo crear el perfil. Revertido."; exit 1
	fi
	printf 'set wifi-sec.psk %s\nsave\nquit\n' "$K" | nmcli connection edit "$CON" > /dev/null
	unset K
	# 4) subir el AP
	if ! nmcli --wait 30 connection up "$CON"; then
		echo "El AP no subió. Revierto ahora."; remove_ap; systemctl stop "$REVERT.timer"; status; exit 1
	fi
	status
	echo
	echo "Listo. Compruebe en los próximos 5 minutos:"
	echo "  1. Que SSH sigue respondiendo por la red de siempre."
	echo "  2. Que un celular ve '$SSID', se conecta con la clave que acaba de inventar y abre http://10.42.0.1:8080/"
	echo "Si todo va bien y quiere conservarlo hasta el próximo reinicio: sudo bash $0 keep"
	echo "Si no hace nada, a los 5 minutos se quita solo."
	;;
keep)
	need_root
	systemctl stop "$REVERT.timer" && echo "Reversión cancelada; el AP dura hasta reiniciar o 'down'."
	;;
down)
	need_root
	systemctl stop "$REVERT.timer" 2>/dev/null
	remove_ap
	status
	;;
*)
	echo "Uso: $0 up|keep|down|status"; exit 2
	;;
esac
