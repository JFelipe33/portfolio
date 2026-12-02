"""Record every console line of a node, stamped with the PC's clock.

Usage (WSL, Zephyr environment active):
    python console_log.py <seconds> <out.log> [--port PORT]

Turns on per-sample logging ("soilsense log on") and asks for "soilsense stats"
every 30 s. Used for the sensor disconnect/reconnect test (I-01).
"""
import argparse, datetime, re, time, serial

DEFAULT_PORT = "/dev/serial/by-id/usb-Espressif_USB_JTAG_serial_debug_unit_E8:F6:0A:FB:DC:B8-if00"
ANSI = re.compile(r"\x1b\[[0-9;]*[A-Za-z]")

ap = argparse.ArgumentParser()
ap.add_argument("seconds", type=float)
ap.add_argument("out")
ap.add_argument("--port", default=DEFAULT_PORT)
a = ap.parse_args()

s = serial.Serial(a.port, 115200, timeout=0.2)
s.write(b"\r\nsoilsense log on\r\n")
buf, end, next_stats = b"", time.time() + a.seconds, time.time()
with open(a.out, "w") as f:
    while time.time() < end:
        if time.time() >= next_stats:
            s.write(b"soilsense stats\r\n")
            next_stats += 30
        buf += s.read(4096)
        while b"\n" in buf:
            line, buf = buf.split(b"\n", 1)
            txt = ANSI.sub("", line.decode(errors="replace")).replace("uart:~$ ", "").strip()
            if txt:
                stamped = f"{datetime.datetime.now():%H:%M:%S} {txt}"
                print(stamped)
                f.write(stamped + "\n")
                f.flush()
    s.write(b"soilsense log off\r\n")
s.close()
