#!/bin/bash
# ApiSens F10 (S-03, S-04, TBD-04): watch recovery while a person unplugs and
# plugs back a node (or the Pi's radio). Read only, no sudo. Run on the Pi:
#   bash ~/apisens/recovery_watch.sh [seconds]      (default 300)
# Every second it reads /api/status and prints only CHANGES of each node's
# state, plus at the end, per node: when it was lost and how long it took
# until it answered with a fresh value again (the TBD-04 time).
DUR=${1:-300}
END=$((SECONDS + DUR))
echo "Observando $DUR s desde $(date +%T). Desconecte y vuelva a conectar el nodo cuando quiera."
python3 - "$DUR" <<'PY'
import json, sys, time, urllib.request
dur = float(sys.argv[1]); t_end = time.time() + dur
last, lost_at, log = {}, {}, []
def now(): return time.strftime("%H:%M:%S")
while time.time() < t_end:
    try:
        s = json.load(urllib.request.urlopen("http://127.0.0.1:8080/api/status", timeout=3))
        for n in s["nodes"]:
            if not n["installed"]:
                continue
            k = n["kind"]
            st = n["state"] if n["state"] != "ok" or n["fresh"] else "stale"
            if last.get(k) != st:
                print(f"{now()} {k}: {last.get(k, '-')} -> {st}", flush=True)
                if st in ("unreachable", "stale") and k not in lost_at:
                    lost_at[k] = time.time()
                if st == "ok" and k in lost_at:
                    d = time.time() - lost_at.pop(k)
                    log.append((k, d))
                    print(f"{now()} {k}: RECUPERADO en {d:.0f} s (desde que se detectó la pérdida)", flush=True)
                last[k] = st
    except Exception as e:
        print(f"{now()} sin respuesta de la web: {e}", flush=True)
    time.sleep(1)
print("== resumen ==")
for k, d in log:
    print(f"{k}: recuperado en {d:.0f} s")
for k in lost_at:
    print(f"{k}: NO se recuperó en la ventana")
PY
