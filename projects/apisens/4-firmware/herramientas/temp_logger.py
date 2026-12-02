"""Log the node's last good DS18B20 reading to CSV, stamped with the PC's clock.

Usage (WSL, Zephyr environment active):
    python temp_logger.py <seconds> <interval_s> <out.csv> [--port PORT]

Columns: hora_pc, t_nodo_C, edad_s (age of the reading), lecturas, fallidas.
Used for I-01 (comparison against the real temperature).
"""
import argparse, datetime, re, time, serial

DEFAULT_PORT = "/dev/serial/by-id/usb-Espressif_USB_JTAG_serial_debug_unit_E8:F6:0A:FB:DC:B8-if00"
GOOD = re.compile(r"last good: (-?[\d.]+) C, (\d+) s ago")
READS = re.compile(r"reads:\s+(\d+) in \d+ s: (\d+) failed")

ap = argparse.ArgumentParser()
ap.add_argument("seconds", type=float)
ap.add_argument("interval", type=float)
ap.add_argument("out")
ap.add_argument("--port", default=DEFAULT_PORT)
a = ap.parse_args()

s = serial.Serial(a.port, 115200, timeout=0.2)
with open(a.out, "w") as f:
    f.write("hora_pc,t_nodo_C,edad_s,lecturas,fallidas\n")
    end = time.time() + a.seconds
    while time.time() < end:
        t0 = time.time()
        s.reset_input_buffer()
        s.write(b"soilsense stats\r\n")
        buf = b""
        while time.time() - t0 < 1.5:
            buf += s.read(4096)
        txt = buf.decode(errors="replace")
        g, r = GOOD.search(txt), READS.search(txt)
        row = ",".join([
            datetime.datetime.now().strftime("%H:%M:%S"),
            g.group(1) if g else "", g.group(2) if g else "",
            r.group(1) if r else "", r.group(2) if r else "",
        ])
        print(row)
        f.write(row + "\n")
        f.flush()
        time.sleep(max(0, a.interval - (time.time() - t0)))
s.close()
