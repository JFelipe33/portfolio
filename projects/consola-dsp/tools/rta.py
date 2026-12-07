#!/usr/bin/env python3
"""
Análisis de tiempo de respuesta (RTA) de los dos núcleos (diseño §4).

Lee tools/tareas.yaml y, para cada núcleo, itera hasta un punto fijo (Buttazzo,
Fig. 4.17, con bloqueo y jitter de activación):

    R_i = C_i + B_i + sum_{h in hp(i)} ceil((R_i + J_h) / T_h) * C_h,   R_i <= D_i

B_i es la sección no expropiable más larga de las tareas de menor prioridad (con
spinlocks de un solo núcleo y la flash, una sola sección puede bloquear a i). En el
APPCPU además comprueba C_audio + C_ISR <= T y la meta de U de tareas.yaml (meta_u).

Por qué un script y no una hoja: los C_i (medidos en la placa, o estimados en las tareas
cortas sin pin) viven en tareas.yaml; si cambian, se vuelve a correr sin tocar el código. Comprueba también que las prioridades coinciden con los Kconfig.

Salida determinista en tests/salidas/rta.md y rta.json. Código de salida 1 si algún
hilo no cumple su plazo o el APPCPU no cumple C_audio + C_ISR <= T. Lo que no es
planificabilidad (presupuesto de REQ-02 y REQ-04, borrado de la flash sin audio) sale como
advertencia.

Uso: python tools/rta.py [tareas.yaml]
"""
from __future__ import annotations

import ast
import json
import math
import operator
import re
import sys
from pathlib import Path

import yaml

RAIZ = Path(__file__).resolve().parents[1]
SALIDAS = RAIZ / "tests" / "salidas"
KCONFIG = [RAIZ / "firmware" / "app_procpu" / "Kconfig",
           RAIZ / "firmware" / "app_appcpu" / "Kconfig"]

_OPS = {ast.Add: operator.add, ast.Mult: operator.mul}


def evaluar(expr) -> int:
    """Entero o expresión con enteros, + y * (las cantidades del conteo)."""
    if isinstance(expr, int):
        return expr

    def ev(n):
        if isinstance(n, ast.Expression):
            return ev(n.body)
        if isinstance(n, ast.Constant) and isinstance(n.value, int):
            return n.value
        if isinstance(n, ast.BinOp) and type(n.op) in _OPS:
            return _OPS[type(n.op)](ev(n.left), ev(n.right))
        raise ValueError(f"expresión no admitida: {expr!r}")

    return ev(ast.parse(str(expr), mode="eval"))


def costo_us(t: dict, cpu_hz: int) -> float:
    if "c_us" in t:
        return float(t["c_us"])
    ciclos = sum(evaluar(x["cantidad"]) * x["ciclos"] for x in t["conteo"])
    return ciclos * 1e6 / cpu_hz


def clave_prio(t: dict) -> tuple:
    # Las ISR van primero (entre ellas, la de menor T primero); luego los hilos.
    return (0, t["T_us"]) if t["prioridad"] == "isr" else (1, t["prioridad"])


def rta(tareas: list[dict], hasta_plazo: bool = True) -> list[float]:
    """tareas ordenadas de mayor a menor prioridad, con C, T, D, J, B en us.

    Con hasta_plazo, la iteración se detiene al pasar D_i (basta para el veredicto);
    sin él sigue hasta el punto fijo, o devuelve inf si no converge en 1 s.
    """
    resp = []
    for i, ti in enumerate(tareas):
        r = ti["C"] + ti["B"]
        while True:
            nuevo = ti["C"] + ti["B"] + sum(
                math.ceil((r + th.get("J", 0.0)) / th["T"] - 1e-12) * th["C"]
                for th in tareas[:i])
            if nuevo > (ti["D"] if hasta_plazo else 1e6):
                r = nuevo if hasta_plazo else math.inf
                break
            if abs(nuevo - r) < 1e-9:
                r = nuevo
                break
            r = nuevo
        resp.append(r)
    return resp


def bloqueos(tareas: list[dict]) -> None:
    for i, t in enumerate(tareas):
        t["B"] = max((x["S"] for x in tareas[i + 1:]), default=0.0)


def planificable(tareas: list[dict]) -> bool:
    return all(r <= t["D"] + 1e-9 for r, t in zip(rta(tareas), tareas))


def c_max(tareas: list[dict], i: int) -> float | None:
    """Mayor C_i (resolución 1 us) con el que todo el núcleo sigue planificable."""
    copia = [dict(t) for t in tareas]
    copia[i]["C"] = 0.0
    if not planificable(copia):
        return None
    lo, hi = 0.0, float(copia[i]["D"])
    while hi - lo > 1.0:
        mid = (lo + hi) / 2
        copia[i]["C"] = mid
        lo, hi = (mid, hi) if planificable(copia) else (lo, mid)
    return math.floor(lo)


def leer_kconfig() -> dict[str, int]:
    vals = {}
    for k in KCONFIG:
        texto = k.read_text(encoding="utf-8")
        for m in re.finditer(r"^config (\w+)\n(?:(?!^config ).*\n)*?\s+default (\d+)\s*$",
                             texto, re.M):
            vals[m.group(1)] = int(m.group(2))
    return vals


def preparar(nucleo: dict, cpu_hz: int, kconf: dict[str, int], errores: list[str]) -> list[dict]:
    tareas = []
    for t in nucleo["tareas"]:
        if "kconfig" in t and kconf.get(t["kconfig"]) != t["prioridad"]:
            errores.append(f"{t['nombre']}: prioridad {t['prioridad']} y {t['kconfig']} = "
                           f"{kconf.get(t['kconfig'])} en Kconfig")
        tareas.append({**t, "C": costo_us(t, cpu_hz), "T": float(t["T_us"]),
                       "D": float(t["D_us"]), "J": float(t.get("J_us", 0)),
                       "S": float(t.get("no_expropiable_us", 0))})
    tareas.sort(key=clave_prio)
    bloqueos(tareas)
    return tareas


def analizar(datos: dict) -> dict:
    cpu_hz = int(datos["cpu_hz"])
    kconf = leer_kconfig()
    errores: list[str] = []
    avisos: list[str] = []
    res: dict = {"cpu_hz": cpu_hz, "nucleos": {}}
    por_nombre: dict[tuple[str, str], dict] = {}

    for nombre_n, nucleo in datos["nucleos"].items():
        tareas = preparar(nucleo, cpu_hz, kconf, errores)
        filas = []
        for i, (t, r) in enumerate(zip(tareas, rta(tareas, hasta_plazo=False))):
            ok = r <= t["D"] + 1e-9
            fila = {"nombre": t["nombre"], "prioridad": t["prioridad"], "T_us": t["T"],
                    "D_us": t["D"], "J_us": t["J"], "C_us": round(t["C"], 1),
                    "origen": t["origen"], "B_us": t["B"], "R_us": round(r, 1) if r != math.inf else None,
                    "holgura_us": round(t["D"] - r, 1) if ok else None,
                    "C_max_us": c_max(tareas, i), "cumple": ok}
            filas.append(fila)
            por_nombre[(nombre_n, t["nombre"])] = fila
            if not ok:
                errores.append(f"{nombre_n}/{t['nombre']}: R = {r / 1000:.2f} ms > "
                               f"D = {t['D'] / 1000:.2f} ms")
        u = sum(t["C"] / t["T"] for t in tareas)
        res["nucleos"][nombre_n] = {"tareas": filas, "U": round(u, 4)}

        if "periodo_audio_us" in nucleo:
            per = float(nucleo["periodo_audio_us"])
            audio = next(t for t in tareas if t["nombre"] == "audio")
            c_isr = sum(math.ceil(per / t["T"]) * t["C"] for t in tareas if t["prioridad"] == "isr")
            u_ap = (audio["C"] + c_isr) / per
            ok = audio["C"] + c_isr <= per
            res["nucleos"][nombre_n]["condicion"] = {
                "C_audio_us": round(audio["C"], 1), "C_isr_us": round(c_isr, 1), "T_us": per,
                "U": round(u_ap, 6), "meta_U": nucleo["meta_u"], "cumple": ok,
                "cumple_meta": u_ap <= nucleo["meta_u"]}
            if not ok:
                errores.append(f"{nombre_n}: C_audio + C_ISR = {audio['C'] + c_isr:.0f} us > T")
            if u_ap > nucleo["meta_u"]:
                avisos.append(f"{nombre_n}: U = {u_ap:.3f} pasa la meta {nucleo['meta_u']}")

    res["riesgos"] = riesgos(datos, res, por_nombre, kconf, avisos)
    res["errores"], res["advertencias"] = errores, avisos
    return res


def riesgos(datos, res, por_nombre, kconf, avisos) -> dict:
    rg = datos["riesgos"]
    bloque = float(datos["nucleos"]["appcpu"]["periodo_audio_us"])
    coef = por_nombre[("procpu", "coef")]
    n_i2s = kconf["CONSOLA_I2S_BLOQUES"]
    rx = por_nombre[("procpu", "enlace_rx")]
    usb = rg["latencia_usb_us"]
    # REQ-02 desde el fin de la trama, con tres bancos (coef no espera):
    # latencia del USB + R de enlace_rx + R de coef + hasta 1 bloque a que empiece
    # el siguiente + cola del I2S (N-1 bloques ya entregados suenan antes) + filtro del
    # DAC. Sumar R_rx y R_coef cuenta dos veces la interferencia: conservador.
    r_coef = coef["R_us"] if coef["R_us"] is not None else math.inf
    req02 = (usb + rx["R_us"] + r_coef + bloque + (n_i2s - 1) * bloque
             + rg["dac_retardo_us"])
    # REQ-04 desde el fin de la trama hasta que empieza el bloque silenciado: latencia
    # del USB + R de enlace_rx (marca `silencio`) + hasta 1 bloque a que el audio lo
    # lea al empezar el siguiente (ese bloque baja el volumen a 0 con su rampa).
    req04 = usb + rx["R_us"] + bloque
    # Borrado de la flash: bloquearía a enlace_rx con las interrupciones apagadas. Solo
    # ocurre sin audio (guardar con el audio sonando responde OCUPADO): informativo.
    r_borrado = rx["R_us"] - rx["B_us"] + rg["borrado_flash_us"]
    out = {
        "req02": {"peor_us": None if req02 == math.inf else round(req02, 1),
                  "plazo_us": rg["req02_ms"] * 1000, "i2s_bloques": n_i2s,
                  "dac_us": rg["dac_retardo_us"], "dac_como": rg["dac_retardo_como"],
                  "cumple": req02 <= rg["req02_ms"] * 1000},
        "req04": {"peor_us": round(req04, 1), "plazo_us": rg["req04_ms"] * 1000,
                  "cumple": req04 <= rg["req04_ms"] * 1000},
        "borrado_flash": {"B_us": rg["borrado_flash_us"], "R_enlace_rx_us": round(r_borrado, 1),
                          "D_enlace_rx_us": rx["D_us"], "como": rg["borrado_flash_como"]},
    }
    if not out["req02"]["cumple"]:
        avisos.append(f"REQ-02: peor caso {req02 / 1000:.2f} ms > {rg['req02_ms']} ms "
                      f"(cola del I2S de {n_i2s} bloques)")
    if not out["req04"]["cumple"]:
        avisos.append(f"REQ-04: peor caso {req04 / 1000:.2f} ms > {rg['req04_ms']} ms")
    return out


def ms(us) -> str:
    if us == math.inf:
        return "∞"
    return "—" if us is None else f"{us / 1000:.3f}".replace(".", ",")


def informe(res: dict) -> str:
    l = ["# RTA de la Consola DSP", "",
         "Generado por `tools/rta.py` a partir de `tools/tareas.yaml`. Tiempos en ms. "
         "El origen de cada $C_i$ está en la tabla: **medido** es el ancho máximo del pulso en el "
         "Analog Discovery 2 y **estimado** es una cota (ver `tareas.yaml`).", "",
         "$$R_i = C_i + B_i + \\sum_{h \\in hp(i)} \\left\\lceil \\frac{R_i + J_h}{T_h} "
         "\\right\\rceil C_h \\qquad R_i \\le D_i$$", "",
         "$B_i$: sección no expropiable más larga de las tareas de menor prioridad. "
         "$C_{máx}$: mayor $C_i$ con el que todo el núcleo sigue planificable.", ""]
    for nombre, n in res["nucleos"].items():
        l += [f"## {nombre.upper()} (U total = {n['U']:.3f})".replace(".", ","), "",
              "| Tarea | Prio | T | D | J | C (origen) | B | R | Holgura | C máx | Cumple |",
              "| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |"]
        for f in n["tareas"]:
            l.append(f"| `{f['nombre']}` | {f['prioridad']} | {ms(f['T_us'])} | {ms(f['D_us'])} | "
                     f"{ms(f['J_us'])} | {ms(f['C_us'])} ({f['origen']}) | {ms(f['B_us'])} | "
                     f"{ms(f['R_us']) if f['R_us'] is not None else '∞'} | "
                     f"{ms(f['holgura_us'])} | {ms(f['C_max_us'])} | "
                     f"{'sí' if f['cumple'] else '**no**'} |")
        if "condicion" in n:
            c = n["condicion"]
            l += ["", "$$C_{audio} + C_{ISR} = " f"{ms(c['C_audio_us'])} + {ms(c['C_isr_us'])}"
                  f" \\le T = {ms(c['T_us'])}" " \\ \\text{ms}$$", "",
                  f"Cumple: {'sí' if c['cumple'] else '**no**'}. "
                  f"$U_{{APPCPU}} = {c['U']:.3f}$".replace(".", ",") +
                  f" (meta $\\le {str(c['meta_U']).replace('.', '{,}')}$: "
                  f"{'sí' if c['cumple_meta'] else '**no**'})."]
        l.append("")
    rg = res["riesgos"]
    r2, r4, bf = rg["req02"], rg["req04"], rg["borrado_flash"]
    l += ["## Presupuestos de extremo a extremo y riesgos", "",
          "| Caso | Peor caso | Plazo | Cumple |", "| --- | --- | --- | --- |",
          f"| REQ-02 desde el fin de la trama: latencia del USB + $R$ de `enlace_rx` + "
          f"$R$ de `coef` + hasta 1 bloque + cola del I2S ({r2['i2s_bloques'] - 1} bloque) + filtro "
          f"del DAC | {ms(r2['peor_us'])} | {ms(r2['plazo_us'])} | "
          f"{'sí' if r2['cumple'] else '**no**'} |",
          f"| REQ-04 desde el fin de la trama hasta el bloque silenciado: latencia del USB "
          f"+ $R$ de `enlace_rx` + hasta 1 bloque | {ms(r4['peor_us'])} | {ms(r4['plazo_us'])} | {'sí' if r4['cumple'] else '**no**'} |",
          f"| `enlace_rx` con un borrado de sector de la flash (solo sin audio) | "
          f"{ms(bf['R_enlace_rx_us'])} | {ms(bf['D_enlace_rx_us'])} | no aplica con audio |", "",
          f"Filtro del DAC: {r2['dac_como']}.", "",
          f"Borrado de la flash: {bf['como']}.", ""]
    if res["errores"]:
        l += ["## No planificable", ""] + [f"- {e}" for e in res["errores"]] + [""]
    l += ["## Advertencias", ""] + [f"- {a}" for a in res["advertencias"]] + [""]
    return "\n".join(l)


def main() -> int:
    ruta = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).with_name("tareas.yaml")
    res = analizar(yaml.safe_load(ruta.read_text(encoding="utf-8")))
    SALIDAS.mkdir(parents=True, exist_ok=True)
    (SALIDAS / "rta.json").write_text(json.dumps(res, indent=2, ensure_ascii=False) + "\n",
                                      encoding="utf-8")
    (SALIDAS / "rta.md").write_text(informe(res), encoding="utf-8")
    for nombre, n in res["nucleos"].items():
        for f in n["tareas"]:
            print(f"{nombre:7s} {f['nombre']:17s} C={f['C_us']:9.1f} B={f['B_us']:7.1f} "
                  f"R={f['R_us'] if f['R_us'] is not None else math.inf:9.1f} D={f['D_us']:8.0f} {'ok' if f['cumple'] else 'NO'}")
    for a in res["advertencias"]:
        print("advertencia:", a)
    for e in res["errores"]:
        print("NO PLANIFICABLE:", e)
    return 1 if res["errores"] else 0


if __name__ == "__main__":
    sys.exit(main())
