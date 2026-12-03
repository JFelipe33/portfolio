"""Implementación de referencia del protocolo, independiente del C.

Escrita a partir de firmware/lib/protocolo/protocolo.md, sin mirar ni llamar al código C:
COBS, CRC-16/CCITT-FALSE bit a bit, cargas con struct.pack little endian, rangos,
decodificador por flujo (para las cuentas de errores esperadas) y el algoritmo de
créditos del PC. Con ella se generan los vectores dorados (generar_vectores.py), que
comparan el C y, en S7, el C#.
"""

from __future__ import annotations

import struct
from dataclasses import dataclass, field

# ---- Constantes del diseño (diseno.md §5 y §6), repetidas a propósito --------------

FS_HZ = 44100
MUESTRAS_POR_BLOQUE = 441
CANALES = 2
BYTES_POR_MUESTRA = 3  # PCM de 24 bits, little endian (protocolo v2)
BYTES_AUDIO = MUESTRAS_POR_BLOQUE * CANALES * BYTES_POR_MUESTRA  # 2646
BUFER_BLOQUES = 25
ARRANQUE_BLOQUES = 13
NUM_BANDAS = 5
PRESETS_FABRICA = 4
PRESETS_USUARIO = 4
VERSION = 2
PRESET_NINGUNO = 0xFF  # en ESTADO: ningún preset sin cambios

CABECERA = 5
CRC = 2
SOBRECARGA = CABECERA + CRC
TRAMA_MAX = SOBRECARGA + BYTES_AUDIO  # 2653

SHELF_BAJO, PICO, SHELF_ALTO = 0, 1, 2
# (tipo, f0 mínima, f0 máxima, q mínima, q máxima), de graves a agudos.
BANDAS = [
    (SHELF_BAJO, 20, 500, 707, 707),
    (PICO, 50, 2000, 500, 4000),
    (PICO, 200, 8000, 500, 4000),
    (PICO, 1000, 16000, 500, 4000),
    (SHELF_ALTO, 2000, 20000, 707, 707),
]
GANANCIA_MAX_CDB = 1200
GANANCIA_PASO_CDB = 50

TIPOS = {
    "AUDIO": 0x01, "SET_BANDA": 0x02, "SET_VOLUMEN": 0x03, "SILENCIO": 0x04,
    "PRESET": 0x05, "PING": 0x06, "CONECTAR": 0x07,
    "PONG": 0x81, "CREDITO": 0x82, "ESTADO": 0x83, "ALARMA": 0x84, "ACK": 0x85,
}
NOMBRE_TIPO = {v: k for k, v in TIPOS.items()}

RES_OK, RES_RANGO, RES_LONGITUD, RES_DESCONOCIDO, RES_OCUPADO, RES_FALLA = range(6)
NOMBRE_RES = ["ok", "rango", "longitud", "desconocido", "ocupado", "falla"]

ALARMA_BUFER_VACIO, ALARMA_AUDIO_DETENIDO = 1, 2

# ---- CRC-16/CCITT-FALSE, bit a bit -------------------------------------------------

CRC_PARAMETROS = {
    "nombre": "CRC-16/CCITT-FALSE (reveng: CRC-16/IBM-3740)",
    "ancho": 16, "polinomio": 0x1021, "inicial": 0xFFFF,
    "refleja_entrada": False, "refleja_salida": False, "xor_final": 0x0000,
    "comprobacion_123456789": 0x29B1,
}


def crc16(datos: bytes, crc: int = 0xFFFF) -> int:
    for b in datos:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) if crc & 0x8000 else (crc << 1)
            crc &= 0xFFFF
    return crc


# ---- COBS ---------------------------------------------------------------------------

def cobs_codificar(datos: bytes) -> bytes:
    """COBS sin el 0x00 final. Tras un grupo de 254 bytes no se agrega un 0x01 vacío."""
    salida = bytearray()
    grupo = bytearray()
    abierto = True  # tras un grupo de 254 bytes, el siguiente se abre solo si llega otro byte
    for b in datos:
        abierto = True
        if b == 0:
            salida += bytes([len(grupo) + 1]) + grupo
            grupo = bytearray()
            continue
        grupo.append(b)
        if len(grupo) == 254:
            salida += b"\xff" + grupo
            grupo = bytearray()
            abierto = False
    if abierto:
        salida += bytes([len(grupo) + 1]) + grupo
    return bytes(salida)


def cobs_decodificar(datos: bytes) -> bytes | None:
    """Bloque COBS sin el 0x00 final; None si es inválido."""
    if not datos:
        return None
    salida = bytearray()
    i = 0
    while i < len(datos):
        codigo = datos[i]
        i += 1
        if codigo == 0:
            return None
        grupo = datos[i:i + codigo - 1]
        if len(grupo) != codigo - 1 or 0 in grupo:
            return None
        salida += grupo
        i += codigo - 1
        if codigo < 0xFF and i < len(datos):
            salida.append(0)
    return bytes(salida)


# ---- Tramas -------------------------------------------------------------------------

def trama_cruda(tipo: int, seq: int, carga: bytes) -> bytes:
    """Cabecera + carga + CRC, antes de COBS."""
    cuerpo = struct.pack("<BHH", tipo, seq, len(carga)) + carga
    return cuerpo + struct.pack("<H", crc16(cuerpo))


def trama(tipo: int, seq: int, carga: bytes) -> bytes:
    """Trama tal como viaja: COBS y 0x00 final."""
    return cobs_codificar(trama_cruda(tipo, seq, carga)) + b"\x00"


# ---- Cargas -------------------------------------------------------------------------

FORMATO_BANDA = "<BHhH"  # tipo, f0_hz, ganancia_cdb, q_mil (7 bytes)
CAMPOS_BANDA = ("tipo", "f0_hz", "ganancia_cdb", "q_mil")

# Formato struct y nombres de campos de cada carga de tamaño fijo (ESTADO y AUDIO aparte).
CARGAS = {
    "SET_BANDA": ("<BBHhH", ("banda", "tipo", "f0_hz", "ganancia_cdb", "q_mil")),
    "SET_VOLUMEN": ("<BB", ("volumen_pct", "bypass")),
    "SILENCIO": ("<B", ("activo",)),
    "PRESET": ("<BB", ("operacion", "numero")),
    "PING": ("<I", ("marca",)),
    "CONECTAR": ("<I", ("sesion",)),
    "PONG": ("<II", ("marca", "tiempo_placa_us")),
    "CREDITO": ("<IIIH", ("sesion", "limite", "recibidos", "ultima_seq")),
    "ALARMA": ("<BI", ("codigo", "contador")),
    "ACK": ("<HBB", ("seq", "tipo", "resultado")),
}
FORMATO_ESTADO = "<BBBBIIHIIB"
CAMPOS_ESTADO = ("version", "banderas", "volumen_pct", "preset", "sesion", "fs_hz",
                 "bytes_por_bloque", "capacidad_bytes", "arranque_bytes", "n_bandas")


def largo_carga(nombre: str) -> int:
    if nombre == "AUDIO":
        return BYTES_AUDIO
    if nombre == "ESTADO":
        return struct.calcsize(FORMATO_ESTADO) + NUM_BANDAS * struct.calcsize(FORMATO_BANDA)
    return struct.calcsize(CARGAS[nombre][0])


def empaquetar(nombre: str, campos: dict) -> bytes:
    """Carga de un mensaje a partir de sus campos (nombres de protocolo.md §4)."""
    if nombre == "AUDIO":
        return b"".join((int(v) & 0xFFFFFF).to_bytes(3, "little") for v in campos["muestras"])
    if nombre == "ESTADO":
        banderas = (1 if campos["silencio"] else 0) | (2 if campos["bypass"] else 0)
        valores = dict(campos, banderas=banderas)
        carga = struct.pack(FORMATO_ESTADO, *(valores[c] for c in CAMPOS_ESTADO))
        for b in campos["bandas"]:
            carga += struct.pack(FORMATO_BANDA, *(b[c] for c in CAMPOS_BANDA))
        return carga
    formato, nombres = CARGAS[nombre]
    return struct.pack(formato, *(int(campos[c]) for c in nombres))


def banda_valida(i: int, tipo: int, f0: int, g: int, q: int) -> bool:
    if not 0 <= i < NUM_BANDAS:
        return False
    t, fmin, fmax, qmin, qmax = BANDAS[i]
    return (tipo == t and fmin <= f0 <= fmax and -GANANCIA_MAX_CDB <= g <= GANANCIA_MAX_CDB
            and g % GANANCIA_PASO_CDB == 0 and qmin <= q <= qmax)


def interpretar(tipo: int, carga: bytes) -> tuple[int, dict]:
    """(resultado, campos) de una carga recibida, con las reglas de protocolo.md §4–§5."""
    nombre = NOMBRE_TIPO.get(tipo)
    if nombre is None:
        return RES_DESCONOCIDO, {}
    if len(carga) != largo_carga(nombre):
        return RES_LONGITUD, {}
    if nombre == "AUDIO":
        return RES_OK, {"muestras": [int.from_bytes(carga[i:i + 3], "little", signed=True)
                                     for i in range(0, BYTES_AUDIO, 3)]}
    if nombre == "ESTADO":
        n = struct.calcsize(FORMATO_ESTADO)
        v = dict(zip(CAMPOS_ESTADO, struct.unpack(FORMATO_ESTADO, carga[:n])))
        bandas = []
        for k in range(NUM_BANDAS):
            off = n + k * struct.calcsize(FORMATO_BANDA)
            bandas.append(dict(zip(CAMPOS_BANDA, struct.unpack_from(FORMATO_BANDA, carga, off))))
        campos = {c: v[c] for c in CAMPOS_ESTADO if c != "banderas"}
        campos["silencio"] = v["banderas"] & 1
        campos["bypass"] = (v["banderas"] >> 1) & 1
        campos["bandas"] = bandas
        ok = (v["version"] == VERSION and v["banderas"] & ~3 == 0 and v["volumen_pct"] <= 100
              and (v["preset"] < PRESETS_FABRICA + PRESETS_USUARIO or v["preset"] == PRESET_NINGUNO)
              and v["n_bandas"] == NUM_BANDAS
              and all(banda_valida(k, *(b[c] for c in CAMPOS_BANDA)) for k, b in enumerate(bandas)))
        return (RES_OK if ok else RES_RANGO), campos
    formato, nombres = CARGAS[nombre]
    campos = dict(zip(nombres, struct.unpack(formato, carga)))
    total = PRESETS_FABRICA + PRESETS_USUARIO
    if nombre == "SET_BANDA":
        ok = banda_valida(campos["banda"], campos["tipo"], campos["f0_hz"],
                          campos["ganancia_cdb"], campos["q_mil"])
    elif nombre == "SET_VOLUMEN":
        ok = campos["volumen_pct"] <= 100 and campos["bypass"] in (0, 1)
    elif nombre == "SILENCIO":
        ok = campos["activo"] in (0, 1)
    elif nombre == "PRESET":
        if campos["operacion"] == 0:
            ok = campos["numero"] < total
        elif campos["operacion"] == 1:
            ok = PRESETS_FABRICA <= campos["numero"] < total
        else:
            ok = False
    elif nombre == "CONECTAR":
        ok = campos["sesion"] != 0
    elif nombre == "ALARMA":
        ok = campos["codigo"] in (ALARMA_BUFER_VACIO, ALARMA_AUDIO_DETENIDO)
    elif nombre == "ACK":
        ok = campos["resultado"] <= RES_FALLA
    else:  # PING, PONG, CREDITO: cualquier valor vale
        ok = True
    return (RES_OK if ok else RES_RANGO), campos


# ---- Decodificador por flujo (protocolo.md §6) --------------------------------------

@dataclass
class Decodificador:
    """Separa por 0x00 y valida cada trama en el orden de §6. Cuenta los errores."""
    cap: int = TRAMA_MAX
    pendiente: bytearray = field(default_factory=bytearray)
    errores: dict = field(default_factory=lambda: {"cobs": 0, "longitud": 0, "crc": 0,
                                                    "desconocido": 0})
    tramas: list = field(default_factory=list)  # tramas crudas entregadas

    def alimentar(self, datos: bytes) -> None:
        for b in datos:
            if b != 0:
                self.pendiente.append(b)
                continue
            bloque = bytes(self.pendiente)
            self.pendiente.clear()
            self._cerrar(bloque)

    def _cerrar(self, bloque: bytes) -> None:
        if not bloque:
            return  # 0x00 repetidos
        crudo, cortado = _cobs_parcial(bloque)
        if len(crudo) > self.cap:
            self.errores["longitud"] += 1  # sobredimensionada: se ve antes que el corte
            return
        if cortado:
            self.errores["cobs"] += 1
            return
        if len(crudo) < SOBRECARGA:
            self.errores["longitud"] += 1
            return
        if crc16(crudo[:-2]) != struct.unpack("<H", crudo[-2:])[0]:
            self.errores["crc"] += 1
            return
        if struct.unpack_from("<H", crudo, 3)[0] != len(crudo) - SOBRECARGA:
            self.errores["longitud"] += 1
            return
        if crudo[0] not in NOMBRE_TIPO:
            self.errores["desconocido"] += 1
        self.tramas.append(crudo)


def _cobs_parcial(bloque: bytes) -> tuple[bytes, bool]:
    """Decodifica los grupos de un bloque sin 0x00, aceptando que el último esté cortado.
    Devuelve (bytes decodificados, ¿último grupo cortado?)."""
    salida = bytearray()
    i = 0
    while i < len(bloque):
        codigo = bloque[i]
        i += 1
        grupo = bloque[i:i + codigo - 1]
        salida += grupo
        i += codigo - 1
        if len(grupo) != codigo - 1:
            return bytes(salida), True
        if codigo < 0xFF and i < len(bloque):
            salida.append(0)
    return bytes(salida), False


# ---- Créditos: algoritmo del PC (protocolo.md §7) -----------------------------------

M32 = 1 << 32
HISTORIA = 128


def diferencia(a: int, b: int) -> int:
    """a − b con signo, para contadores de 32 bits que dan la vuelta."""
    d = (a - b) % M32
    return d - M32 if d >= 1 << 31 else d


class CreditosPC:
    def __init__(self, sesion: int, enviados: int = 0):
        self.sesion = sesion
        self.enviados = enviados % M32
        self.hist: list[tuple[int, int]] = []  # (seq, enviados tras la trama)
        self.sincronizado = False
        self.ajuste = 0
        self.limite = 0

    def enviada(self, seq: int, bytes_audio: int) -> None:
        self.enviados = (self.enviados + bytes_audio) % M32
        self.hist.append((seq, self.enviados))
        del self.hist[:-HISTORIA]

    def recibir(self, sesion: int, limite: int, recibidos: int, ultima_seq: int) -> bool:
        self.sincronizado = False
        if sesion != self.sesion:
            return False
        for seq, enviados in reversed(self.hist):
            if seq == ultima_seq:
                self.ajuste = (recibidos - enviados) % M32
                self.limite = limite
                self.sincronizado = True
                return True
        return False

    def disponible(self) -> int:
        if not self.sincronizado:
            return 0
        return max(0, diferencia(self.limite, (self.enviados + self.ajuste) % M32))
