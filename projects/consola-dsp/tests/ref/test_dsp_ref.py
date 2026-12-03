"""Biblioteca DSP en C frente a la referencia independiente (eq_ref.py, scipy).

Criterios (01_plan_ejecucion.md, S2):
  - coeficientes: error ≤ 1 LSB de Q2.30 (y a lo sumo el 0,1 % con 1 LSB, para que
    truncar no pase por redondear) o ≤ 1 ulp de float32 (float), y el
    mismo desplazamiento de numeradores que elige la referencia;
  - barrido de 9 tonos por preset: ganancia medida frente a la curva teórica ≤ ±0,1 dB;
  - ruido blanco frente a scipy.signal.sosfilt en doble: SNR ≥ 90 dB (Q31);
  - cambio de banco a mitad: frente a un DF-I en doble con los estados conservados,
    SNR ≥ 90 dB (Q31);
  - preamplificación igual a la de la regla del diseño (≤ 0,01 dB) y sin saturaciones.
La variante float tiene sus propios umbrales de SNR (ver abajo).
"""

from __future__ import annotations

import math

import numpy as np
import pytest
from scipy import signal

import eq_ref

TOL_LSB_Q31 = 1
TOL_FRACCION_DISTINTOS = 0.001  # Q31: a lo sumo 1 de cada 1000 combinaciones con 1 LSB
TOL_ULP_FLOAT = 1
TOL_BARRIDO_DB = 0.1
SNR_MIN_Q31_DB = 90.0
# Variante float (experimento). ATENCIÓN: la variante float NO cumple el criterio
# de 90 dB del plan (S2) en graves; estos umbrales son de regresión (detectan que
# empeore), no de aceptación. Por qué: float32 tiene 24 bits de mantisa y en un DF-I
# con polos casi sobre el círculo unidad (shelf de graves) su redondeo se amplifica
# por la recursión; Q31 tiene 31 bits y acumulador de 64. Medido en S2: presets y
# extremos de 79 a 134 dB; el peor caso, shelf de graves a +12 dB en su frecuencia
# mínima (20 Hz), 57,0 dB (peor canal), frente a 96,5 dB de Q31 en el mismo caso. En
# S3 la rejilla de la preamplificación llega hasta Nyquist; la preamplificación de
# ese caso cambia en el redondeo y el mismo caso da 56,0 dB en float (95,5 dB en Q31):
# el ruido de redondeo de esta recursión varía ~1 dB con cambios mínimos del
# coeficiente. Los umbrales dejan unos 3 dB bajo lo medido.
SNR_MIN_FLOAT_DB = 75.0
SNR_MIN_FLOAT_DB_CASO = {"graves_en_f0_minima": 53.0}
TOL_PREAMP_DB = 0.01
# El máximo que estima la regla del diseño no debe quedar por debajo del máximo
# verdadero de la curva (rejilla densa de 10^5 puntos) en más de esto.
TOL_SUBESTIMACION_DB = 0.05


def escala(datos) -> float:
    """Valor de salida que corresponde a 1,0: 2^31 en las dos variantes (salida de 32 bits)."""
    return 2.0**31


def snr_min(datos, caso: str = "") -> float:
    if datos["variante"] == "float":
        return SNR_MIN_FLOAT_DB_CASO.get(caso, SNR_MIN_FLOAT_DB)
    return SNR_MIN_Q31_DB


def test_coeficientes_frente_a_rbj(datos, anotar):
    fs = datos["fs"]
    tipos = datos["tipos"]
    peor = 0.0
    distintos = 0
    for e in datos["coeficientes"]:
        ref = eq_ref.biquad_banda(tipos[e["banda"]], e["f0"], e["g"], e["q"], fs)
        c = np.array(e["c"], dtype=float)
        if datos["variante"] == "q31":
            cuant = eq_ref.cuantizar_q230(ref)
            assert cuant is not None, f"la referencia no cabe en Q2.30: {e}"
            esperado, s = cuant
            assert e["desplaz"] == s, f"desplazamiento distinto: {e} (ref {s})"
            error = np.max(np.abs(c - esperado))
            assert error <= TOL_LSB_Q31, f"{error} LSB en {e}"
            distintos += int(error > 0)
        else:
            ulp = np.spacing(np.abs(ref).astype(np.float32)).astype(float)
            error = float(np.max(np.abs(c - ref) / ulp))
            assert error <= TOL_ULP_FLOAT, f"{error} ulp en {e}"
        peor = max(peor, float(error))
    total = len(datos["coeficientes"])
    # ≤ 1 LSB no distingue redondear de truncar (truncar también yerra < 1 LSB). Los dos
    # lados redondean al par más cercano, así que solo un empate desplazado por el ruido
    # del double puede dar 1 LSB; truncar haría diferir a cerca de la mitad.
    assert distintos <= TOL_FRACCION_DISTINTOS * total, f"{distintos} de {total} difieren"
    anotar("coeficientes: error máximo (LSB Q2.30 o ulp)", peor)
    anotar("coeficientes: combinaciones probadas", total)
    if datos["variante"] == "q31":
        anotar("coeficientes: combinaciones con algún LSB distinto", distintos)


def preamp_ref(datos, ajustes) -> float:
    """Preamplificación según la regla del diseño, recalculada en Python."""
    coefs = eq_ref.biquads(ajustes, datos["tipos"], datos["fs"])
    f0s = [f0 for f0, g_cdb, _ in ajustes if g_cdb != 0]
    g = eq_ref.ganancia_cadena_max(coefs, datos["fs"], datos["preamp_puntos"],
                                   datos["preamp_f_min"], f0s, datos["preamp_refinar"],
                                   datos["preamp_iteraciones"])
    return eq_ref.preamp(g, datos["preamp_margen_cdb"])


def test_preamp_frente_al_maximo_verdadero(datos, anotar):
    """Verificación independiente de la regla: para un muestreo de f0, Q y ganancias en
    sus rangos (y los casos de barrido y ruido), el máximo que usó C (1/(preamp·margen))
    no queda por debajo del máximo verdadero de la curva acumulada (10^5 puntos con
    sosfreqz) en más de TOL_SUBESTIMACION_DB."""
    margen = 10.0 ** (datos["preamp_margen_cdb"] / 2000.0)
    peor = -math.inf
    casos = datos["preamp_muestreo"] + datos["barrido"] + datos["ruido"]
    for caso in casos:
        if all(g_cdb == 0 for _, g_cdb, _ in caso["ajustes"]):
            assert abs(caso["preamp"] * margen - 1.0) < 1e-6  # identidad: solo el margen
            continue
        coefs = eq_ref.biquads(caso["ajustes"], datos["tipos"], datos["fs"])
        verdadero = eq_ref.ganancia_cadena_verdadera(coefs, datos["fs"], datos["preamp_f_min"])
        estimado_c = 1.0 / (caso["preamp"] * margen)
        sub_db = 20.0 * math.log10(verdadero / estimado_c)
        assert sub_db <= TOL_SUBESTIMACION_DB, (
            f"{caso.get('nombre', caso['ajustes'])}: la regla subestima {sub_db:.3f} dB")
        peor = max(peor, sub_db)
    anotar("preamplificación: subestimación máxima frente a 10^5 puntos (dB)", peor)
    anotar("preamplificación: casos verificados contra el máximo verdadero", len(casos))


def test_preamplificacion_y_saturaciones(datos, anotar):
    peor = 0.0
    casos = datos["barrido"] + datos["ruido"]
    for caso in casos:
        esperado = preamp_ref(datos, caso["ajustes"])
        error = abs(20 * math.log10(caso["preamp"] / esperado))
        assert error <= TOL_PREAMP_DB, f"preamp de {caso['nombre']}: {error:.4f} dB"
        peor = max(peor, error)
    for caso in datos["ruido"]:
        assert caso["saturaciones"] == 0, f"saturó con {caso['nombre']}"
    for p in datos["barrido"]:
        for t in p["tonos"]:
            assert t["saturaciones"] == 0, f"saturó con {p['nombre']} a {t['f']} Hz"
    anotar("preamplificación: error máximo frente a la regla (dB)", peor)


def curva_db(datos, ajustes, f) -> np.ndarray:
    coefs = eq_ref.biquads(ajustes, datos["tipos"], datos["fs"])
    return 20.0 * np.log10(np.prod(eq_ref.magnitud(coefs, np.atleast_1d(f), datos["fs"]), axis=0))


def test_barrido_por_preset(datos, anotar, salidas):
    fs = datos["fs"]
    peor = 0.0
    medidos = {}
    for p in datos["barrido"]:
        pre = preamp_ref(datos, p["ajustes"])
        vol = eq_ref.volumen(100)
        a_in = p["amplitud"] / 32768.0
        filas = []
        for t in p["tonos"]:
            y = np.array(t["salida"], dtype=float) / escala(datos)
            a_out = eq_ref.amplitud_tono(y, t["f"], fs, t["inicio"])
            medido = 20 * math.log10(a_out / a_in)
            teorico = float(curva_db(datos, p["ajustes"], t["f"])[0]) + 20 * math.log10(pre * vol)
            error = medido - teorico
            assert abs(error) <= TOL_BARRIDO_DB, (
                f"{p['nombre']} a {t['f']:.0f} Hz: medido {medido:.3f} dB, "
                f"teórico {teorico:.3f} dB")
            peor = max(peor, abs(error))
            filas.append((t["f"], medido))
        medidos[p["nombre"]] = filas
    anotar("barrido: error máximo frente a la curva (dB)", peor)
    if salidas is not None and datos["variante"] == "q31":
        graficar(datos, medidos, salidas / "respuesta_presets.png")


def graficar(datos, medidos, ruta):
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt

    f = np.geomspace(20, 20000, 600)
    fig, ejes = plt.subplots(2, 2, figsize=(10, 7), sharex=True, sharey=True)
    for eje, p in zip(ejes.flat, datos["barrido"]):
        pre_db = 20 * math.log10(preamp_ref(datos, p["ajustes"]))
        eje.semilogx(f, curva_db(datos, p["ajustes"], f) + pre_db, color="0.3",
                     label="Referencia (Python, doble)")
        fm, gm = zip(*medidos[p["nombre"]])
        eje.semilogx(fm, gm, "o", color="tab:red", label="Medido en C (Q31)")
        eje.set_title(p["nombre"])
        eje.grid(True, which="both", alpha=0.3)
        eje.set_ylim(-14, 10)
    for eje in ejes[1]:
        eje.set_xlabel("Frecuencia (Hz)")
    for eje in ejes[:, 0]:
        eje.set_ylabel("Ganancia (dB, con preamplificación)")
    ejes[0, 0].legend(loc="lower left", fontsize=8)
    fig.suptitle("Respuesta de los presets: C frente a la referencia")
    fig.tight_layout()
    fig.savefig(ruta, dpi=120, metadata={"Software": None})
    plt.close(fig)


def test_ruido_frente_a_sosfilt(datos, anotar):
    peor = math.inf
    for caso in datos["ruido"]:
        coefs = eq_ref.biquads(caso["ajustes"], datos["tipos"], datos["fs"])
        s = eq_ref.sos(coefs)
        peor_caso = math.inf
        for canal in (0, 1):
            x = np.array(caso[f"entrada_{canal}"], dtype=float) / 32768.0
            y = np.array(caso[f"salida_{canal}"], dtype=float) / escala(datos)
            ref = signal.sosfilt(s, x * caso["preamp"]) * caso["volumen"]
            snr = eq_ref.snr_db(ref, y)
            umbral = snr_min(datos, caso["nombre"])
            assert snr >= umbral, f"{caso['nombre']} canal {canal}: SNR {snr:.1f} dB < {umbral}"
            peor_caso = min(peor_caso, snr)
        anotar(f"ruido: SNR {caso['nombre']} (dB, peor canal)", peor_caso)
        peor = min(peor, peor_caso)
    anotar("ruido: SNR mínima (dB)", peor)


def test_cambio_de_banco_a_mitad(datos, anotar):
    cb = datos["cambio_banco"]
    n = datos["n_bloque"]
    coefs_a = eq_ref.biquads(cb["ajustes_a"], datos["tipos"], datos["fs"])
    coefs_b = eq_ref.biquads(cb["ajustes_b"], datos["tipos"], datos["fs"])
    x = np.array(cb["entrada"], dtype=float) / 32768.0
    y = np.array(cb["salida"], dtype=float) / escala(datos)
    bloques = len(x) // n
    bancos = [(coefs_a, cb["preamp_a"], cb["volumen_a"]) if k < cb["bloque_del_cambio"]
              else (coefs_b, cb["preamp_b"], cb["volumen_b"]) for k in range(bloques)]
    ref = eq_ref.df1_por_bloques(x, bancos, n, datos["rampa_bajada"])
    assert cb["saturaciones"] == 0
    snr = eq_ref.snr_db(ref, y)
    assert snr >= snr_min(datos), f"SNR {snr:.1f} dB"
    # El transitorio del cambio no pasa del de la referencia: el error alrededor del
    # cambio es del mismo orden que en el resto.
    k = cb["bloque_del_cambio"] * n
    err_cambio = np.max(np.abs((y - ref)[k:k + n]))
    err_resto = np.max(np.abs((y - ref)[:k]))
    assert err_cambio <= 4 * err_resto + 1e-9, (err_cambio, err_resto)
    anotar("cambio de banco: SNR frente a DF-I en doble (dB)", snr)
