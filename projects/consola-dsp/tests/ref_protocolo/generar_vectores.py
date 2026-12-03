#!/usr/bin/env python3
"""Genera los vectores dorados del protocolo en tests/vectores/*.json.

Usa solo protocolo_ref.py (implementación independiente del C). Los vectores los leen
las pruebas del C (tests/protocolo, a través de vectores_a_c.py) y, en S7, las del C#.
Son deterministas: el azar sale de un xorshift32 con semilla fija, sin depender del
módulo random de Python ni de la versión del intérprete.

Uso:
    python tests/ref_protocolo/generar_vectores.py              # escribe los JSON
    python tests/ref_protocolo/generar_vectores.py --comprobar  # falla si difieren
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

import protocolo_ref as p

RAIZ = Path(__file__).resolve().parent.parent  # tests/
DESTINO = RAIZ / "vectores"


class Azar:
    """xorshift32 (Marsaglia, 2003): reproducible en cualquier lenguaje."""

    def __init__(self, semilla: int):
        self.x = semilla & 0xFFFFFFFF or 1

    def u32(self) -> int:
        x = self.x
        x ^= (x << 13) & 0xFFFFFFFF
        x ^= x >> 17
        x ^= (x << 5) & 0xFFFFFFFF
        self.x = x
        return x

    def entre(self, a: int, b: int) -> int:
        """Entero en [a, b] (el sesgo del módulo no importa aquí)."""
        return a + self.u32() % (b - a + 1)

    def bytes(self, n: int) -> bytes:
        return bytes(self.u32() & 0xFF for _ in range(n))


# ---- CRC y COBS -------------------------------------------------------------------------

def vectores_crc() -> dict:
    az = Azar(0x0C0FFEE1)
    casos = [b"123456789", b"", b"\x00", b"\xff", b"\x00\x00", bytes(range(256))]
    casos += [az.bytes(az.entre(1, 300)) for _ in range(20)]
    return {
        "descripcion": "CRC-16 de las tramas (protocolo.md §3). 'crc' es el valor numérico; "
                       "en la trama va en little endian.",
        "parametros": p.CRC_PARAMETROS,
        "casos": [{"datos": d.hex(), "crc": p.crc16(d)} for d in casos],
    }


def vectores_cobs() -> dict:
    az = Azar(0xC0B5)
    casos = [
        b"", b"\x00", b"\x00\x00", b"\x00\x11\x00", b"\x11\x22\x00\x33", b"\x11\x22\x33\x44",
        b"\x11\x00\x00\x00",
        bytes(range(1, 255)),              # 254 sin ceros: un grupo 0xFF y nada más
        bytes(range(0, 255)),              # cero y 254 sin ceros
        bytes(range(1, 256)),              # 255 sin ceros: 0xFF y un grupo de 1
        bytes(range(2, 256)) + b"\x00",    # 254 sin ceros y un cero
        bytes(range(3, 256)) + b"\x00\x01",
        b"\x01" * 508, b"\x01" * 509, b"\x00" * 10,
    ]
    for _ in range(20):
        datos = bytearray(az.bytes(az.entre(1, 700)))
        for _ in range(az.entre(0, 5)):  # más ceros que el azar uniforme
            datos[az.entre(0, len(datos) - 1)] = 0
        casos.append(bytes(datos))
    salida = []
    for d in casos:
        c = p.cobs_codificar(d)
        assert p.cobs_decodificar(c) == d
        salida.append({"entrada": d.hex(), "salida": c.hex()})
    return {
        "descripcion": "COBS canónico (protocolo.md §2): 'salida' sin el 0x00 delimitador.",
        "casos": salida,
    }


# ---- Mensajes ----------------------------------------------------------------------------

def estado_por_omision() -> dict:
    f0 = [80, 250, 1000, 4000, 10000]
    q = [707, 1000, 1000, 1000, 707]
    return {
        "version": p.VERSION, "silencio": 0, "bypass": 0, "volumen_pct": 50, "preset": 0,
        "sesion": 0, "fs_hz": p.FS_HZ, "bytes_por_bloque": p.BYTES_AUDIO,
        "capacidad_bytes": p.BUFER_BLOQUES * p.BYTES_AUDIO,
        "arranque_bytes": p.ARRANQUE_BLOQUES * p.BYTES_AUDIO, "n_bandas": p.NUM_BANDAS,
        "bandas": [{"tipo": p.BANDAS[k][0], "f0_hz": f0[k], "ganancia_cdb": 0, "q_mil": q[k]}
                   for k in range(p.NUM_BANDAS)],
    }


def banda_azar(az: Azar, k: int) -> dict:
    tipo, fmin, fmax, qmin, qmax = p.BANDAS[k]
    pasos = p.GANANCIA_MAX_CDB // p.GANANCIA_PASO_CDB
    return {"tipo": tipo, "f0_hz": az.entre(fmin, fmax),
            "ganancia_cdb": az.entre(-pasos, pasos) * p.GANANCIA_PASO_CDB,
            "q_mil": az.entre(qmin, qmax)}


def mensajes_validos() -> list[tuple[str, str, int, dict]]:
    """(nombre, tipo, seq, campos) de los mensajes válidos, con los bordes de cada rango."""
    az = Azar(0x5EED0001)
    m: list[tuple[str, str, int, dict]] = []
    n_audio = p.BYTES_AUDIO // p.BYTES_POR_MUESTRA

    m.append(("audio_ceros", "AUDIO", 0, {"muestras": [0] * n_audio}))
    m.append(("audio_menos_uno", "AUDIO", 0xFFFF, {"muestras": [-1] * n_audio}))
    m.append(("audio_extremos", "AUDIO", 1,
              {"muestras": [(-8388608, 8388607, -1, 0, 1, 65536, -65536, 255, -256)[i % 9] for i in range(n_audio)]}))
    m.append(("audio_azar", "AUDIO", 0x1234,
              {"muestras": [az.entre(0, 0xFFFFFF) - 0x800000 for _ in range(n_audio)]}))

    for k, (tipo, fmin, fmax, qmin, qmax) in enumerate(p.BANDAS):
        for f0, g, q in ((fmin, -p.GANANCIA_MAX_CDB, qmin), (fmax, p.GANANCIA_MAX_CDB, qmax),
                         (fmin, 0, qmax), (fmax, -p.GANANCIA_PASO_CDB, qmin)):
            m.append((f"set_banda_{k}_borde", "SET_BANDA", az.entre(0, 0xFFFF),
                      {"banda": k, "tipo": tipo, "f0_hz": f0, "ganancia_cdb": g, "q_mil": q}))
    for i in range(30):
        k = az.entre(0, p.NUM_BANDAS - 1)
        m.append((f"set_banda_azar_{i}", "SET_BANDA", az.entre(0, 0xFFFF),
                  dict(banda=k, **banda_azar(az, k))))

    for vol in (0, 1, 50, 99, 100):
        for byp in (0, 1):
            m.append((f"set_volumen_{vol}_{byp}", "SET_VOLUMEN", az.entre(0, 0xFFFF),
                      {"volumen_pct": vol, "bypass": byp}))
    for act in (0, 1):
        m.append((f"silencio_{act}", "SILENCIO", az.entre(0, 0xFFFF), {"activo": act}))
    total = p.PRESETS_FABRICA + p.PRESETS_USUARIO
    for n in range(total):
        m.append((f"preset_cargar_{n}", "PRESET", az.entre(0, 0xFFFF), {"operacion": 0, "numero": n}))
    for n in range(p.PRESETS_FABRICA, total):
        m.append((f"preset_guardar_{n}", "PRESET", az.entre(0, 0xFFFF), {"operacion": 1, "numero": n}))

    for v in (0, 1, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFF, az.u32(), az.u32()):
        m.append((f"ping_{v:08x}", "PING", az.entre(0, 0xFFFF), {"marca": v}))
    for v in (1, 0xFFFFFFFF, az.u32() | 1):
        m.append((f"conectar_{v:08x}", "CONECTAR", az.entre(0, 0xFFFF), {"sesion": v}))
    for a, b in ((0, 0), (0xFFFFFFFF, 0xFFFFFFFF), (az.u32(), az.u32())):
        m.append((f"pong_{a:08x}", "PONG", az.entre(0, 0xFFFF), {"marca": a, "tiempo_placa_us": b}))

    for s, lim, rec, us in ((0, 0, 0, 0), (1, p.BUFER_BLOQUES * p.BYTES_AUDIO, 0, 0),
                            (0xFFFFFFFF, 0x00002000, 0xFFFFF000, 0xFFFF),
                            (az.u32(), az.u32(), az.u32(), az.entre(0, 0xFFFF))):
        m.append((f"credito_{lim:08x}", "CREDITO", az.entre(0, 0xFFFF),
                  {"sesion": s, "limite": lim, "recibidos": rec, "ultima_seq": us}))

    m.append(("estado_por_omision", "ESTADO", 0, estado_por_omision()))
    e = estado_por_omision()
    e.update(silencio=1, bypass=1, volumen_pct=100, preset=p.PRESET_NINGUNO, sesion=0xFFFFFFFF)
    e["bandas"] = [{"tipo": p.BANDAS[k][0], "f0_hz": p.BANDAS[k][2], "ganancia_cdb": 1200,
                    "q_mil": p.BANDAS[k][4]} for k in range(p.NUM_BANDAS)]
    m.append(("estado_extremos", "ESTADO", 0xFFFF, e))
    for i in range(5):
        e = estado_por_omision()
        e.update(silencio=az.entre(0, 1), bypass=az.entre(0, 1), volumen_pct=az.entre(0, 100),
                 preset=az.entre(0, total - 1), sesion=az.u32())
        e["bandas"] = [banda_azar(az, k) for k in range(p.NUM_BANDAS)]
        m.append((f"estado_azar_{i}", "ESTADO", az.entre(0, 0xFFFF), e))

    for cod in (p.ALARMA_BUFER_VACIO, p.ALARMA_AUDIO_DETENIDO):
        for cont in (0, 1, 0xFFFFFFFF):
            m.append((f"alarma_{cod}_{cont:08x}", "ALARMA", az.entre(0, 0xFFFF),
                      {"codigo": cod, "contador": cont}))
    for res in range(p.RES_FALLA + 1):
        for s in (0, 0xFFFF):
            m.append((f"ack_{p.NOMBRE_RES[res]}_{s:04x}", "ACK", az.entre(0, 0xFFFF),
                      {"seq": s, "tipo": p.TIPOS["SET_BANDA"], "resultado": res}))
    m.append(("ack_desconocido_0x42", "ACK", 7, {"seq": 9, "tipo": 0x42,
                                                   "resultado": p.RES_DESCONOCIDO}))
    return m


def mensajes_invalidos() -> list[tuple[str, int, int, bytes]]:
    """(nombre, código de tipo, seq, carga) que la placa debe rechazar."""
    az = Azar(0xBAD0BAD)
    inv: list[tuple[str, int, int, bytes]] = []

    def carga(nombre: str, campos: dict) -> bytes:
        return p.empaquetar(nombre, campos)

    def agregar(nombre: str, tipo: str | int, c: bytes) -> None:
        codigo = p.TIPOS[tipo] if isinstance(tipo, str) else tipo
        inv.append((nombre, codigo, az.entre(0, 0xFFFF), c))

    banda_ok = {"banda": 1, "tipo": p.PICO, "f0_hz": 250, "ganancia_cdb": 0, "q_mil": 1000}
    for k, (tipo, fmin, fmax, qmin, qmax) in enumerate(p.BANDAS):
        base = {"banda": k, "tipo": tipo, "f0_hz": fmin, "ganancia_cdb": 0, "q_mil": qmin}
        agregar(f"set_banda_{k}_f0_bajo", "SET_BANDA", carga("SET_BANDA", dict(base, f0_hz=fmin - 1)))
        agregar(f"set_banda_{k}_f0_alto", "SET_BANDA", carga("SET_BANDA", dict(base, f0_hz=fmax + 1)))
        agregar(f"set_banda_{k}_q_bajo", "SET_BANDA", carga("SET_BANDA", dict(base, q_mil=qmin - 1)))
        agregar(f"set_banda_{k}_q_alto", "SET_BANDA", carga("SET_BANDA", dict(base, q_mil=qmax + 1)))
        agregar(f"set_banda_{k}_tipo", "SET_BANDA",
                carga("SET_BANDA", dict(base, tipo=(tipo + 1) % 3)))
    agregar("set_banda_numero", "SET_BANDA", carga("SET_BANDA", dict(banda_ok, banda=p.NUM_BANDAS)))
    agregar("set_banda_ganancia_alta", "SET_BANDA", carga("SET_BANDA", dict(banda_ok, ganancia_cdb=1250)))
    agregar("set_banda_ganancia_baja", "SET_BANDA", carga("SET_BANDA", dict(banda_ok, ganancia_cdb=-1250)))
    agregar("set_banda_ganancia_paso", "SET_BANDA", carga("SET_BANDA", dict(banda_ok, ganancia_cdb=25)))
    agregar("set_banda_ganancia_extrema", "SET_BANDA",
            carga("SET_BANDA", dict(banda_ok, ganancia_cdb=-32768)))
    agregar("set_volumen_101", "SET_VOLUMEN", bytes([101, 0]))
    agregar("set_volumen_255", "SET_VOLUMEN", bytes([255, 0]))
    agregar("set_volumen_bypass_2", "SET_VOLUMEN", bytes([50, 2]))
    agregar("silencio_2", "SILENCIO", bytes([2]))
    agregar("silencio_ff", "SILENCIO", bytes([0xFF]))
    agregar("preset_operacion_2", "PRESET", bytes([2, 0]))
    agregar("preset_cargar_8", "PRESET", bytes([0, 8]))
    agregar("preset_guardar_fabrica", "PRESET", bytes([1, p.PRESETS_FABRICA - 1]))
    agregar("preset_guardar_8", "PRESET", bytes([1, 8]))
    agregar("conectar_sesion_0", "CONECTAR", bytes(4))

    def estado(**cambios) -> bytes:
        e = estado_por_omision()
        e.update(cambios)
        return carga("ESTADO", e)

    agregar("estado_version_3", "ESTADO", estado(version=3))
    agregar("estado_volumen_101", "ESTADO", estado(volumen_pct=101))
    agregar("estado_preset_8", "ESTADO", estado(preset=8))
    agregar("estado_n_bandas_4", "ESTADO", estado(n_bandas=4))
    e = bytearray(estado())
    e[1] = 0x04  # bit de banderas reservado
    agregar("estado_banderas_reservadas", "ESTADO", bytes(e))
    malas = estado_por_omision()["bandas"]
    malas[2] = dict(malas[2], q_mil=4001)
    agregar("estado_banda_fuera", "ESTADO", estado(bandas=malas))
    agregar("alarma_0", "ALARMA", bytes([0, 0, 0, 0, 0]))
    agregar("alarma_3", "ALARMA", bytes([3, 1, 0, 0, 0]))
    agregar("ack_resultado_6", "ACK", bytes([1, 0, 2, 6]))

    # Longitud de carga que no corresponde al tipo.
    agregar("set_banda_corta", "SET_BANDA", carga("SET_BANDA", banda_ok)[:-1])
    agregar("set_banda_larga", "SET_BANDA", carga("SET_BANDA", banda_ok) + b"\x00")
    agregar("audio_corto", "AUDIO", bytes(p.BYTES_AUDIO - 2))
    agregar("audio_vacio", "AUDIO", b"")
    agregar("ping_vacio", "PING", b"")
    agregar("estado_corto", "ESTADO", estado()[:-1])
    agregar("credito_largo", "CREDITO", bytes(15))
    # Tipos no definidos.
    for t in (0x00, 0x08, 0x7F, 0x80, 0x86, 0xFF):
        agregar(f"tipo_{t:02x}", t, bytes([1, 2, 3]))
    return inv


def vectores_mensajes() -> dict:
    validos = []
    for nombre, tipo, seq, campos in mensajes_validos():
        codigo = p.TIPOS[tipo]
        carga = p.empaquetar(tipo, campos)
        res, leidos = p.interpretar(codigo, carga)
        assert res == p.RES_OK and leidos == campos, nombre
        validos.append({"nombre": nombre, "tipo": tipo, "codigo": codigo, "seq": seq,
                        "campos": campos, "carga": carga.hex(),
                        "trama": p.trama(codigo, seq, carga).hex()})
    invalidos = []
    for nombre, codigo, seq, carga in mensajes_invalidos():
        res, _ = p.interpretar(codigo, carga)
        assert res != p.RES_OK, nombre
        invalidos.append({"nombre": nombre, "codigo": codigo, "seq": seq, "carga": carga.hex(),
                          "trama": p.trama(codigo, seq, carga).hex(),
                          "resultado": p.NOMBRE_RES[res]})
    return {
        "descripcion": "Mensajes válidos (campos con los nombres de protocolo.md §4 y la trama "
                       "tal como viaja, con COBS y 0x00 final) e inválidos (con el resultado "
                       "que debe ir en el ACK). En AUDIO, 'muestras' son 882 enteros de 24 bits intercalados "
                       "izquierda, derecha.",
        "version": p.VERSION,
        "validos": validos,
        "invalidos": invalidos,
    }


# ---- Flujos con errores ------------------------------------------------------------------

def flujo(nombre: str, datos: bytes) -> dict:
    d = p.Decodificador()
    d.alimentar(datos)
    return {"nombre": nombre, "bytes": datos.hex(), "tramas": [t.hex() for t in d.tramas],
            "errores": dict(d.errores)}


def sin_ceros(az: Azar, n: int) -> bytes:
    return bytes(az.entre(1, 255) for _ in range(n))


def vectores_flujo() -> dict:
    az = Azar(0xF1E70)
    ping = [p.trama(p.TIPOS["PING"], s, p.empaquetar("PING", {"marca": s * 1000})) for s in range(6)]
    audio = p.trama(p.TIPOS["AUDIO"], 77, p.empaquetar(
        "AUDIO", {"muestras": [(i * 37) % 16777216 - 8388608 for i in range(p.BYTES_AUDIO // 3)]}))
    f = []
    f.append(flujo("varias_seguidas", b"\x00" + b"".join(ping) + audio))
    f.append(flujo("ceros_repetidos", b"\x00\x00\x00" + ping[0] + b"\x00\x00" + ping[1] + b"\x00"))
    f.append(flujo("basura_sin_ceros_al_inicio", sin_ceros(az, 40) + ping[0] + ping[1]))
    f.append(flujo("basura_con_ceros", az.bytes(200) + b"\x00" + ping[2] + az.bytes(50) + b"\x00" + ping[3]))
    f.append(flujo("trama_cortada", ping[0][:-4] + ping[1] + ping[2]))
    f.append(flujo("audio_cortado", b"\x00" + audio[:900] + b"\x00" + ping[3]))
    malo = bytearray(ping[4])
    malo[3] ^= 0x10
    f.append(flujo("bit_invertido", b"\x00" + bytes(malo) + ping[5]))
    # Trama con CRC correcto y longitud incoherente.
    cuerpo = bytes([p.TIPOS["PING"]]) + (5).to_bytes(2, "little") + (9).to_bytes(2, "little") + bytes(4)
    cuerpo += p.crc16(cuerpo).to_bytes(2, "little")
    f.append(flujo("longitud_incoherente", p.cobs_codificar(cuerpo) + b"\x00" + ping[0]))
    f.append(flujo("trama_corta", b"\x03\x11\x22\x00" + ping[1]))
    f.append(flujo("grupo_cobs_cortado", b"\x05\x11\x22\x00" + ping[1]))
    grande = p.trama_cruda(p.TIPOS["AUDIO"], 3, bytes(range(256)) * 11)  # 2816 B de carga
    f.append(flujo("sobredimensionada", p.cobs_codificar(grande) + b"\x00" + ping[2]))
    f.append(flujo("sobredimensionada_sin_cobs_valido", sin_ceros(az, 3000) + b"\x00" + ping[3]))
    f.append(flujo("tipo_desconocido", p.trama(0x42, 1, b"\x01\x02") + ping[4]))
    # Flujo largo con corrupciones mezcladas: las cuentas las da el decodificador de Python.
    partes = [b"\x00"]
    for i in range(300):
        t = ping[i % 6] if i % 50 else audio
        r = az.entre(0, 9)
        if r == 0:
            t = bytearray(t)
            t[az.entre(0, len(t) - 1)] ^= 1 << az.entre(0, 7)
            t = bytes(t)
        elif r == 1:
            t = t[:az.entre(1, len(t) - 1)]
        elif r == 2:
            t = az.bytes(az.entre(1, 30)) + t
        partes.append(t)
    f.append(flujo("mezcla_corrupta", b"".join(partes)))
    return {
        "descripcion": "Flujos de bytes con basura y errores (protocolo.md §6): 'tramas' son las "
                       "tramas entregadas, sin COBS (cabecera + carga + CRC), y 'errores' las "
                       "cuentas finales del decodificador con un búfer de 2653 bytes.",
        "capacidad": p.TRAMA_MAX,
        "flujos": f,
    }


# ---- Créditos --------------------------------------------------------------------------

def vectores_creditos() -> dict:
    """Escenarios del algoritmo del PC (§7): cada evento lleva lo que debe quedar después."""
    escenarios = []
    B = p.BYTES_AUDIO
    cap = p.BUFER_BLOQUES * B

    def escenario(nombre: str, eventos: list[dict]) -> None:
        pc = None
        salida = []
        for ev in eventos:
            ev = dict(ev)
            if ev["op"] == "iniciar":
                pc = p.CreditosPC(ev["sesion"], ev["enviados"])
            elif ev["op"] == "enviada":
                pc.enviada(ev["seq"], ev["audio"])
            else:
                pc.recibir(ev["sesion"], ev["limite"] % p.M32, ev["recibidos"] % p.M32,
                           ev["ultima_seq"])
                ev["limite"] %= p.M32
                ev["recibidos"] %= p.M32
            ev["sincronizado"] = pc.sincronizado
            ev["disponible"] = pc.disponible()
            salida.append(ev)
        escenarios.append({"nombre": nombre, "eventos": salida})

    S = 0x1234ABCD
    # Básico: CONECTAR (seq 10), crédito inicial, se envía audio, llega otro crédito.
    escenario("basico", [
        {"op": "iniciar", "sesion": S, "enviados": 0},
        {"op": "enviada", "seq": 10, "audio": 0},
        {"op": "credito", "sesion": S, "limite": cap, "recibidos": 0, "ultima_seq": 10},
        *[{"op": "enviada", "seq": 11 + i, "audio": B} for i in range(25)],
        {"op": "credito", "sesion": S, "limite": cap + 3 * B, "recibidos": 5 * B, "ultima_seq": 15},
        {"op": "enviada", "seq": 36, "audio": B},
    ])
    # Contadores cerca de 2^32 en los dos lados (distintos entre sí).
    base_pc, base_placa = p.M32 - 3 * B, p.M32 - 7 * B - 100
    escenario("vuelta_de_32_bits", [
        {"op": "iniciar", "sesion": S, "enviados": base_pc},
        {"op": "enviada", "seq": 0xFFFE, "audio": 0},
        {"op": "credito", "sesion": S, "limite": base_placa + cap, "recibidos": base_placa,
         "ultima_seq": 0xFFFE},
        *[{"op": "enviada", "seq": (0xFFFF + i) % 65536, "audio": B} for i in range(10)],
        {"op": "credito", "sesion": S, "limite": base_placa + cap + 8 * B,
         "recibidos": base_placa + 8 * B, "ultima_seq": 6},
    ])
    # Un CREDITO perdido no cambia nada: el siguiente trae el límite absoluto.
    escenario("credito_perdido", [
        {"op": "iniciar", "sesion": S, "enviados": 1000},
        {"op": "enviada", "seq": 1, "audio": 0},
        {"op": "credito", "sesion": S, "limite": cap, "recibidos": 0, "ultima_seq": 1},
        *[{"op": "enviada", "seq": 2 + i, "audio": B} for i in range(20)],
        {"op": "credito", "sesion": S, "limite": cap + 10 * B, "recibidos": 15 * B, "ultima_seq": 16},
    ])
    # Una trama de audio perdida: la placa no la cuenta y el PC la descuenta.
    escenario("audio_perdido", [
        {"op": "iniciar", "sesion": S, "enviados": 0},
        {"op": "enviada", "seq": 1, "audio": 0},
        {"op": "credito", "sesion": S, "limite": cap, "recibidos": 0, "ultima_seq": 1},
        *[{"op": "enviada", "seq": 2 + i, "audio": B} for i in range(10)],
        {"op": "credito", "sesion": S, "limite": cap, "recibidos": 9 * B, "ultima_seq": 11},
    ])
    # La placa se reinició: CREDITO con sesión 0, nuevo CONECTAR.
    escenario("reinicio_de_la_placa", [
        {"op": "iniciar", "sesion": S, "enviados": 0},
        {"op": "enviada", "seq": 1, "audio": 0},
        {"op": "credito", "sesion": S, "limite": cap, "recibidos": 0, "ultima_seq": 1},
        *[{"op": "enviada", "seq": 2 + i, "audio": B} for i in range(5)],
        {"op": "credito", "sesion": 0, "limite": cap, "recibidos": 0, "ultima_seq": 0},
        {"op": "iniciar", "sesion": S + 1, "enviados": 5 * B},
        {"op": "enviada", "seq": 7, "audio": 0},
        {"op": "credito", "sesion": S + 1, "limite": cap, "recibidos": 0, "ultima_seq": 7},
    ])
    # Secuencia que no está en la historia y límite ya superado.
    escenario("secuencia_desconocida_y_limite_superado", [
        {"op": "iniciar", "sesion": S, "enviados": 0},
        {"op": "enviada", "seq": 1, "audio": 0},
        {"op": "credito", "sesion": S, "limite": cap, "recibidos": 0, "ultima_seq": 999},
        {"op": "credito", "sesion": S, "limite": 2 * B, "recibidos": 3 * B, "ultima_seq": 1},
        {"op": "credito", "sesion": S, "limite": 3 * B, "recibidos": 3 * B, "ultima_seq": 1},
    ])
    return {
        "descripcion": "Algoritmo de créditos del PC (protocolo.md §7). Tras cada evento: "
                       "'sincronizado' y 'disponible' (bytes de audio que puede enviar).",
        "bytes_audio": B,
        "historia": p.HISTORIA,
        "escenarios": escenarios,
    }


# ---- Salida ----------------------------------------------------------------------------

def generar() -> dict[str, str]:
    archivos = {
        "crc16.json": vectores_crc(),
        "cobs.json": vectores_cobs(),
        "mensajes.json": vectores_mensajes(),
        "flujo.json": vectores_flujo(),
        "creditos.json": vectores_creditos(),
    }
    return {n: json.dumps(v, indent=1, ensure_ascii=False) + "\n" for n, v in archivos.items()}


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--comprobar", action="store_true",
                    help="no escribe: falla si los archivos no son los que se generarían")
    ap.add_argument("--destino", type=Path, default=DESTINO)
    args = ap.parse_args()

    distintos = []
    for nombre, texto in generar().items():
        ruta = args.destino / nombre
        if args.comprobar:
            if not ruta.exists() or ruta.read_text(encoding="utf-8") != texto:
                distintos.append(nombre)
        else:
            args.destino.mkdir(parents=True, exist_ok=True)
            ruta.write_text(texto, encoding="utf-8", newline="\n")
            print(f"{ruta} ({len(texto)} B)")
    if distintos:
        print("vectores desactualizados (regenerar con generar_vectores.py): " + ", ".join(distintos))
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
