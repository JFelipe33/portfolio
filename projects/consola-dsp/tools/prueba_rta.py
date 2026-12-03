#!/usr/bin/env python3
"""
Prueba de tools/rta.py contra ejemplos con resultado calculado a mano.

1. Burns y Wellings, *Real-Time Systems and Programming Languages*, ejemplo de RTA
   (tabla del cap. 11): τ1 (C=3, T=7), τ2 (C=3, T=12), τ3 (C=5, T=20), D = T.
   A mano: R1 = 3; R2 = 3+3 = 6; R3: 5 → 11 → 14 → 17 → 20 → 20, luego R3 = 20.
2. Buttazzo, Fig. 4.13 (el ejemplo del curso, labs/presentations/img/sc_figs.py):
   τ1 (C=2, T=5), τ2 (C=4, T=7) con prioridades por periodo. R2: 4 → 6 → 8 > 7:
   no planificable con RM (el curso lo muestra con EDF).
3. Bloqueo: el ejemplo 1 con B2 = 1. R2: 4 → 7 → 7 (⌈7/7⌉ = 1), R2 = 7 = D2.
4. Jitter: τ1 (C=1, T=4, J=2), τ2 (C=2, T=10). R2: 3 → ⌈5/4⌉=2 → 4 → ⌈6/4⌉=2 → 4.
5. B_i automático: la sección no expropiable más larga de las de menor prioridad.

Se ejecuta sin argumentos (convención de verificar_todo) y también con pytest.
"""
from __future__ import annotations

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import rta  # noqa: E402


def conjunto(*cts, b=None, j=None):
    t = [{"C": float(c), "T": float(p), "D": float(p), "J": 0.0, "B": 0.0} for c, p in cts]
    for i, v in (b or {}).items():
        t[i]["B"] = float(v)
    for i, v in (j or {}).items():
        t[i]["J"] = float(v)
    return t


def test_burns_wellings():
    assert rta.rta(conjunto((3, 7), (3, 12), (5, 20)), hasta_plazo=False) == [3, 6, 20]


def test_buttazzo_4_13_no_planificable():
    t = conjunto((2, 5), (4, 7))
    assert rta.rta(t, hasta_plazo=False) == [2, 8]
    assert not rta.planificable(t)


def test_bloqueo():
    t = conjunto((3, 7), (3, 12), b={1: 1})
    assert rta.rta(t, hasta_plazo=False) == [3, 7]


def test_jitter():
    assert rta.rta(conjunto((1, 4), (2, 10), j={0: 2}), hasta_plazo=False) == [1, 4]


def test_bloqueo_automatico_y_c_max():
    t = conjunto((3, 7), (3, 12), (5, 20))
    for x, s in zip(t, (0.5, 2.0, 1.0)):
        x["S"] = s
    rta.bloqueos(t)
    assert [x["B"] for x in t] == [2.0, 1.0, 0.0]
    # Sin bloqueo, τ3 llega justo a 20: su C máx es 5.
    assert rta.c_max([dict(x, B=0.0) for x in t], 2) == 5


def test_divergente():
    # U de las de mayor prioridad = 1: no converge y se informa como infinito.
    assert rta.rta(conjunto((4, 4), (1, 10)), hasta_plazo=False)[1] == float("inf")


if __name__ == "__main__":
    pruebas = [f for n, f in sorted(globals().items()) if n.startswith("test_")]
    for f in pruebas:
        f()
    print(f"prueba_rta: {len(pruebas)} casos correctos")
