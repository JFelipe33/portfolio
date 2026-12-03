"""Configuración de pytest para la comparación de la biblioteca DSP con la referencia.

  pytest tests/ref --vectores <q31.json> [--vectores <float.json>] [--salidas <carpeta>]

Cada archivo de vectores (de tests/dsp/exportar_dsp.c) se prueba por separado. Sin
--vectores es un error, no una omisión: un verde sin datos no demuestra nada.
Al final se imprime y se guarda (en --salidas) un resumen con las cifras peores.
"""

from __future__ import annotations

import json
from pathlib import Path

import pytest

RESUMEN: dict[str, dict[str, float]] = {}


def pytest_addoption(parser):
    parser.addoption("--vectores", action="append", default=[],
                     help="JSON generado por exportar_dsp (se puede repetir)")
    parser.addoption("--salidas", default=None,
                     help="carpeta para la gráfica y el resumen (tests/salidas)")


def pytest_configure(config):
    if not config.getoption("vectores"):
        raise pytest.UsageError("falta --vectores: sin datos de C no hay nada que comparar")


def pytest_generate_tests(metafunc):
    if "ruta_vectores" in metafunc.fixturenames:
        rutas = metafunc.config.getoption("vectores")
        metafunc.parametrize("ruta_vectores", rutas, ids=[Path(r).stem for r in rutas],
                             scope="module")


_cache: dict[str, dict] = {}


@pytest.fixture(scope="module")
def datos(ruta_vectores):
    if ruta_vectores not in _cache:
        with open(ruta_vectores, encoding="utf-8") as f:
            _cache[ruta_vectores] = json.load(f)
    return _cache[ruta_vectores]


@pytest.fixture(scope="session")
def salidas(request):
    ruta = request.config.getoption("salidas")
    if ruta is None:
        return None
    p = Path(ruta)
    p.mkdir(parents=True, exist_ok=True)
    return p


@pytest.fixture
def anotar(datos):
    """anotar(nombre, valor): guarda una cifra del resumen para la variante en curso."""
    variante = datos["variante"]

    def _anotar(nombre: str, valor: float):
        RESUMEN.setdefault(variante, {})[nombre] = valor

    return _anotar


def pytest_terminal_summary(terminalreporter, exitstatus, config):
    if not RESUMEN:
        return
    terminalreporter.section("Resumen DSP frente a la referencia")
    for variante, cifras in sorted(RESUMEN.items()):
        for nombre, valor in cifras.items():
            terminalreporter.write_line(f"{variante:6} {nombre:45} {valor:.6g}")
    ruta = config.getoption("salidas")
    if ruta:
        Path(ruta).mkdir(parents=True, exist_ok=True)
        with open(Path(ruta) / "resumen_dsp.json", "w", encoding="utf-8") as f:
            json.dump(RESUMEN, f, indent=2, sort_keys=True, ensure_ascii=False)
            f.write("\n")
