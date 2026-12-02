"""Ask the RCP for its versions over the Pi's UART with Spinel GET (read-only).

Runs on the Raspberry Pi (Python standard library only), before OTBR exists, to
check the Pi <-> RCP link (F3). It only sends PROP_VALUE_GET requests:
PROTOCOL_VERSION, NCP_VERSION and RCP_API_VERSION. Nothing is written to the RCP.

Usage (on the Pi):  python3 spinel_probe.py [/dev/ttyAMA0] [460800]
Must not run while otbr-agent holds the port.
"""
import os, sys, termios, time

PORT = sys.argv[1] if len(sys.argv) > 1 else "/dev/ttyAMA0"
BAUD = int(sys.argv[2]) if len(sys.argv) > 2 else 460800
PROPS = {"PROTOCOL_VERSION": b"\x01", "NCP_VERSION": b"\x02", "RCP_API_VERSION": b"\xb0\x01"}


def fcs16(data):  # CRC-16/X-25, as in HDLC-lite (RFC 1662)
    crc = 0xFFFF
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = (crc >> 1) ^ 0x8408 if crc & 1 else crc >> 1
    return crc ^ 0xFFFF


def hdlc(frame):
    f = frame + fcs16(frame).to_bytes(2, "little")
    out = bytearray(b"\x7e")
    for b in f:
        if b in (0x7E, 0x7D, 0x11, 0x13, 0xF8):
            out += bytes([0x7D, b ^ 0x20])
        else:
            out.append(b)
    return bytes(out + b"\x7e")


def unhdlc(raw):
    frames = []
    for chunk in raw.split(b"\x7e"):
        if len(chunk) < 3:
            continue
        d, esc = bytearray(), False
        for b in chunk:
            if esc:
                d.append(b ^ 0x20); esc = False
            elif b == 0x7D:
                esc = True
            else:
                d.append(b)
        ok = fcs16(bytes(d[:-2])) == int.from_bytes(d[-2:], "little")
        frames.append((bytes(d[:-2]), ok))
    return frames


def unpack_uint(b):  # Spinel packed unsigned int
    v, shift, i = 0, 0, 0
    while True:
        v |= (b[i] & 0x7F) << shift
        if not b[i] & 0x80:
            return v, i + 1
        shift += 7; i += 1


fd = os.open(PORT, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
attr = termios.tcgetattr(fd)
speed = getattr(termios, f"B{BAUD}")
attr[0] = 0; attr[1] = 0; attr[3] = 0
attr[2] = termios.CS8 | termios.CREAD | termios.CLOCAL
attr[4] = attr[5] = speed
termios.tcsetattr(fd, termios.TCSANOW, attr)
termios.tcflush(fd, termios.TCIOFLUSH)

ok_all = True
for tid, (name, prop) in enumerate(PROPS.items(), start=1):
    os.write(fd, hdlc(bytes([0x80 | tid, 0x02]) + prop))  # header, CMD_PROP_VALUE_GET
    raw, end = b"", time.time() + 1.0
    while time.time() < end:
        try:
            raw += os.read(fd, 4096)
        except BlockingIOError:
            time.sleep(0.02)
    answer = None
    for f, good in unhdlc(raw):
        if not good or len(f) < 3 or (f[0] & 0x0F) != tid or f[1] != 0x06:  # PROP_VALUE_IS
            continue
        p, n = unpack_uint(f[2:])
        val = f[2 + n:]
        if name == "NCP_VERSION":
            answer = val.split(b"\0")[0].decode(errors="replace")
        elif name == "PROTOCOL_VERSION":
            major, k = unpack_uint(val); minor, _ = unpack_uint(val[k:])
            answer = f"{major}.{minor}"
        else:
            answer = str(unpack_uint(val)[0])
    print(f"{name:17s} {answer if answer is not None else 'SIN RESPUESTA'}   ({len(raw)} bytes recibidos)")
    ok_all &= answer is not None
os.close(fd)
sys.exit(0 if ok_all else 1)
