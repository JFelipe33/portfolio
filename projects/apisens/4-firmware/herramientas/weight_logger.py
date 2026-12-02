"""Log the weight node's reading to CSV, stamped with the PC's clock.

Usage (WSL, Zephyr environment active, serial monitor closed):
    python weight_logger.py <seconds> <interval_s> <out.csv> --port /dev/serial/by-id/<...>

Every interval it sends "apisens stats" and records:
    hora_pc, kg (last good, empty if none), edad_s, raw_uV, lecturas, fallidas, rechazadas
Use it for: noise with the platform empty (raw), drift over time, the
"tare after reboot" check, and to see what happens when a wire is pulled.
"""
import argparse, datetime, re, sys, time

import serial

GOOD = re.compile(r"last good:\s+(-?[\d.]+) kg, (\d+) s ago")
RAW = re.compile(r"last raw:\s+(-?[\d.]+|nan) uV", re.I)
READS = re.compile(r"reads:\s+(\d+) in \d+ s: (\d+) failed \([\d.]+ %\), (\d+) rejected")

ap = argparse.ArgumentParser()
ap.add_argument("seconds", type=float)
ap.add_argument("interval", type=float)
ap.add_argument("out")
ap.add_argument("--port", required=True, help="/dev/serial/by-id/usb-Espressif_..._<MAC>-if00")
a = ap.parse_args()

try:
    s = serial.Serial(a.port, 115200, timeout=0.2)
except serial.SerialException as e:
    sys.exit(f"No se pudo abrir {a.port}: {e}\n¿usbipd attach? ¿hay un monitor abierto?")

with open(a.out, "w") as f:
    f.write("hora_pc,kg,edad_s,raw_uV,lecturas,fallidas,rechazadas\n")
    end = time.time() + a.seconds
    while time.time() < end:
        t0 = time.time()
        s.reset_input_buffer()
        s.write(b"apisens stats\r\n")
        buf = b""
        while time.time() - t0 < 1.5:
            buf += s.read(4096)
        txt = buf.decode(errors="replace")
        g, r, n = GOOD.search(txt), RAW.search(txt), READS.search(txt)
        row = [datetime.datetime.now().strftime("%H:%M:%S"),
               g.group(1) if g else "", g.group(2) if g else "",
               r.group(1) if r else "",
               n.group(1) if n else "", n.group(2) if n else "", n.group(3) if n else ""]
        line = ",".join(row)
        print(line, flush=True)
        f.write(line + "\n")
        f.flush()
        time.sleep(max(0, a.interval - (time.time() - t0)))
s.close()
