#!/usr/bin/env python3
"""
Simulación de eventos discretos: el PC envía audio con retrasos aleatorios contra el
búfer de la placa, regulado por el crédito acumulado (REQ-07, diseño §5).

Qué se modela y por qué:
- Placa: consume un bloque cada 10 ms (manda el reloj del I2S); arranca, y vuelve a
  arrancar tras un vacío, con la mitad del búfer redondeada hacia arriba.
  Cada 10 ms envía CREDITO = (sesión, consumidos + capacidad, recibidos, última seq).
- Enlace: USB nativo, 812 kB/s medidos; una trama AUDIO (96 kHz, 24 bits) ocupa 5791 B (COBS y
  delimitador), 5,93 ms. El USB del puente agrega de 0,125 a 1 ms.
- PC: un hilo que despierta cada 5 ms más un retraso con cola larga (lognormal,
  mediana 1 ms, sigma 1: p99 ≈ 10 ms) y, según el escenario, pausas de 50, 100 o
  200 ms (llegadas de Poisson). Al despertar envía todo lo que permite
  `CreditosPC.disponible()`: el mismo algoritmo del PC que usan las pruebas del protocolo
  (tests/ref_protocolo/protocolo_ref.py), no una copia.
- El CREDITO llega al PC con 1 ms de USB más el mismo retraso lognormal del lector.

Resultados: vacíos (bloques que la placa tuvo que rellenar con silencio), su
probabilidad por bloque, y el búfer mínimo sin vacíos con la misma secuencia
aleatoria (búsqueda binaria; se supone monótono en el tamaño). Falla (código 1) si el
búfer se desborda alguna vez: el crédito acumulado lo debe impedir siempre.

Semilla fija y corridas cortas; salida en tests/salidas/sim_creditos.md y .json.

Uso: python tools/sim_creditos.py
"""
from __future__ import annotations

import heapq
import json
import math
import random
import sys
from pathlib import Path

RAIZ = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(RAIZ / "tests" / "ref_protocolo"))
import protocolo_ref as p  # noqa: E402

SALIDAS = RAIZ / "tests" / "salidas"

SEMILLA = 20261130
DURACION_S = 60
DURACION_LARGA_S = 600  # REQ-07: 10 minutos, solo con el búfer de diseño
BLOQUE_MS = 1000.0 * p.MUESTRAS_POR_BLOQUE / p.FS_HZ  # 10 ms
LINEA_BPS = 812_000  # USB nativo con la clase propia, medido en la placa (bytes/s)
BYTES_LINEA_AUDIO = p.TRAMA_MAX + math.ceil(p.TRAMA_MAX / 254) + 1  # COBS + 0x00
BYTES_LINEA_CONECTAR = 16
PC_PERIODO_MS = 5.0
LOGN_MEDIANA_MS, LOGN_SIGMA = 1.0, 1.0
PAUSA_CADA_S = 5.0  # media entre pausas en los escenarios con pausas

ESCENARIOS = {
    "sin pausas": [],
    "pausas de 50 ms": [(50.0, 1.0)],
    "pausas de 100 ms": [(100.0, 1.0)],
    "pausas de 200 ms": [(200.0, 1.0)],
    "mezcla 50/100/200": [(50.0, 0.6), (100.0, 0.3), (200.0, 0.1)],
}


def simular(bufer: int, pausas: list[tuple[float, float]], duracion_s: float,
            semilla: int = SEMILLA) -> dict:
    rnd = random.Random(semilla)
    arranque = (bufer + 1) // 2
    capacidad = bufer * p.BYTES_AUDIO
    t_trama = BYTES_LINEA_AUDIO / LINEA_BPS * 1000.0
    fin = duracion_s * 1000.0
    sesion = 0x5EC1

    def lognormal() -> float:
        return rnd.lognormvariate(math.log(LOGN_MEDIANA_MS), LOGN_SIGMA)

    def usb() -> float:
        return rnd.uniform(0.125, 1.0)

    # Estado de la placa (contadores módulo 2^32, como en el firmware).
    placa = {"n": 0, "consumidos": 0, "recibidos": 0, "ultima": None, "sonando": False,
             "vacios": 0, "eventos_vacio": 0, "desbordes": 0, "bloques": 0, "min_n": None,
             "suma_n": 0}
    pc = p.CreditosPC(sesion)
    seq = 0
    linea_libre = 0.0
    eventos: list = []
    orden = 0

    def agendar(t: float, tipo: str, dato=None) -> None:
        nonlocal orden
        heapq.heappush(eventos, (t, orden, tipo, dato))
        orden += 1

    def poner_en_linea(t: float, n_bytes: int, dato) -> None:
        nonlocal linea_libre
        inicio = max(t + usb(), linea_libre)
        linea_libre = inicio + n_bytes / LINEA_BPS * 1000.0
        agendar(linea_libre, "llega", dato)

    # CONECTAR (seq 0) abre la sesión; entra en la historia del PC.
    pc.enviada(seq, 0)
    poner_en_linea(0.0, BYTES_LINEA_CONECTAR, ("conectar", seq))
    agendar(BLOQUE_MS, "bloque")
    agendar(BLOQUE_MS / 2, "credito")
    agendar(0.0, "pc")
    proxima_pausa = rnd.expovariate(1.0 / (PAUSA_CADA_S * 1000.0)) if pausas else math.inf
    sesion_placa = 0

    while eventos:
        t, _, tipo, dato = heapq.heappop(eventos)
        if t > fin:
            break
        if tipo == "bloque":
            if not placa["sonando"] and placa["n"] >= arranque:
                placa["sonando"] = True
            if placa["sonando"]:
                placa["bloques"] += 1
                placa["suma_n"] += placa["n"]
                if placa["n"] > 0:
                    placa["n"] -= 1
                    placa["consumidos"] = (placa["consumidos"] + p.BYTES_AUDIO) % p.M32
                    m = placa["min_n"]
                    placa["min_n"] = placa["n"] if m is None else min(m, placa["n"])
                else:
                    placa["vacios"] += 1
                    placa["eventos_vacio"] += 1
                    placa["sonando"] = False  # vuelve a esperar el arranque
            agendar(t + BLOQUE_MS, "bloque")
        elif tipo == "credito":
            if placa["ultima"] is not None:
                c = (sesion_placa, (placa["consumidos"] + capacidad) % p.M32,
                     placa["recibidos"], placa["ultima"])
                agendar(t + 1.0 + lognormal(), "credito_pc", c)
            agendar(t + BLOQUE_MS, "credito")
        elif tipo == "credito_pc":
            pc.recibir(*dato)
        elif tipo == "llega":
            clase, s = dato
            if clase == "conectar":
                sesion_placa = sesion
            elif placa["n"] < bufer:
                placa["n"] += 1
                placa["recibidos"] = (placa["recibidos"] + p.BYTES_AUDIO) % p.M32
            else:
                placa["desbordes"] += 1
            placa["ultima"] = s
        elif tipo == "pc":
            for _ in range(pc.disponible() // p.BYTES_AUDIO):
                seq = (seq + 1) & 0xFFFF
                pc.enviada(seq, p.BYTES_AUDIO)
                poner_en_linea(t, BYTES_LINEA_AUDIO, ("audio", seq))
            espera = PC_PERIODO_MS + lognormal()
            if t + espera >= proxima_pausa:
                dur = rnd.choices([d for d, _ in pausas], [w for _, w in pausas])[0]
                espera = max(espera, proxima_pausa - t + dur)
                proxima_pausa += dur + rnd.expovariate(1.0 / (PAUSA_CADA_S * 1000.0))
            agendar(t + espera, "pc")

    b = placa["bloques"]
    return {"bufer_bloques": bufer, "arranque_bloques": arranque, "duracion_s": duracion_s,
            "bloques": b, "vacios": placa["vacios"], "desbordes": placa["desbordes"],
            "p_vacio": round(placa["vacios"] / b, 6) if b else None,
            "nivel_min_bloques": placa["min_n"],
            "nivel_medio_bloques": round(placa["suma_n"] / b, 2) if b else None,
            # Con 0 vacíos en b bloques, cota superior al 95 % (regla del tres): 3 / b.
            "p_vacio_cota95": round(3 / b, 7) if b and not placa["vacios"] else None, "t_trama_ms": round(t_trama, 3)}


def bufer_minimo(pausas, duracion_s: float, maximo: int = 64) -> int | None:
    lo, hi = 1, maximo
    if simular(hi, pausas, duracion_s)["vacios"]:
        return None
    while lo < hi:  # menor N con 0 vacíos
        mid = (lo + hi) // 2
        if simular(mid, pausas, duracion_s)["vacios"]:
            lo = mid + 1
        else:
            hi = mid
    return lo


def informe(res: dict) -> str:
    l = ["# Simulación de créditos frente al búfer", "",
         f"Generado por `tools/sim_creditos.py` (semilla {SEMILLA}). Búfer de diseño: "
         f"{p.BUFER_BLOQUES} bloques ({p.BUFER_BLOQUES * 10} ms), arranque con la mitad redondeada "
         f"hacia arriba. Trama AUDIO en la línea: {BYTES_LINEA_AUDIO} B = "
         f"{format(res['t_trama_ms'], '.2f').replace('.', ',')} ms por el USB.", "",
         f"PC: despierta cada {PC_PERIODO_MS:.0f} ms + retraso lognormal (mediana "
         f"{LOGN_MEDIANA_MS:.0f} ms, $\\sigma$ = {LOGN_SIGMA:.0f}); pausas de Poisson cada "
         f"{PAUSA_CADA_S:.0f} s en promedio. Corridas de {DURACION_S} s; la de diseño, también de "
         f"{DURACION_LARGA_S} s (REQ-07).", "",
         "Probabilidad de vacío por bloque:", "",
         "$$P_{vacío} = \\frac{\\text{bloques rellenados con silencio}}"
         "{\\text{bloques reproducidos}}$$", "",
         "Con 0 vacíos en $n$ bloques se da la cota superior al 95 % (regla del tres), "
         "$P_{vacío} < 3/n$. El nivel mínimo incluye el arranque (13 − 1 = 12 bloques).", "",
         "| Escenario | Vacíos (60 s) | Vacíos (600 s) | $P_{vacío}$ (600 s) | Nivel medio | "
         "Nivel mínimo | Búfer mínimo sin vacíos (60 s) |", "| --- | --- | --- | --- | --- | --- | --- |"]
    for nombre, e in res["escenarios"].items():
        c, lg = e["corta"], e["larga"]
        bm = e["bufer_minimo"]
        pv = (f"< {lg['p_vacio_cota95']:.1e}" if lg["p_vacio_cota95"] is not None
              else f"{lg['p_vacio']:.1e}")
        l.append((f"| {nombre} | {c['vacios']} | {lg['vacios']} | {pv} | "
                 f"{lg['nivel_medio_bloques']} | {lg['nivel_min_bloques']} | "
                  f"{'> 64' if bm is None else f'{bm} ({bm * 10} ms)'} |").replace(".", ","))
    l += ["", f"Desbordes del búfer en todas las corridas: {res['desbordes_total']} "
          "(el crédito acumulado los impide).", ""]
    return "\n".join(l)


def main() -> int:
    res: dict = {"semilla": SEMILLA, "escenarios": {}}
    desbordes = 0
    for nombre, pausas in ESCENARIOS.items():
        corta = simular(p.BUFER_BLOQUES, pausas, DURACION_S)
        larga = simular(p.BUFER_BLOQUES, pausas, DURACION_LARGA_S)
        bm = bufer_minimo(pausas, DURACION_S)
        desbordes += corta["desbordes"] + larga["desbordes"]
        res["escenarios"][nombre] = {"corta": corta, "larga": larga, "bufer_minimo": bm}
        print(f"{nombre:20s} vacíos={corta['vacios']:3d} p={corta['p_vacio']:.2e} "
              f"nivel_min={larga['nivel_min_bloques']} medio={larga['nivel_medio_bloques']} vacíos_600s={larga['vacios']} "
              f"búfer_mín={bm}")
    res["desbordes_total"] = desbordes
    res["t_trama_ms"] = corta["t_trama_ms"]
    SALIDAS.mkdir(parents=True, exist_ok=True)
    (SALIDAS / "sim_creditos.json").write_text(
        json.dumps(res, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    (SALIDAS / "sim_creditos.md").write_text(informe(res), encoding="utf-8")
    if desbordes:
        print(f"ERROR: {desbordes} desbordes del búfer")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
