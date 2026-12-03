#!/usr/bin/env python3
"""Pruebas funcionales con la placa conectada por su USB nativo (no forma parte de verificar_todo).

Habla el protocolo de `firmware/lib/protocolo/protocolo.md` con la implementación de
referencia en Python (`tests/ref_protocolo/protocolo_ref.py`) y mide desde el PC:
conexión y ESTADO, periodo del CREDITO, ida y vuelta de PING, tiempo de ACK de cada
orden (REQ-09 sin la aplicación), PRESET con audio (OCUPADO) y 10 s de audio regulado
por créditos (vacíos = ALARMA). Lo que pide osciloscopio o analizador queda fuera.

Uso: python scripts/prueba_placa.py [COM17] [--segundos 10]
Sin puerto, busca la placa por su VID/PID (2FE3:00D5).
"""
from __future__ import annotations

import argparse
import binascii
import functools
import json
import math
import struct
import sys
import threading
import time
from pathlib import Path

import serial

RAIZ = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(RAIZ / "tests" / "ref_protocolo"))
import protocolo_ref as P  # noqa: E402

VID_PLACA, PID_PLACA = 0x2FE3, 0x00D5  # enlace_usb.h


def buscar_placa() -> str | None:
    from serial.tools import list_ports
    for p in list_ports.comports():
        if p.vid == VID_PLACA and p.pid == PID_PLACA:
            return p.device
    return None


class Enlace:
    def __init__(self, puerto: str):
        s = serial.Serial()
        s.port, s.baudrate, s.timeout = puerto, 115200, 0.002  # en USB los baudios no importan
        s.dtr = False
        s.rts = False
        s.open()
        self.s = s
        self.seq = 0
        self.dec = P.Decodificador()
        self.eventos: list[tuple[float, str, dict]] = []
        self.cv = threading.Condition()
        self.vivo = True
        self.hilo = threading.Thread(target=self._leer, daemon=True)
        self.hilo.start()

    def _leer(self) -> None:
        while self.vivo:
            datos = self.s.read(4096)
            if not datos:
                continue
            t = time.perf_counter()
            self.dec.alimentar(datos)
            nuevas = self.dec.tramas[:]
            self.dec.tramas.clear()
            with self.cv:
                for cruda in nuevas:
                    tipo, seq = cruda[0], struct.unpack_from("<H", cruda, 1)[0]
                    carga = cruda[5:-2]
                    nombre = P.NOMBRE_TIPO.get(tipo, f"0x{tipo:02x}")
                    try:
                        _, campos = P.interpretar(tipo, carga)
                    except Exception:  # noqa: BLE001
                        campos = {}
                    campos["_seq"] = seq
                    self.eventos.append((t, nombre, campos))
                self.cv.notify_all()

    def enviar(self, nombre: str, campos: dict | None = None, carga: bytes | None = None) -> tuple[int, float]:
        if carga is None:
            carga = P.empaquetar(nombre, campos or {})
        seq = self.seq
        self.seq = (self.seq + 1) & 0xFFFF
        t = time.perf_counter()
        self.s.write(trama_rapida(P.TIPOS[nombre], seq, carga))
        return seq, t

    def esperar(self, cond, desde: float, plazo: float = 0.5):
        fin = time.perf_counter() + plazo
        with self.cv:
            while True:
                for ev in self.eventos:
                    if ev[0] >= desde and cond(ev):
                        return ev
                resto = fin - time.perf_counter()
                if resto <= 0:
                    return None
                self.cv.wait(resto)

    def cerrar(self) -> None:
        self.vivo = False
        self.hilo.join(1)
        self.s.close()


def orden_con_ack(e: Enlace, nombre: str, campos: dict) -> tuple[float | None, str]:
    seq, t = e.enviar(nombre, campos)
    ev = e.esperar(lambda v: v[1] == "ACK" and v[2].get("seq") == seq, t, 0.5)
    if ev is None:
        return None, "sin ACK"
    return (ev[0] - t) * 1000, P.NOMBRE_RES[ev[2]["resultado"]]


def cobs_rapido(datos: bytes) -> bytes:
    """COBS como P.cobs_codificar (tras un grupo de 254 al final no va un grupo vacío)."""
    salida = bytearray()
    partes = datos.split(b"\x00")
    for i, parte in enumerate(partes):
        resto = parte
        while len(resto) >= 254:
            salida += b"\xff" + resto[:254]
            resto = resto[254:]
        if i < len(partes) - 1 or resto or not parte:
            salida += bytes([len(resto) + 1]) + resto
    return bytes(salida)


def trama_rapida(tipo: int, seq: int, carga: bytes) -> bytes:
    """Lo mismo que P.trama, pero a la velocidad que piden 100 bloques de audio por
    segundo: la referencia calcula el CRC bit a bit y COBS byte a byte (unos 40 ms por
    trama de audio). binascii.crc_hqx con 0xFFFF es el mismo CRC-16/CCITT-FALSE."""
    cuerpo = struct.pack("<BHH", tipo, seq, len(carga)) + carga
    return cobs_rapido(cuerpo + struct.pack("<H", binascii.crc_hqx(cuerpo, 0xFFFF))) + b"\x00"


@functools.lru_cache(maxsize=8)
def tono(bloque: int, f: float = 1000.0, amp: float = 0.5) -> bytes:
    """Un bloque de tono en PCM de 24 bits, igual en los dos canales. A 96 kHz un bloque
    tiene 10 periodos exactos de 1 kHz: todos los bloques son iguales (se llama con 0)."""
    n0 = bloque * P.MUESTRAS_POR_BLOQUE
    m = [int(amp * 8388607 * math.sin(2 * math.pi * f * (n0 + i) / P.FS_HZ))
         for i in range(P.MUESTRAS_POR_BLOQUE)]
    return P.empaquetar("AUDIO", {"muestras": [x for v in m for x in (v, v)]})


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("puerto", nargs="?", default=None)
    ap.add_argument("--segundos", type=float, default=10.0)
    a = ap.parse_args()
    r: dict = {}
    puerto = a.puerto or buscar_placa()
    if puerto is None:
        print("No encuentro la placa (VID 2FE3, PID 00D5). ¿Está conectado el conector USB?")
        return 1
    e = Enlace(puerto)
    try:
        # Se reintenta CONECTAR cada 100 ms, como hace la aplicación.
        time.sleep(0.2)
        e.s.write(b"\x00")
        sesion = int(time.time()) & 0x7FFFFFFF or 1
        ev = None
        for _ in range(10):
            _, t = e.enviar("CONECTAR", {"sesion": sesion})
            ev = e.esperar(lambda v: v[1] == "ESTADO", t, 0.1)
            if ev is not None:
                break
        r["estado"] = None if ev is None else {k: v for k, v in ev[2].items() if not k.startswith("_")}
        r["estado_ms"] = None if ev is None else round((ev[0] - t) * 1000, 2)
        if ev is None:
            print("FALLA: la placa no respondió ESTADO a CONECTAR")
            print(json.dumps(r, indent=1))
            return 1

        time.sleep(1.0)
        t1 = time.perf_counter()
        time.sleep(1.0)
        cred = [v for v in e.eventos if v[1] == "CREDITO" and t1 <= v[0]]
        dt = [(b[0] - a_[0]) * 1000 for a_, b in zip(cred, cred[1:])]
        r["creditos_en_1s"] = len(cred)
        r["credito_periodo_ms"] = {"medio": round(sum(dt) / len(dt), 2), "max": round(max(dt), 2)} if dt else None
        r["credito_sesion_ok"] = all(v[2].get("sesion") == sesion for v in cred)

        rtt = []
        for i in range(20):
            _, t = e.enviar("PING", {"marca": i})
            ev = e.esperar(lambda v, i=i: v[1] == "PONG" and v[2].get("marca") == i, t, 0.5)
            rtt.append(None if ev is None else (ev[0] - t) * 1000)
            time.sleep(0.02)
        ok = [x for x in rtt if x is not None]
        r["ping_ms"] = {"n": len(ok), "max": round(max(ok), 2), "medio": round(sum(ok) / len(ok), 2)} if ok else None

        acks = []
        for i in range(20):
            g = 600 if i % 2 else -600
            ms, res = orden_con_ack(e, "SET_BANDA", {"banda": 2, "tipo": 1, "f0_hz": 1000, "ganancia_cdb": g, "q_mil": 1000})
            acks.append((ms, res))
            time.sleep(0.05)
        for nombre, campos in [("SET_VOLUMEN", {"volumen_pct": 50, "bypass": 0}),
                               ("SILENCIO", {"activo": 1}), ("SILENCIO", {"activo": 0}),
                               ("SET_BANDA", {"banda": 2, "tipo": 1, "f0_hz": 1000, "ganancia_cdb": 0, "q_mil": 1000}),
                               ("SET_BANDA", {"banda": 0, "tipo": 0, "f0_hz": 80, "ganancia_cdb": 1250, "q_mil": 707})]:
            ms, res = orden_con_ack(e, nombre, campos)
            acks.append((ms, res))
        ms_ok = [m for m, _ in acks if m is not None]
        r["ack_ms"] = {"n": len(ms_ok), "max": round(max(ms_ok), 2) if ms_ok else None}
        r["ack_resultados"] = [res for _, res in acks]
        r["rango_rechazado"] = acks[-1][1] == "rango"

        ms, res = orden_con_ack(e, "PRESET", {"operacion": 1, "numero": 4})
        r["preset_guardar_sin_audio"] = {"ms": None if ms is None else round(ms, 1), "resultado": res}

        # Audio regulado por créditos.
        pc = P.CreditosPC(sesion)
        # Punto de partida: la última trama enviada (una orden) sin audio. Sin esto, los
        # CREDITO traen esa seq, que no está en la historia, y no hay crédito hasta la
        # primera trama nueva que la placa procese (protocolo.md §7).
        pc.enviada((e.seq - 1) & 0xFFFF, 0)
        ultimo = 0.0
        bloques = 0
        t0 = time.perf_counter()
        visto = len(e.eventos)
        preset_con_audio = None
        alarmas = []
        while time.perf_counter() - t0 < a.segundos:
            with e.cv:
                nuevos = e.eventos[visto:]
                visto = len(e.eventos)
            for (_, nom, c) in nuevos:
                if nom == "CREDITO":
                    pc.recibir(c["sesion"], c["limite"], c["recibidos"], c["ultima_seq"])
                elif nom == "ALARMA":
                    alarmas.append(c)
            while pc.disponible() >= P.BYTES_AUDIO:
                seq, _ = e.enviar("AUDIO", carga=tono(0))
                pc.enviada(seq, P.BYTES_AUDIO)
                bloques += 1
            if preset_con_audio is None and time.perf_counter() - t0 > a.segundos / 2:
                seq, t = e.enviar("PRESET", {"operacion": 1, "numero": 4})
                pc.enviada(seq, 0)
                preset_con_audio = (seq, t)
            time.sleep(0.002)
        dur = time.perf_counter() - t0
        if preset_con_audio:
            ev = e.esperar(lambda v: v[1] == "ACK" and v[2].get("seq") == preset_con_audio[0], preset_con_audio[1], 0.5)
            r["preset_guardar_con_audio"] = None if ev is None else P.NOMBRE_RES[ev[2]["resultado"]]
        cred_audio = [v for v in e.eventos if v[1] == "CREDITO" and v[0] >= t0]
        consumidos = None
        if len(cred_audio) > 1:
            d_lim = (cred_audio[-1][2]["limite"] - cred_audio[0][2]["limite"]) & 0xFFFFFFFF
            d_t = cred_audio[-1][0] - cred_audio[0][0]
            consumidos = round(d_lim / P.BYTES_AUDIO / d_t, 2)
        r["audio"] = {"segundos": round(dur, 2), "bloques_enviados": bloques,
                      "consumo_placa_bloques_por_s": consumidos,
                      "bloques_por_s": round(bloques / dur, 2), "esperado_por_s": 100.0,
                      "alarmas": alarmas}
        r["errores_decodificador_pc"] = dict(e.dec.errores)
    finally:
        e.cerrar()
    print(json.dumps(r, indent=1, ensure_ascii=False))
    return 0


if __name__ == "__main__":
    sys.exit(main())
