#!/bin/bash
# ApiSens F8: try the captive portal with an automatic revert (MASTER §0 rule 4).
#   sudo bash ~/apisens/captive_test.sh on     install it; reverts by itself in 5 min
#   sudo bash ~/apisens/captive_test.sh keep   cancel the revert (keeps it, also after reboot)
#   sudo bash ~/apisens/captive_test.sh off    remove it now
# What it touches: one dnsmasq file for NetworkManager's shared connections
# (only the device's own Wi-Fi) and an nftables table that sends port 80 of
# uap0 to 8080 and stops routing phones on uap0 to the outside (a phone with
# Internet never shows the portal). wlan0, its port 80 (nginx) and the Pi's own
# DNS are not touched.
set -u
SRC=$HOME/apisens/linux/systemd/apisens-ap
[ -n "${SUDO_USER:-}" ] && SRC=$(getent passwd "$SUDO_USER" | cut -d: -f6)/apisens/linux/systemd/apisens-ap
DNS=/etc/NetworkManager/dnsmasq-shared.d/apisens-captive.conf
NFT=/etc/apisens/captive.nft
REVERT=apisens-captive-revert

if [ "$(id -u)" -ne 0 ]; then echo "Esto necesita sudo."; exit 1; fi

case "${1:-}" in
on)
	systemd-run --quiet --on-active=5min --unit="$REVERT" /bin/sh -c \
		"rm -f $DNS $NFT; nft delete table ip apisens_captive; systemctl restart apisens-ap" ||
		{ echo "No se pudo programar la reversión. No se cambió nada."; exit 1; }
	echo "Reversión automática en 5 min ($REVERT.timer)."
	install -m 755 "$SRC/apisens-ap" /usr/local/sbin/apisens-ap
	install -D -m 644 "$SRC/apisens-captive.conf" "$DNS"
	install -D -m 644 "$SRC/captive.nft" "$NFT"
	systemctl restart apisens-ap
	systemctl is-active apisens-ap
	nft list table ip apisens_captive
	echo
	echo "Pruebe en 5 min: olvide la red en el celular, conéctese otra vez: la página debe abrirse sola."
	echo "Si todo va bien: sudo bash $0 keep"
	;;
keep)
	systemctl stop "$REVERT.timer" && echo "Reversión cancelada: el portal queda instalado."
	;;
off)
	systemctl stop "$REVERT.timer" 2>/dev/null
	rm -f "$DNS" "$NFT"
	nft delete table ip apisens_captive 2>/dev/null
	systemctl restart apisens-ap
	echo "Portal quitado."
	;;
*)
	echo "Uso: sudo bash $0 on|keep|off"; exit 2
	;;
esac
