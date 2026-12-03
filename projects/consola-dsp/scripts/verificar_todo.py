#!/usr/bin/env python3
"""Compila todo y ejecuta todas las pruebas de consola-dsp: es la lista que define "terminado".

Por qué existe: cada fase se cierra solo si este script termina en verde. Las etapas
están en una tabla (ETAPAS) y no en código repetido, para que cada fase añada la suya
con una línea. Una etapa cuyo contenido todavía no existe se omite con aviso, no falla:
así el script corre desde S0 y se vuelve más exigente a medida que el proyecto crece.

Cada etapa escribe su salida completa en <build>/logs/<etapa>.log; en pantalla solo se
ve el resultado y, si falla, las últimas líneas del registro. Las etapas marcadas con
sin_advertencias fallan también si el compilador emite alguna advertencia.

Uso:
    python scripts/verificar_todo.py            # todas las etapas
    python scripts/verificar_todo.py --lista    # muestra las etapas y si se ejecutarían
    python scripts/verificar_todo.py --solo gcc firmware
    python scripts/verificar_todo.py -v         # muestra la salida de cada orden en vivo

Variables de entorno opcionales: VERIFICAR_BUILD (carpeta de compilación, por omisión
consola-dsp/build/verificar), WEST, DOTNET (rutas explícitas a los ejecutables).
"""

from __future__ import annotations

import argparse
import os
import re
import shutil
import subprocess
import sys
import time
from dataclasses import dataclass, field
from pathlib import Path
from typing import Callable

# Rutas relativas a la ubicación del script, no al directorio desde el que se llama.
RAIZ = Path(__file__).resolve().parent.parent  # consola-dsp/
BUILD = Path(os.environ.get("VERIFICAR_BUILD", RAIZ / "build" / "verificar")).resolve()
LOGS = BUILD / "logs"

# Placa del firmware: la misma que usa el curso para el ejemplo amp_node.
PLACA_ESP32S3 = "esp32s3_devkitc/esp32s3/procpu"
PLATAFORMA_TWISTER = "native_sim"

# Advertencias de gcc/ld ("warning:"), de MSBuild/C# ("warning CS8618:") y de CMake
# ("CMake Warning at ..." / "CMake Warning (dev)"). No coincide con resúmenes como "0 Warning(s)".
# Es una segunda barrera: la primera es que el propio proyecto las convierta en errores
# (convención: tests/CMakeLists.txt con -Wall -Wextra -Werror desde S1 y
# pc_app/Directory.Build.props con TreatWarningsAsErrors=true desde S8).
PATRON_ADVERTENCIA = re.compile(r"\bwarning( [A-Z]{2,}\d+)?:|\bCMake Warning\b", re.IGNORECASE)
LINEAS_COLA_ERROR = 30

# Etapas que ya deben tener contenido: si una de estas no lo tiene (borrado o renombrado),
# FALLA en vez de omitirse. Cada fase añade las suyas al cerrarse:
# S1 → "gcc", "twister"; S4 → "firmware"; S6 → "tools"; S7 → "dotnet".
ETAPAS_OBLIGATORIAS: set[str] = {"gcc", "twister", "firmware", "tools", "dotnet"}  # dotnet desde S7


# --------------------------------------------------------------------------------------
# Localización de herramientas
# --------------------------------------------------------------------------------------

def buscar_venv() -> Path | None:
    """Entorno virtual del workspace de Zephyr: el activo o el primer .venv hacia arriba."""
    activo = os.environ.get("VIRTUAL_ENV")
    if activo and (Path(activo) / "bin" / "python").exists():
        return Path(activo)
    for carpeta in [RAIZ, *RAIZ.parents]:
        candidato = carpeta / ".venv"
        if (candidato / "bin" / "python").exists():
            return candidato
    return None


VENV = buscar_venv()


def ejecutable(nombre: str, variable: str | None = None, extras: tuple[Path, ...] = ()) -> str | None:
    """Busca un ejecutable: variable de entorno, luego el venv, luego rutas extra, luego PATH."""
    candidatos = []
    if variable and os.environ.get(variable):
        candidatos.append(Path(os.environ[variable]))
    if VENV:
        candidatos.append(VENV / "bin" / nombre)
    candidatos.extend(extras)
    for c in candidatos:
        if c.exists() and os.access(c, os.X_OK):
            return str(c)
    return shutil.which(nombre)


PYTHON = str(VENV / "bin" / "python") if VENV else sys.executable
WEST = ejecutable("west", "WEST")
DOTNET = ejecutable("dotnet", "DOTNET", (Path.home() / ".dotnet" / "dotnet",))


def entorno() -> dict[str, str]:
    """Entorno de los subprocesos: venv y ~/.dotnet en el PATH, sin telemetría de .NET."""
    env = dict(os.environ)
    rutas = []
    if VENV:
        rutas.append(str(VENV / "bin"))
        env["VIRTUAL_ENV"] = str(VENV)
    if DOTNET:
        rutas.append(str(Path(DOTNET).parent))
        env.setdefault("DOTNET_ROOT", str(Path(DOTNET).parent))
    env["PATH"] = os.pathsep.join(rutas + [env.get("PATH", "")])
    env["DOTNET_CLI_TELEMETRY_OPTOUT"] = "1"
    env["DOTNET_NOLOGO"] = "1"
    # En WSL no hay libicu (instalarla pide sudo) y sin ella dotnet aborta al arrancar.
    # El modo invariante además hace las pruebas independientes del idioma del sistema;
    # el código C# usa CultureInfo.InvariantCulture de todos modos (ver historial.md).
    env.setdefault("DOTNET_SYSTEM_GLOBALIZATION_INVARIANT", "1")
    return env


# --------------------------------------------------------------------------------------
# Tabla de etapas
# --------------------------------------------------------------------------------------

Orden = list[str]


@dataclass
class Etapa:
    nombre: str
    descripcion: str
    # Devuelve None si la etapa puede ejecutarse, o el motivo para omitirla.
    falta: Callable[[], str | None]
    # Órdenes a ejecutar en secuencia (se detiene en la primera que falle).
    ordenes: Callable[[], list[Orden]]
    sin_advertencias: bool = False
    # Herramientas (nombre, ruta encontrada). Si falta una y el contenido ya existe, la etapa
    # falla: omitirla daría un verde falso.
    herramientas: tuple[tuple[str, str | None], ...] = ()
    # Carpetas que se borran antes de ejecutar: una compilación incremental no vuelve a
    # compilar lo que no cambió y sus advertencias no reaparecerían (verde falso).
    limpiar: tuple[Path, ...] = ()
    cwd: Path = field(default=RAIZ)


def requiere(*rutas: str) -> Callable[[], str | None]:
    """Condición de una etapa: existen todos los archivos o patrones glob indicados."""
    def comprobar() -> str | None:
        for r in rutas:
            if not any(RAIZ.glob(r)):
                return f"aún no existe ({r})"
        return None
    return comprobar


def scripts_tools() -> list[Path]:
    # Convención: cada tools/*.py corre sin argumentos con valores por omisión razonables;
    # los que empiezan por "_" son módulos auxiliares y no se ejecutan.
    return sorted(p for p in (RAIZ / "tools").glob("*.py") if not p.name.startswith("_"))


def requiere_tools() -> str | None:
    return None if scripts_tools() else "aún no existe (tools/*.py ejecutable, sin '_')"


def ordenes_tools() -> list[Orden]:
    return [[PYTHON, str(p)] for p in scripts_tools()]


# EnableWindowsTargeting: permite compilar ConsolaDsp.App (net8.0-windows) en Linux.
# SatelliteResourceLanguages=en: en modo invariante el SDK no reconoce los idiomas de los
# recursos satélite de los paquetes NuGet de pruebas y emite NETSDK1188 por cada uno
# (65 advertencias en un proyecto xUnit vacío); no copiarlos las elimina sin ocultar nada.
PROPIEDADES_DOTNET = ["-p:EnableWindowsTargeting=true", "-p:SatelliteResourceLanguages=en"]


def solucion_dotnet() -> str:
    candidatos = sorted((RAIZ / "pc_app").glob("*.sln")) + sorted((RAIZ / "pc_app").glob("*.slnx"))
    return str(candidatos[0])


def ordenes_firmware() -> list[Orden]:
    """Combinaciones de conf/ que usan las mediciones (diseno.md §11), las mínimas.

    Cada opción toca código distinto, así que basta que cada una compile al menos una vez:
      base         la imagen que se graba normalmente (ruta dura en IRAM)
      generador    tono interno de prueba (`generador on` en la consola)
      float        procesamiento en float en las dos imágenes
    """
    fw = RAIZ / "firmware"
    conf = fw / "conf"
    variantes: list[tuple[str, list[str]]] = [
        ("firmware", []),
        ("firmware_generador", [f"-Dapp_appcpu_EXTRA_CONF_FILE={conf / 'generador.conf'}"]),
        ("firmware_float", [f"-DSB_EXTRA_CONF_FILE={conf / 'float.conf'}"]),
    ]
    ordenes: list[Orden] = []
    for carpeta, extra in variantes:
        orden = [WEST, "build", "-p", "-b", PLACA_ESP32S3, str(fw / "app_procpu"), "--sysbuild",
                 "-d", str(BUILD / carpeta)]
        ordenes.append(orden + (["--", *extra] if extra else []))
    # En todas las variantes la ruta dura (y lo que llama directamente) debe estar en IRAM.
    for carpeta, _ in variantes:
        ordenes.append([PYTHON, str(RAIZ / "scripts" / "comprobar_iram.py"),
                        str(BUILD / carpeta / "app_appcpu" / "zephyr" / "zephyr.elf")])
    return ordenes


ETAPAS: list[Etapa] = [
    Etapa(
        "gcc",
        "Pruebas de firmware/lib con gcc del PC (CMake + CTest)",
        requiere("tests/CMakeLists.txt"),
        lambda: [
            ["cmake", "-S", str(RAIZ / "tests"), "-B", str(BUILD / "tests_gcc"), "-G", "Ninja",
             "-DCMAKE_BUILD_TYPE=Debug"],
            ["cmake", "--build", str(BUILD / "tests_gcc")],
            # --no-tests=error: un CMakeLists sin add_test() no debe contar como verde.
            ["ctest", "--test-dir", str(BUILD / "tests_gcc"), "--output-on-failure",
             "--no-tests=error"],
        ],
        sin_advertencias=True,
        limpiar=(BUILD / "tests_gcc",),
    ),
    Etapa(
        "twister",
        f"Suites ztest en {PLATAFORMA_TWISTER} con west twister",
        requiere("tests/**/testcase.yaml"),
        lambda: [[WEST, "twister", "-p", PLATAFORMA_TWISTER, "-T", str(RAIZ / "tests"),
                  "-O", str(BUILD / "twister"), "--clobber-output", "--inline-logs", "-v"]],
        herramientas=(("west", WEST),),
    ),
    Etapa(
        "firmware",
        f"Firmware de los dos núcleos con --sysbuild para {PLACA_ESP32S3}",
        requiere("firmware/app_procpu/CMakeLists.txt"),
        ordenes_firmware,
        sin_advertencias=True,
        herramientas=(("west", WEST),),
    ),
    Etapa(
        "tools",
        "Scripts de análisis de tools/ (RTA, créditos, tonos)",
        requiere_tools,
        ordenes_tools,
    ),
    Etapa(
        "dotnet",
        "Aplicación C#: dotnet build y dotnet test",
        requiere("pc_app/*.sln*"),
        lambda: [
            # --no-incremental: recompila todo para que las advertencias salgan siempre.
            [DOTNET, "build", solucion_dotnet(), *PROPIEDADES_DOTNET, "--no-incremental"],
            [DOTNET, "test", solucion_dotnet(), *PROPIEDADES_DOTNET, "--no-build"],
        ],
        sin_advertencias=True,
        herramientas=(("dotnet", DOTNET),),
    ),
]


# --------------------------------------------------------------------------------------
# Ejecución
# --------------------------------------------------------------------------------------

def ejecutar(etapa: Etapa, verboso: bool) -> tuple[str, str]:
    """Ejecuta una etapa; devuelve (estado, detalle) con estado en {pasa, falla, omitida}."""
    motivo = etapa.falta()
    if motivo:
        if etapa.nombre in ETAPAS_OBLIGATORIAS:
            return "falla", f"etapa obligatoria sin contenido: {motivo}"
        return "omitida", motivo
    faltan = [nombre for nombre, ruta in etapa.herramientas if ruta is None]
    if faltan:
        return "falla", f"no se encontró {', '.join(faltan)} (instálalo o indica su ruta)"
    ordenes = etapa.ordenes()
    if not ordenes:  # defensa: una etapa que no ejecuta nada no puede "pasar"
        return "falla", "la etapa no generó ninguna orden"

    for carpeta in etapa.limpiar:
        shutil.rmtree(carpeta, ignore_errors=True)
    LOGS.mkdir(parents=True, exist_ok=True)
    log = LOGS / f"{etapa.nombre}.log"
    env = entorno()
    # Líneas distintas: MSBuild repite cada advertencia en su resumen final.
    advertencias: set[str] = set()
    with log.open("w", encoding="utf-8") as f:
        for orden in ordenes:
            f.write(f"$ {' '.join(orden)}\n")
            f.flush()
            try:
                proc = subprocess.Popen(orden, cwd=etapa.cwd, env=env, stdout=subprocess.PIPE,
                                        stderr=subprocess.STDOUT, text=True, errors="replace")
            except OSError as error:
                f.write(f"{error}\n")
                return "falla", f"no se pudo ejecutar '{orden[0]}': {error}"
            assert proc.stdout is not None
            for linea in proc.stdout:
                f.write(linea)
                if verboso:
                    print("    " + linea, end="")
                if PATRON_ADVERTENCIA.search(linea):
                    advertencias.add(linea.strip())
            codigo = proc.wait()
            if codigo != 0:
                f.flush()
                mostrar_cola(log)
                return "falla", f"'{Path(orden[0]).name} {orden[1] if len(orden) > 1 else ''}' "\
                                f"salió con {codigo} (registro: {log})"

    if etapa.sin_advertencias and advertencias:
        print("    advertencias:")
        for linea in sorted(advertencias)[:LINEAS_COLA_ERROR]:
            print("    " + linea)
        return "falla", f"{len(advertencias)} advertencia(s) de compilación (registro: {log})"
    return "pasa", f"registro: {log}"


def mostrar_cola(log: Path) -> None:
    lineas = log.read_text(encoding="utf-8", errors="replace").splitlines()
    print(f"    --- últimas {LINEAS_COLA_ERROR} líneas de {log.name} ---")
    for linea in lineas[-LINEAS_COLA_ERROR:]:
        print("    " + linea)


def main() -> int:
    nombres = [e.nombre for e in ETAPAS]
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--solo", nargs="+", choices=nombres, metavar="ETAPA",
                    help=f"ejecuta solo estas etapas ({', '.join(nombres)})")
    ap.add_argument("--lista", action="store_true", help="muestra las etapas sin ejecutarlas")
    ap.add_argument("-v", "--verboso", action="store_true", help="muestra la salida en vivo")
    args = ap.parse_args()

    etapas = [e for e in ETAPAS if not args.solo or e.nombre in args.solo]

    print(f"consola-dsp: {RAIZ}")
    print(f"compilación: {BUILD}")
    print(f"python: {PYTHON}\nwest: {WEST or 'no encontrado'}\ndotnet: {DOTNET or 'no encontrado'}\n")

    if args.lista:
        for e in etapas:
            motivo = e.falta()
            obligatoria = " (obligatoria)" if e.nombre in ETAPAS_OBLIGATORIAS else ""
            estado = ("FALLA: " if obligatoria else "omitida: ") + motivo if motivo else "se ejecuta"
            print(f"  {e.nombre:<10} {e.descripcion}{obligatoria}  [{estado}]")
        return 0

    resultados = []
    for e in etapas:
        print(f"==> {e.nombre}: {e.descripcion}")
        inicio = time.monotonic()
        estado, detalle = ejecutar(e, args.verboso)
        duracion = time.monotonic() - inicio
        resultados.append((e.nombre, estado, duracion, detalle))
        print(f"    {estado.upper()}: {detalle}\n")

    print("Resumen")
    print(f"  {'etapa':<10} {'estado':<8} {'tiempo':>8}  detalle")
    for nombre, estado, duracion, detalle in resultados:
        print(f"  {nombre:<10} {estado:<8} {duracion:7.1f}s  {detalle}")

    fallas = [r for r in resultados if r[1] == "falla"]
    omitidas = [r for r in resultados if r[1] == "omitida"]
    pasan = len(resultados) - len(fallas) - len(omitidas)
    print(f"\n{pasan} pasan, {len(fallas)} fallan, {len(omitidas)} omitidas")
    if omitidas:
        print(f"AVISO: {len(omitidas)} etapa(s) omitida(s) por falta de contenido, no verificadas: "
              f"{', '.join(r[0] for r in omitidas)}. Si alguna ya debería existir, añádela a "
              "ETAPAS_OBLIGATORIAS.")
    return 1 if fallas else 0


if __name__ == "__main__":
    sys.exit(main())
