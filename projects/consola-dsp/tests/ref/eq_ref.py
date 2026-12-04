"""Referencia independiente del ecualizador, en doble precisión, con numpy y scipy.

No comparte código con la biblioteca en C: las fórmulas del Audio EQ Cookbook (Robert
Bristow-Johnson) están escritas de nuevo aquí, la respuesta en frecuencia la calcula
scipy.signal.sosfreqz, el filtrado scipy.signal.sosfilt y el cambio de banco un DF-I
en doble escrito a mano. Lo que sí se comparte son las *reglas* del diseño (rejilla y
margen de la preamplificación, rampa lineal dentro del bloque), que vienen como
parámetros en el archivo de vectores.
"""

from __future__ import annotations

import math

import numpy as np
from scipy import signal

SHELF_BAJO, PICO, SHELF_ALTO = 0, 1, 2
Q30 = 2.0**30
INT32_MIN, INT32_MAX = -(2**31), 2**31 - 1


def rbj(tipo: int, f0: float, ganancia_db: float, q: float, fs: float) -> np.ndarray:
    """Biquad RBJ normalizado: [b0, b1, b2, a1, a2] (a0 = 1)."""
    A = 10.0 ** (ganancia_db / 40.0)
    w0 = 2.0 * math.pi * f0 / fs
    cw, sw = math.cos(w0), math.sin(w0)
    alfa = sw / (2.0 * q)
    if tipo == PICO:
        b = [1 + alfa * A, -2 * cw, 1 - alfa * A]
        a = [1 + alfa / A, -2 * cw, 1 - alfa / A]
    else:
        k = 2.0 * math.sqrt(A) * alfa
        if tipo == SHELF_BAJO:
            b = [A * ((A + 1) - (A - 1) * cw + k), 2 * A * ((A - 1) - (A + 1) * cw),
                 A * ((A + 1) - (A - 1) * cw - k)]
            a = [(A + 1) + (A - 1) * cw + k, -2 * ((A - 1) + (A + 1) * cw),
                 (A + 1) + (A - 1) * cw - k]
        elif tipo == SHELF_ALTO:
            b = [A * ((A + 1) + (A - 1) * cw + k), -2 * A * ((A - 1) + (A + 1) * cw),
                 A * ((A + 1) + (A - 1) * cw - k)]
            a = [(A + 1) - (A - 1) * cw + k, 2 * ((A - 1) - (A + 1) * cw),
                 (A + 1) - (A - 1) * cw - k]
        else:
            raise ValueError(f"tipo de banda desconocido: {tipo}")
    a0 = a[0]
    return np.array([b[0] / a0, b[1] / a0, b[2] / a0, a[1] / a0, a[2] / a0])


IDENTIDAD = np.array([1.0, 0.0, 0.0, 0.0, 0.0])


def biquad_banda(tipo: int, f0: float, g_cdb: int, q_mil: int, fs: float) -> np.ndarray:
    """Regla del diseño: una banda a 0 dB es la identidad exacta (1, 0, 0, 0, 0), no la
    fórmula RBJ con b = a. La respuesta es la misma, pero el transitorio al cambiar de
    banco no: con b = a y estados de otro banco, la identidad tarda en asentarse."""
    if g_cdb == 0:
        return IDENTIDAD.copy()
    return rbj(tipo, f0, g_cdb / 100.0, q_mil / 1000.0, fs)


def biquads(ajustes: list, tipos: list, fs: float) -> list[np.ndarray]:
    """Un biquad por banda desde [[f0_hz, ganancia_cdb, q_mil], ...]."""
    return [biquad_banda(t, f0, g, q, fs) for t, (f0, g, q) in zip(tipos, ajustes)]


def sos(coefs: list[np.ndarray]) -> np.ndarray:
    """Formato de scipy: filas [b0, b1, b2, 1, a1, a2]."""
    return np.array([[c[0], c[1], c[2], 1.0, c[3], c[4]] for c in coefs])


def cuantizar_q230(c: np.ndarray, desplaz_max: int = 2):
    """Q2.30 con redondeo; numeradores divididos por 2^s con el menor s que cabe.
    Devuelve (enteros, s) o None si no cabe."""
    def cabe(v, bits):
        r = np.round(np.asarray(v) * 2.0**bits)
        return r if np.all((r >= INT32_MIN) & (r <= INT32_MAX)) else None

    a = cabe(c[3:], 30)
    if a is None:
        return None
    for s in range(desplaz_max + 1):
        b = cabe(c[:3], 30 - s)
        if b is not None:
            return np.concatenate([b, a]).astype(np.int64), s
    return None


def magnitud(coefs: list[np.ndarray], f: np.ndarray, fs: float) -> np.ndarray:
    """|H| de cada biquad en las frecuencias f (una fila por banda)."""
    return np.array([np.abs(signal.sosfreqz(sos([c]), worN=f, fs=fs)[1]) for c in coefs])


def max_tramos(coefs: list[np.ndarray], f: np.ndarray, fs: float) -> np.ndarray:
    """M(f): el mayor |H| entre los tramos de la cadena (tras la banda 1, tras la 2, …)."""
    return np.max(np.cumprod(magnitud(coefs, np.atleast_1d(f), fs), axis=0), axis=0)


def ganancia_cadena_max(coefs: list[np.ndarray], fs: float, puntos: int, f_min: float,
                        f0s: list[float], refinar: int, iteraciones: int) -> float:
    """Regla del diseño (réplica de eq_ganancia_cadena_max): rejilla logarítmica de f_min
    a Nyquist (0,5·fs, incluido) más la f0 de cada banda no plana; los `refinar` mayores máximos locales se
    refinan por sección áurea en log f entre sus vecinos. Nunca menos que 1."""
    f_max = 0.5 * fs
    f = np.geomspace(f_min, f_max, puntos)
    f = np.sort(np.concatenate([f, [g for g in f0s if f_min < g < f_max]]))
    m = max_tramos(coefs, f, fs)
    mejor = max(1.0, float(m.max()))
    m = m.copy()
    phi = (math.sqrt(5.0) - 1.0) / 2.0
    for _ in range(refinar):
        izq = np.concatenate([[True], m[1:] >= m[:-1]])
        der = np.concatenate([m[:-1] >= m[1:], [True]])
        candidatos = np.where(izq & der & (m > 1.0))[0]
        if len(candidatos) == 0:
            break
        i = candidatos[np.argmax(m[candidatos])]
        a, b = math.log(f[max(i - 1, 0)]), math.log(f[min(i + 1, len(f) - 1)])
        x1, x2 = b - phi * (b - a), a + phi * (b - a)
        m1, m2 = (float(v) for v in max_tramos(coefs, np.exp([x1, x2]), fs))
        for _ in range(iteraciones):
            if m1 < m2:
                a, x1, m1 = x1, x2, m2
                x2 = a + phi * (b - a)
                m2 = float(max_tramos(coefs, math.exp(x2), fs)[0])
            else:
                b, x2, m2 = x2, x1, m1
                x1 = b - phi * (b - a)
                m1 = float(max_tramos(coefs, math.exp(x1), fs)[0])
        mejor = max(mejor, m1, m2)
        m[i] = 0.0
    return mejor


def ganancia_cadena_verdadera(coefs: list[np.ndarray], fs: float, f_min: float,
                              puntos: int = 100_000) -> float:
    """Máximo "verdadero" de la cadena para verificar la regla: rejilla logarítmica densa
    (10^5 puntos por omisión), sin refinamiento ni f0. Independiente del algoritmo."""
    f = np.geomspace(f_min, 0.5 * fs, puntos)
    return max(1.0, float(max_tramos(coefs, f, fs).max()))


def preamp(ganancia_max: float, margen_cdb: float) -> float:
    """Regla del diseño: 1/(max(G, 1)·margen), también para la identidad."""
    return 1.0 / (max(ganancia_max, 1.0) * 10.0 ** (margen_cdb / 2000.0))


def volumen(pct: int) -> float:
    return 0.0 if pct == 0 else 10.0 ** ((-60.0 * (100 - pct) / 99.0) / 20.0)


def amplitud_tono(y: np.ndarray, f: float, fs: float, n0: int) -> float:
    """Amplitud de un tono de frecuencia conocida por mínimos cuadrados (seno, coseno, DC)."""
    n = n0 + np.arange(len(y))
    w = 2.0 * math.pi * f / fs
    M = np.column_stack([np.sin(w * n), np.cos(w * n), np.ones_like(n, dtype=float)])
    (s, c, _), *_ = np.linalg.lstsq(M, y, rcond=None)
    return math.hypot(s, c)


def snr_db(referencia: np.ndarray, medida: np.ndarray) -> float:
    error = medida - referencia
    return 10.0 * math.log10(np.sum(referencia**2) / max(np.sum(error**2), 1e-300))


def rampa(g0: float, g1: float, n: int) -> np.ndarray:
    """Rampa lineal del diseño: g0 + (g1 − g0)·(k + 1)/n, la última exactamente g1."""
    r = g0 + (g1 - g0) * (np.arange(1, n + 1) / n)
    r[-1] = g1
    return r


def rampa_preamp(g0: float, g1: float, n: int, n_bajada: int) -> np.ndarray:
    """La preamplificación baja en n_bajada muestras y sube en todo el bloque."""
    if g1 >= g0:
        return rampa(g0, g1, n)
    r = np.full(n, g1)
    r[:n_bajada] = rampa(g0, g1, n_bajada)
    return r


def df1_por_bloques(x: np.ndarray, bancos: list, n_bloque: int, n_bajada: int,
                     subpaso: int = 1) -> np.ndarray:
    """DF-I en doble con un banco por bloque y los estados conservados entre bancos.
    bancos[k] = (coefs, preamp, volumen) del bloque k; las ganancias cambian con rampa.
    En el bloque en que cambian, los coeficientes van de los viejos a los nuevos en
    línea recta, avanzando cada `subpaso` muestras, como dsp_procesar_bloque."""
    nb = len(bancos[0][0])
    x1 = [0.0] * nb
    x2 = [0.0] * nb
    y1 = [0.0] * nb
    y2 = [0.0] * nb
    y = np.zeros(len(x))
    pre_prev, vol_prev, coefs_prev = bancos[0][1], bancos[0][2], bancos[0][0]
    for k, (coefs, pre, vol) in enumerate(bancos):
        g_pre = rampa_preamp(pre_prev, pre, n_bloque, n_bajada)
        g_vol = rampa(vol_prev, vol, n_bloque)
        viejos = np.array(coefs_prev, dtype=float)
        nuevos = np.array(coefs, dtype=float)
        cambia = not np.array_equal(viejos, nuevos)
        pre_prev, vol_prev, coefs_prev = pre, vol, coefs
        for n in range(n_bloque):
            i = k * n_bloque + n
            v = x[i] * g_pre[n]
            if cambia:
                pasos = n_bloque // subpaso
                j = n // subpaso
                f = 1.0 if j + 1 >= pasos else (j + 1) / pasos
                coefs_n = viejos + (nuevos - viejos) * f
            else:
                coefs_n = coefs
            for b, c in enumerate(coefs_n):
                out = c[0] * v + c[1] * x1[b] + c[2] * x2[b] - c[3] * y1[b] - c[4] * y2[b]
                x2[b], x1[b], y2[b], y1[b] = x1[b], v, y1[b], out
                v = out
            y[i] = v * g_vol[n]
    return y
