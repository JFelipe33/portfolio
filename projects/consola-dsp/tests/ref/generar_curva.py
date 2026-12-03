"""Vectores de la curva que dibuja la aplicación (S7), calculados con la referencia scipy.

La aplicación dibuja la suma en dB de las cinco bandas, sin preamplificación ni volumen,
de 20 Hz a 20 kHz. Este script la calcula con eq_ref.rbj y scipy.signal.sosfreqz (código
distinto del C#) para los presets de fábrica y unos ajustes al azar con semilla fija, y
la escribe en tests/vectores/curva.json. ConsolaDsp.Tests la compara en ±0,1 dB.

    python tests/ref/generar_curva.py
"""

from __future__ import annotations

import json
import random
from pathlib import Path

import numpy as np
from scipy import signal

import eq_ref

FS = 44100.0
TIPOS = [eq_ref.SHELF_BAJO, eq_ref.PICO, eq_ref.PICO, eq_ref.PICO, eq_ref.SHELF_ALTO]
# (f0 mínima, f0 máxima, q mínima, q máxima), como en protocolo.md §4.2.
RANGOS = [(20, 500, 707, 707), (50, 2000, 500, 4000), (200, 8000, 500, 4000),
          (1000, 16000, 500, 4000), (2000, 20000, 707, 707)]
PRESETS = {
    "Plano": [[80, 0, 707], [250, 0, 1000], [1000, 0, 1000], [4000, 0, 1000], [10000, 0, 707]],
    "Voz": [[80, -600, 707], [250, -200, 1000], [1000, 200, 1000], [3000, 400, 1000],
            [10000, 0, 707]],
    "Graves+": [[80, 600, 707], [250, 200, 700], [1000, 0, 1000], [4000, 0, 1000],
                [10000, 0, 707]],
    "Brillante": [[80, 0, 707], [250, 0, 1000], [1000, 0, 1000], [4000, 200, 1000],
                  [10000, 600, 707]],
}
PUNTOS = 31
DESTINO = Path(__file__).resolve().parents[1] / "vectores" / "curva.json"


def curva_db(ajustes: list, f: np.ndarray) -> list[float]:
    coefs = eq_ref.biquads(ajustes, TIPOS, FS)
    total = np.zeros(len(f))
    for c in coefs:
        _, h = signal.sosfreqz(eq_ref.sos([c]), worN=f, fs=FS)
        total += 20.0 * np.log10(np.abs(h))
    return [round(float(v), 6) for v in total]


def main() -> None:
    f = np.round(np.geomspace(20.0, 20000.0, PUNTOS), 6)
    casos = [{"nombre": n, "bandas": a} for n, a in PRESETS.items()]
    rnd = random.Random(7)
    for k in range(6):
        bandas = []
        for fmin, fmax, qmin, qmax in RANGOS:
            bandas.append([rnd.randint(fmin, fmax), 50 * rnd.randint(-24, 24),
                           rnd.randint(qmin, qmax)])
        casos.append({"nombre": f"azar_{k}", "bandas": bandas})
    for c in casos:
        c["db"] = curva_db(c["bandas"], f)
    datos = {
        "descripcion": "Curva de dibujo: suma en dB de las 5 bandas RBJ (sin preamp ni "
                       "volumen); bandas = [f0_hz, ganancia_cdb, q_mil].",
        "fs_hz": FS,
        "frecuencias_hz": [round(float(v), 6) for v in f],
        "casos": casos,
    }
    DESTINO.write_text(json.dumps(datos, indent=1) + "\n", encoding="utf-8")
    print(f"{DESTINO}: {len(casos)} casos x {PUNTOS} puntos")


if __name__ == "__main__":
    main()
