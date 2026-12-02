#!/bin/bash
# ApiSens F8: watch who is on the device's own Wi-Fi, to test two phones at
# once (S-01 finding, 27 Nov). Read only; no sudo. Run on the Pi:
#   bash ~/apisens/ap_watch.sh [seconds]      (default 180)
# Prints every 3 s the stations on uap0 (MAC shortened) and the AP events of
# NetworkManager's supplicant since the start.
DUR=${1:-180}
END=$((SECONDS + DUR))
START=$(date '+%F %T')
short() { sed -E 's/([0-9a-f]{2}:){3}([0-9a-f]{2}:[0-9a-f]{2}:[0-9a-f]{2})/xx:xx:xx:\2/Ig'; }
echo "Observando uap0 durante $DUR s desde $START. Conecte los dos celulares ahora."
while [ $SECONDS -lt $END ]; do
	ST=$(/usr/sbin/iw dev uap0 station dump 2>&1 | awk '/^Station/ {print $2}' | short | tr '\n' ' ')
	N=$(printf '%s' "$ST" | wc -w)
	echo "$(date +%T) estaciones=$N $ST"
	sleep 3
done
echo "== eventos del AP desde $START =="
journalctl -b --no-pager --since "$START" 2>/dev/null | grep -E "uap0: (AP-STA|EAPOL)|DHCPACK\(uap0\)|brcmf" | short
