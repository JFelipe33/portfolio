"""Send shell commands to a node over its USB console and print the answers.

Usage (WSL, Zephyr environment active):
    python node_console.py [--port PORT] "soilsense stats" "sleep:10" "soilsense log off"

"sleep:N" waits N seconds while printing whatever the node logs.
Default port: the temperature node (MAC E8:F6:0A:FB:DC:B8).
"""
import argparse, re, sys, time, serial

DEFAULT_PORT = "/dev/serial/by-id/usb-Espressif_USB_JTAG_serial_debug_unit_E8:F6:0A:FB:DC:B8-if00"
ANSI = re.compile(r"\x1b\[[0-9;]*[A-Za-z]")

ap = argparse.ArgumentParser()
ap.add_argument("--port", default=DEFAULT_PORT)
ap.add_argument("cmds", nargs="*", default=["soilsense stats"])
a = ap.parse_args()


def read_for(s, secs):
    end, out = time.time() + secs, b""
    while time.time() < end:
        out += s.read(4096)
    return ANSI.sub("", out.decode(errors="replace"))


try:
    s = serial.Serial(a.port, 115200, timeout=0.2)
except serial.SerialException as e:
    sys.exit(f"No se pudo abrir {a.port}: {e}\n¿Hiciste usbipd attach? ¿Hay un monitor abierto?")

read_for(s, 1)
s.write(b"\r\n")
for c in a.cmds:
    if c.startswith("sleep:"):
        print(read_for(s, float(c[6:])), end="")
        continue
    s.write(c.encode() + b"\r\n")
    print(read_for(s, 2.5), end="")
s.close()
