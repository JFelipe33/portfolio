"""I-07 (RF-11, TBD-07): compare apisensd's /api/metrics with the system's own
tools, read at the same moment, on the Raspberry Pi. Standard library only.

Usage (on the Pi):  python3 i07_compare.py [http://127.0.0.1:8080] [--pid PID]

For each metric it prints the web value, the tool value, the difference and
whether it is inside the proposed tolerance (TBD-07). The web serves the sample
taken in the last poll cycle (up to poll_s old), so for counters that keep
moving (network bytes) the tool must be >= the web value and the gap must be
explained by the measured rate times the sample's age (plus 16 KiB). Memory
gets 10 MiB for the same reason. "lo" is left out (MASTER §8 asks for wlan0 and
wpan0; the test's own HTTP requests move it). Exit code 0 if all are inside.
"""
import json, re, subprocess, sys, time, urllib.request

base = next((a for a in sys.argv[1:] if a.startswith("http")), "http://127.0.0.1:8080")
pid = None
if "--pid" in sys.argv:
    pid = sys.argv[sys.argv.index("--pid") + 1]


def metrics():
    with urllib.request.urlopen(base + "/api/metrics", timeout=5) as r:
        return json.load(r)


def sh(cmd):
    return subprocess.run(cmd, shell=True, capture_output=True, text=True).stdout


rows, ok_all = [], True


def check(name, web, tool, tol, unit, note=""):
    global ok_all
    diff = web - tool
    ok = abs(diff) <= tol
    ok_all &= ok
    rows.append((name, web, tool, diff, tol, unit, "OK" if ok else "FUERA", note))


a = metrics()
free = sh("free -k")
df = sh("df -B1 --output=size,avail /var/lib | tail -1")
ipl = sh("ip -s link")
ss = sh("ss -Htuln")
if pid is None:  # the process that answers on this port
    port = base.rsplit(":", 1)[-1].strip("/")
    pid = sh(f"ss -Htlnp 'sport = :{port}' 2>/dev/null | grep -o 'pid=[0-9]*' | head -1 | cut -d= -f2").strip()
ps = sh(f"ps -o rss= -p {pid}") if pid else ""
b = metrics()
top = sh("top -bn2 -d3 | grep '^%Cpu' | tail -1")
c = metrics()  # its CPU sample covers about the same seconds as top's second pass

# memory: "available" column of free (kB)
m = re.search(r"^Mem:\s+(\d+)\s+(\d+)\s+(\d+)\s+(\d+)\s+(\d+)\s+(\d+)", free, re.M)
if m:
    check("RAM total (kB)", b["mem"]["total_kb"], int(m.group(1)), 0, "kB")
    check("RAM disponible (kB)", b["mem"]["avail_kb"], int(m.group(6)), 10240, "kB",
          f"muestra de hace {b['sample_ms_ago'] / 1000:.1f} s")
s = re.search(r"^Swap:\s+(\d+)\s+(\d+)", free, re.M)
if s:
    check("Swap usada (kB)", b["mem"]["swap_total_kb"] - b["mem"]["swap_free_kb"], int(s.group(2)), 2048, "kB")
if ps.strip():
    check("RSS de apisensd (kB)", b["proc"]["rss_kb"], int(ps.split()[0]), 512, "kB", f"pid {pid}")
d = df.split()
if len(d) == 2:
    check("Disco total (B)", b["disk"]["total_b"], int(d[0]), 0, "B")
    check("Disco libre (B)", b["disk"]["free_b"], int(d[1]), 8 * 1024 * 1024, "B", "la base y los logs crecen")
age_s = b["sample_ms_ago"] / 1000.0
for ifc in b["ifs"]:
    if ifc["name"] == "lo" or not ifc["present"]:
        continue
    blk = re.search(rf"\d+: {ifc['name']}[:@].*?RX:.*?\n\s+(\d+)\s+(\d+).*?TX:.*?\n\s+(\d+)\s+(\d+)", ipl, re.S)
    if not blk:
        continue
    for key, rate, tool in (("rx_bytes", ifc["rx_bps"], int(blk.group(1))),
                            ("tx_bytes", ifc["tx_bps"], int(blk.group(3)))):
        web = ifc[key]
        allowed = rate * (age_s + 1.0) * 2 + 16384  # rate x age, doubled for bursts, + 16 KiB
        gap = tool - web
        ok = 0 <= gap <= allowed
        # report as web vs tool with the allowance as tolerance; negative gap is always wrong
        check(f"{ifc['name']} {key}", web, tool, allowed if gap >= 0 else -1, "B",
              f"sistema - web = {gap} B; tasa {rate:.0f} B/s, muestra de hace {age_s:.1f} s")
web_ports = {(p["proto"].rstrip("6"), p["port"]) for p in b["ports"]}
tool_ports = set()
for line in ss.splitlines():
    f = line.split()
    if len(f) >= 5:
        port = int(f[4].rsplit(":", 1)[-1]) if f[4].rsplit(":", 1)[-1].isdigit() else 0
        if port:
            tool_ports.add((f[0], port))
missing, extra = tool_ports - web_ports, web_ports - tool_ports
check("Puertos (diferencias)", len(missing | extra), 0, 0, "",
      f"solo ss: {sorted(missing)} solo web: {sorted(extra)}" if missing or extra else "mismo conjunto")
t = re.search(r"([\d.]+)\s*id", top)
if t and c.get("cpu_pct") is not None:
    check("CPU total (%)", c["cpu_pct"], 100 - float(t.group(1)), 5.0, "pp", "ventanas de 3-5 s, no identicas")

print(f"I-07 {time.strftime('%F %T')}  web={base}")
print(f"{'Metrica':28s} {'web':>14s} {'sistema':>14s} {'dif':>10s} {'tol':>10s}  estado  nota")
for n, w, tl, df_, tol, u, st, note in rows:
    print(f"{n:28s} {w:14.1f} {tl:14.1f} {df_:10.1f} {tol:10.1f}  {st:6s}  {note}")
print("RESULTADO:", "todo dentro de la tolerancia" if ok_all else "hay metricas fuera de la tolerancia")
sys.exit(0 if ok_all else 1)
