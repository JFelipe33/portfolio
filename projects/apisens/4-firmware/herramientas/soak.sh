#!/bin/bash
# ApiSens F10 (S-06, TBD-08): soak monitor. Read only, no sudo. Every 60 s it
# appends one CSV line about the installed service; it never touches it.
#   setsid nohup bash ~/apisens/soak.sh 43200 > /dev/null 2>&1 < /dev/null &   (12 h)
# Output: ~/apisens/soak/soak_<start>.csv. Columns:
#   time, apisensd state, NRestarts, MainPID, RSS kB, CPU % since last line,
#   otbr-agent state, RAM available kB, SoC °C, phones on uap0,
#   temp node state, temp value, temp age s, weight node state, readings stored (temp)
DUR=${1:-43200}
OUT=$HOME/apisens/soak
mkdir -p "$OUT"
F=$OUT/soak_$(date +%Y%m%d_%H%M).csv
HZ=$(getconf CLK_TCK)
echo "time,apisensd,nrestarts,pid,rss_kb,cpu_pct,otbr,mem_avail_kb,soc_c,phones,temp_state,temp_c,temp_age_s,weight_state,temp_rows" > "$F"
prev_t=0; prev_pid=0; prev_ticks=0
END=$((SECONDS + DUR))
while [ $SECONDS -lt $END ]; do
	now=$(date +%s)
	act=$(systemctl is-active apisensd)
	nr=$(systemctl show -p NRestarts --value apisensd)
	pid=$(systemctl show -p MainPID --value apisensd)
	rss=""; cpu=""
	if [ "$pid" != "0" ] && [ -r /proc/$pid/stat ]; then
		rss=$(awk '/^VmRSS/ {print $2}' /proc/$pid/status)
		ticks=$(awk '{print $14 + $15}' /proc/$pid/stat)
		if [ "$pid" = "$prev_pid" ] && [ $prev_t -gt 0 ]; then
			cpu=$(awk -v d=$((ticks - prev_ticks)) -v t=$((now - prev_t)) -v hz="$HZ" 'BEGIN { if (t > 0) printf "%.2f", 100 * d / hz / t }')
		fi
		prev_ticks=$ticks
	fi
	prev_pid=$pid; prev_t=$now
	otbr=$(systemctl is-active otbr-agent)
	mem=$(awk '/^MemAvailable/ {print $2}' /proc/meminfo)
	soc=$(awk '{printf "%.1f", $1 / 1000}' /sys/class/thermal/thermal_zone0/temp 2>/dev/null)
	phones=$(/usr/sbin/iw dev uap0 station dump 2>/dev/null | grep -c '^Station')
	st=$(curl -s -m 5 http://127.0.0.1:8080/api/status)
	row=$(printf '%s' "$st" | python3 -c '
import json, sys
try:
    s = json.load(sys.stdin)
    n = {x["kind"]: x for x in s["nodes"]}
    t, w = n.get("temp", {}), n.get("weight", {})
    vals = (t.get("state"), t.get("value"), t.get("age_s"), w.get("state"))
    print(",".join("" if v is None else str(v) for v in vals))
except Exception:
    print("sin_web,,,")' 2>/dev/null)
	rows=$(curl -s -m 5 'http://127.0.0.1:8080/api/readings?kind=temp&limit=2000' | grep -o '\],\[' | wc -l)
	echo "$(date '+%F %T'),$act,$nr,$pid,$rss,$cpu,$otbr,$mem,$soc,$phones,$row,$rows" >> "$F"
	sleep 60
done
echo "# fin $(date '+%F %T')" >> "$F"
