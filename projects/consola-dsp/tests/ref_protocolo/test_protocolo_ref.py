"""Pruebas de la referencia en Python del protocolo y de los vectores dorados.

  pytest tests/ref_protocolo

- La referencia coincide con datos publicados que no salen de este proyecto: el valor
  de comprobación del CRC y los ejemplos de COBS de Wikipedia.
- Los vectores de tests/vectores están al día y son deterministas: generarlos dos veces
  da exactamente los archivos que hay en el repositorio.
- Coherencia interna: cada trama válida se decodifica a sus campos; el algoritmo de
  créditos del PC no desborda un búfer modelado aparte, con pérdidas y retrasos.
La comparación del C contra estos vectores está en tests/protocolo/casos_vectores.c.
"""

from __future__ import annotations

import json
import random
from collections import deque

import pytest

import generar_vectores as gen
import protocolo_ref as p


def test_crc_valor_de_comprobacion():
    assert p.crc16(b"123456789") == 0x29B1
    assert p.CRC_PARAMETROS["comprobacion_123456789"] == 0x29B1
    assert p.crc16(b"") == 0xFFFF


# Ejemplos de https://en.wikipedia.org/wiki/Consistent_Overhead_Byte_Stuffing (sin el 00 final).
WIKIPEDIA = [
    ("00", "0101"),
    ("0000", "010101"),
    ("001100", "01021101"),
    ("11220033", "0311220233"),
    ("11223344", "0511223344"),
    ("11000000", "0211010101"),
    (bytes(range(1, 255)).hex(), "ff" + bytes(range(1, 255)).hex()),
    (bytes(range(0, 255)).hex(), "01ff" + bytes(range(1, 255)).hex()),
    (bytes(range(1, 256)).hex(), "ff" + bytes(range(1, 255)).hex() + "02ff"),
    (bytes(range(2, 256)).hex() + "00", "ff" + bytes(range(2, 256)).hex() + "0101"),
    (bytes(range(3, 256)).hex() + "0001", "fe" + bytes(range(3, 256)).hex() + "0201"),
]


@pytest.mark.parametrize("entrada,salida", WIKIPEDIA)
def test_cobs_ejemplos_publicados(entrada, salida):
    assert p.cobs_codificar(bytes.fromhex(entrada)).hex() == salida
    assert p.cobs_decodificar(bytes.fromhex(salida)) == bytes.fromhex(entrada)


def test_cobs_ida_y_vuelta_al_azar():
    rnd = random.Random(7)
    for _ in range(2000):
        n = rnd.randint(0, 1200)
        datos = bytes(0 if rnd.random() < rnd.choice((0, 0.01, 0.3)) else rnd.randint(1, 255)
                      for _ in range(n))
        c = p.cobs_codificar(datos)
        assert 0 not in c
        assert len(c) <= n + n // 254 + 1
        assert p.cobs_decodificar(c) == datos


def test_vectores_al_dia_y_deterministas():
    primera = gen.generar()
    segunda = gen.generar()
    assert primera == segunda
    for nombre, texto in primera.items():
        ruta = gen.DESTINO / nombre
        assert ruta.exists(), f"falta {ruta}: ejecutar generar_vectores.py"
        assert ruta.read_text(encoding="utf-8") == texto, \
            f"{nombre} desactualizado: ejecutar generar_vectores.py"


def test_tramas_validas_se_decodifican():
    datos = json.loads((gen.DESTINO / "mensajes.json").read_text(encoding="utf-8"))
    for v in datos["validos"]:
        d = p.Decodificador()
        d.alimentar(bytes.fromhex(v["trama"]))
        assert len(d.tramas) == 1 and not any(d.errores.values()), v["nombre"]
        crudo = d.tramas[0]
        assert crudo[0] == v["codigo"] and int.from_bytes(crudo[1:3], "little") == v["seq"]
        res, campos = p.interpretar(crudo[0], crudo[5:-2])
        assert res == p.RES_OK and campos == v["campos"], v["nombre"]
    for v in datos["invalidos"]:
        d = p.Decodificador()
        d.alimentar(bytes.fromhex(v["trama"]))
        assert len(d.tramas) == 1, v["nombre"]
        res, _ = p.interpretar(d.tramas[0][0], d.tramas[0][5:-2])
        assert p.NOMBRE_RES[res] == v["resultado"], v["nombre"]


def test_tamanos_del_documento():
    assert p.largo_carga("ESTADO") == 58
    assert p.TRAMA_MAX == 2653
    assert len(p.cobs_codificar(bytes([0x55]) * p.TRAMA_MAX)) + 1 == 2665


def fifo(cola: deque, llega: int, *datos) -> None:
    """Encola con retraso al azar sin adelantar a nadie: el enlace serie no reordena."""
    if cola:
        llega = max(llega, cola[-1][0])
    cola.append((llega, *datos))


def test_creditos_no_desbordan_con_perdidas_y_retrasos():
    """El algoritmo del PC frente a un búfer de bloques modelado aparte (no el C)."""
    rnd = random.Random(2026)
    B, cap_bloques = p.BYTES_AUDIO, p.BUFER_BLOQUES
    ocupados = 0
    escritos = leidos = (1 << 32) // B - 20  # el contador de bytes da la vuelta pronto
    sesion_placa, ultima = 0, 0
    pc = p.CreditosPC(0xABC, (1 << 32) - 3 * B)
    seq = 0
    a_placa: deque = deque()  # (paso de llegada, tipo, seq)
    a_pc: deque = deque()
    consumidos = 0
    pendiente_conectar = True
    for ahora in range(20000):
        while a_pc and a_pc[0][0] <= ahora:
            _, ses, lim, rec, us = a_pc.popleft()
            if not pc.recibir(ses, lim, rec, us) and ses != pc.sesion:
                pendiente_conectar = True
        if pendiente_conectar and ahora % 5 == 0:
            fifo(a_placa, ahora + rnd.randint(0, 3), "CONECTAR", seq, pc.sesion)
            pc.enviada(seq, 0)
            seq = (seq + 1) % 65536
            pendiente_conectar = False
        for _ in range(4):
            if pc.disponible() < B:
                break
            fifo(a_placa, ahora + rnd.randint(0, 8), "AUDIO", seq, 0)
            pc.enviada(seq, B)
            seq = (seq + 1) % 65536
        while a_placa and a_placa[0][0] <= ahora:
            _, tipo, s, ses = a_placa.popleft()
            if rnd.random() < 0.02:
                continue
            ultima = s
            if tipo == "CONECTAR":
                sesion_placa = ses
            else:
                assert ocupados < cap_bloques, "desborde"
                ocupados += 1
                escritos += 1
        if ocupados and rnd.random() > 0.002:
            ocupados -= 1
            leidos += 1
            consumidos += 1
        if rnd.random() < 0.0003:  # reinicio de la placa
            ocupados, sesion_placa, ultima = 0, 0, 0
            escritos = leidos = rnd.getrandbits(32)
        if rnd.random() < 0.9:
            lim = ((leidos + cap_bloques) * B) % p.M32
            fifo(a_pc, ahora + rnd.randint(0, 4), sesion_placa, lim, (escritos * B) % p.M32,
                 ultima)
    assert consumidos > 20000 * 0.8
