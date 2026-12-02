"""Minimal CoAP client for the Raspberry Pi (F4): GET and Observe of the ApiSens
resources over plain CoAP (UDP 5683), Python standard library only.

Usage (on the Pi):
    python3 coap_get.py <node IPv6> [/env/temp] [--observe SECONDS] [--timeout S]

Prints one line per response with the PC-less local time, the CoAP code,
Max-Age, Observe sequence and the decoded CBOR ({"t": °C} or {"w": kg}) or
the text payload of a 5.03. CON notifications are ACKed so the node keeps the
observation (RFC 7641 §4.5). Exit code 0 if at least one 2.05 arrived,
2 on timeout, 3 if only errors came back.
"""
import argparse, os, socket, struct, sys, time

OBSERVE, URI_PATH, CONTENT_FORMAT, MAX_AGE = 6, 11, 12, 14
CON, NON, ACK, RST = 0, 1, 2, 3


def encode_options(opts):
    out, last = b"", 0
    for num, val in sorted(opts, key=lambda o: o[0]):
        delta, length = num - last, len(val)
        last = num

        def nib(x):
            if x < 13:
                return x, b""
            if x < 269:
                return 13, bytes([x - 13])
            return 14, struct.pack("!H", x - 269)

        d, dx = nib(delta)
        l, lx = nib(length)
        out += bytes([(d << 4) | l]) + dx + lx + val
    return out


def uint_bytes(v):
    return b"" if v == 0 else v.to_bytes((v.bit_length() + 7) // 8, "big")


def request(path, token, mid, observe):
    opts = [(URI_PATH, seg.encode()) for seg in path.strip("/").split("/")]
    if observe:
        opts.append((OBSERVE, b""))  # register (value 0)
    hdr = bytes([0x40 | (CON << 4) | len(token), 0x01]) + struct.pack("!H", mid)
    return hdr + token + encode_options(opts)


def parse(msg):
    ver_t_tkl, code, mid = msg[0], msg[1], struct.unpack("!H", msg[2:4])[0]
    mtype, tkl = (ver_t_tkl >> 4) & 3, ver_t_tkl & 0x0F
    token, i, num, opts = msg[4:4 + tkl], 4 + tkl, 0, {}
    while i < len(msg) and msg[i] != 0xFF:
        d, l = msg[i] >> 4, msg[i] & 0x0F
        i += 1

        def ext(x):
            nonlocal i
            if x == 13:
                x = msg[i] + 13; i += 1
            elif x == 14:
                x = struct.unpack("!H", msg[i:i + 2])[0] + 269; i += 2
            return x

        d, l = ext(d), ext(l)
        num += d
        opts[num] = msg[i:i + l]
        i += l
    payload = msg[i + 1:] if i < len(msg) else b""
    return mtype, code, mid, token, opts, payload


def half(b):
    h = struct.unpack("!H", b)[0]
    s, e, f = (h >> 15) & 1, (h >> 10) & 0x1F, h & 0x3FF
    v = (f / 1024) * 2 ** -14 if e == 0 else float("inf") if e == 31 else (1 + f / 1024) * 2 ** (e - 15)
    return -v if s else v


def cbor_map(p):
    """Decode the tiny maps ApiSens sends: {text: float16|float32|float64|uint}."""
    if not p or p[0] & 0xE0 != 0xA0:
        raise ValueError("not a CBOR map")
    n, i, out = p[0] & 0x1F, 1, {}
    for _ in range(n):
        kl = p[i] & 0x1F
        key = p[i + 1:i + 1 + kl].decode(); i += 1 + kl
        t = p[i]
        if t == 0xF9:
            v = half(p[i + 1:i + 3]); i += 3
        elif t == 0xFA:
            v = struct.unpack("!f", p[i + 1:i + 5])[0]; i += 5
        elif t == 0xFB:
            v = struct.unpack("!d", p[i + 1:i + 9])[0]; i += 9
        elif t < 0x18:
            v = t; i += 1
        else:
            raise ValueError(f"CBOR type 0x{t:02x} not handled")
        out[key] = v
    return out


def describe(code, opts, payload):
    cls, det = code >> 5, code & 0x1F
    s = f"{cls}.{det:02d}"
    if MAX_AGE in opts:
        s += f" Max-Age={int.from_bytes(opts[MAX_AGE], 'big')}s"
    if OBSERVE in opts:
        s += f" Observe={int.from_bytes(opts[OBSERVE], 'big')}"
    if payload:
        if int.from_bytes(opts.get(CONTENT_FORMAT, b""), "big") == 60:
            try:
                s += f" CBOR={cbor_map(payload)} ({payload.hex()})"
            except ValueError as e:
                s += f" CBOR? {payload.hex()} ({e})"
        else:
            s += f" texto={payload.decode(errors='replace')!r}"
    return s


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("addr")
    ap.add_argument("path", nargs="?", default="/env/temp")
    ap.add_argument("--port", type=int, default=5683)
    ap.add_argument("--observe", type=float, default=0, help="seconds to keep observing")
    ap.add_argument("--timeout", type=float, default=10)
    a = ap.parse_args()

    sock = socket.socket(socket.AF_INET6, socket.SOCK_DGRAM)
    sock.settimeout(1.0)
    token, mid = os.urandom(4), int.from_bytes(os.urandom(2), "big")
    req = request(a.path, token, mid, a.observe > 0)
    dest = (a.addr, a.port)
    sock.sendto(req, dest)
    print(f"{time.strftime('%T')} -> GET coap://[{a.addr}]:{a.port}{a.path}"
          f"{' (observe %gs)' % a.observe if a.observe else ''}", flush=True)

    start, ok, got, retries = time.time(), False, False, 0
    end = start + (a.observe if a.observe else a.timeout)
    while time.time() < end:
        try:
            msg, src = sock.recvfrom(1500)
        except socket.timeout:
            if not got and time.time() - start > 2 * (retries + 1) and retries < 3:
                retries += 1
                sock.sendto(req, dest)  # CON retransmission of the request
                print(f"{time.strftime('%T')} -> reintento {retries}", flush=True)
            if not got and time.time() - start > a.timeout:
                break
            continue
        mtype, code, rmid, rtoken, opts, payload = parse(msg)
        if mtype == CON:  # notification that wants an ACK
            sock.sendto(bytes([0x40 | (ACK << 4), 0x00]) + struct.pack("!H", rmid), src)
        if rtoken != token:
            continue
        got = True
        ok |= (code >> 5) == 2
        kind = {CON: "CON", NON: "NON", ACK: "ACK", RST: "RST"}[mtype]
        print(f"{time.strftime('%T')} <- {kind} {describe(code, opts, payload)}", flush=True)
        if not a.observe:
            break
        if (code >> 5) != 2:  # an error ends the observation (RFC 7641 §4.2)
            break
    if not got:
        print(f"{time.strftime('%T')} sin respuesta en {a.timeout:g} s", flush=True)
        sys.exit(2)
    sys.exit(0 if ok else 3)


if __name__ == "__main__":
    main()
