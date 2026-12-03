#!/usr/bin/env python3
"""Transcribe los JSON de tests/vectores a un archivo .inc de C (ver tests/protocolo/vectores.h).

Solo copia los datos: no codifica, no decodifica ni calcula nada del protocolo, para
que la comparación siga siendo contra lo que generó la referencia en Python. Lo llama
CMake al configurar (tests/baterias.cmake) en los dos niveles de prueba.

Uso: vectores_a_c.py <carpeta de vectores> <archivo .inc de salida>
"""

from __future__ import annotations

import json
import sys
from pathlib import Path


def arreglo_bytes(nombre: str, hexa: str) -> str:
    datos = bytes.fromhex(hexa)
    if not datos:
        return f"static const uint8_t {nombre}[1] = {{0}};\n"
    filas = [", ".join(str(b) for b in datos[i:i + 32]) for i in range(0, len(datos), 32)]
    return f"static const uint8_t {nombre}[] = {{\n\t" + ",\n\t".join(filas) + "\n};\n"


def largo(hexa: str) -> int:
    return len(hexa) // 2


def cadena(texto: str) -> str:
    return json.dumps(texto, ensure_ascii=True)


def aplanar(campos: dict, prefijo: str = "") -> list[tuple[str, int]]:
    """Campos escalares; las listas de objetos (bandas de ESTADO) como "bandas.K.campo"."""
    salida = []
    for clave, valor in campos.items():
        if clave == "muestras":
            continue
        if isinstance(valor, list):
            for k, elem in enumerate(valor):
                salida += aplanar(elem, f"{prefijo}{clave}.{k}.")
        else:
            salida.append((prefijo + clave, int(valor)))
    return salida


def mensajes(lista: list, prefijo: str) -> tuple[str, str]:
    """Datos auxiliares y filas de un arreglo struct vec_mensaje."""
    aux, filas = [], []
    for i, m in enumerate(lista):
        nom = f"{prefijo}_{i}"
        aux.append(arreglo_bytes(f"{nom}_trama", m["trama"]))
        aux.append(arreglo_bytes(f"{nom}_carga", m["carga"]))
        campos, n_campos = "NULL", 0
        if aplanar(m.get("campos", {})):
            planos = aplanar(m["campos"])
            aux.append(f"static const struct vec_campo {nom}_campos[] = {{\n" +
                       "".join(f"\t{{{cadena(c)}, {v}LL}},\n" for c, v in planos) + "};\n")
            campos, n_campos = f"{nom}_campos", len(planos)
        muestras, n_muestras = "NULL", 0
        if "muestras" in m.get("campos", {}):
            valores = m["campos"]["muestras"]
            aux.append(f"static const int32_t {nom}_muestras[] = {{" +
                       ", ".join(str(v) for v in valores) + "};\n")
            muestras, n_muestras = f"{nom}_muestras", len(valores)
        resultado = cadena(m["resultado"]) if "resultado" in m else "NULL"
        filas.append(f"\t{{{cadena(m['nombre'])}, {m['codigo']}, {m['seq']}, {campos}, {n_campos}, "
                     f"{muestras}, {n_muestras}, {nom}_carga, {largo(m['carga'])}, "
                     f"{nom}_trama, {largo(m['trama'])}, {resultado}}},\n")
    return "".join(aux), "".join(filas)


def main() -> int:
    if len(sys.argv) != 3:
        print(__doc__)
        return 2
    carpeta, destino = Path(sys.argv[1]), Path(sys.argv[2])
    leer = lambda n: json.loads((carpeta / n).read_text(encoding="utf-8"))  # noqa: E731
    crc, cobs, msj = leer("crc16.json"), leer("cobs.json"), leer("mensajes.json")
    flj, cred = leer("flujo.json"), leer("creditos.json")

    out = ["/* Generado por tests/protocolo/vectores_a_c.py a partir de los JSON de tests/vectores."
           " No editar. */\n\n"]

    filas = []
    for i, c in enumerate(crc["casos"]):
        out.append(arreglo_bytes(f"crc_{i}", c["datos"]))
        filas.append(f"\t{{crc_{i}, {largo(c['datos'])}, {c['crc']}}},\n")
    out.append("static const struct vec_crc vec_crcs[] = {\n" + "".join(filas) + "};\n\n")

    filas = []
    for i, c in enumerate(cobs["casos"]):
        out.append(arreglo_bytes(f"cobs_e_{i}", c["entrada"]))
        out.append(arreglo_bytes(f"cobs_s_{i}", c["salida"]))
        filas.append(f"\t{{cobs_e_{i}, {largo(c['entrada'])}, cobs_s_{i}, {largo(c['salida'])}}},\n")
    out.append("static const struct vec_cobs vec_cobs_casos[] = {\n" + "".join(filas) + "};\n\n")

    for clave, prefijo in (("validos", "val"), ("invalidos", "inv")):
        aux, filas_m = mensajes(msj[clave], prefijo)
        out.append(aux)
        out.append(f"static const struct vec_mensaje vec_{clave}[] = {{\n{filas_m}}};\n\n")

    filas = []
    for i, f in enumerate(flj["flujos"]):
        out.append(arreglo_bytes(f"flujo_{i}", f["bytes"]))
        tramas = []
        for k, t in enumerate(f["tramas"]):
            out.append(arreglo_bytes(f"flujo_{i}_t{k}", t))
            tramas.append(f"\t{{flujo_{i}_t{k}, {largo(t)}}},\n")
        if not tramas:
            tramas.append("\t{NULL, 0},\n")
        out.append(f"static const struct vec_trama flujo_{i}_tramas[] = {{\n" + "".join(tramas) + "};\n")
        e = f["errores"]
        filas.append(f"\t{{{cadena(f['nombre'])}, flujo_{i}, {largo(f['bytes'])}, flujo_{i}_tramas, "
                     f"{len(f['tramas'])}, {e['cobs']}, {e['longitud']}, {e['crc']}, "
                     f"{e['desconocido']}}},\n")
    out.append(f"#define VEC_FLUJO_CAPACIDAD {flj['capacidad']}\n")
    out.append("static const struct vec_flujo vec_flujos[] = {\n" + "".join(filas) + "};\n\n")

    filas = []
    ops = {"iniciar": ("VEC_INICIAR", ("sesion", "enviados")),
           "enviada": ("VEC_ENVIADA", ("seq", "audio")),
           "credito": ("VEC_CREDITO", ("sesion", "limite", "recibidos", "ultima_seq"))}
    for i, esc in enumerate(cred["escenarios"]):
        evs = []
        for ev in esc["eventos"]:
            op, claves = ops[ev["op"]]
            args = [str(ev[c]) + "u" for c in claves] + ["0u"] * (4 - len(claves))
            evs.append(f"\t{{{op}, {', '.join(args)}, {int(ev['sincronizado'])}, "
                       f"{ev['disponible']}u}},\n")
        out.append(f"static const struct vec_cred_evento cred_{i}[] = {{\n" + "".join(evs) + "};\n")
        filas.append(f"\t{{{cadena(esc['nombre'])}, cred_{i}, {len(esc['eventos'])}}},\n")
    out.append(f"#define VEC_CRED_BYTES_AUDIO {cred['bytes_audio']}\n")
    out.append(f"#define VEC_CRED_HISTORIA {cred['historia']}\n")
    out.append("static const struct vec_cred_escenario vec_creditos[] = {\n" + "".join(filas) + "};\n")

    texto = "".join(out)
    destino.parent.mkdir(parents=True, exist_ok=True)
    # Solo se reescribe si cambia, para no recompilar la batería sin motivo.
    if not destino.exists() or destino.read_text(encoding="utf-8") != texto:
        destino.write_text(texto, encoding="utf-8", newline="\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
