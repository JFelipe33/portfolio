"""Comprueba que la ruta dura del APPCPU quedó en IRAM (CONFIG_APP_HARD_PATH_IRAM).

Uso: python comprobar_iram.py <zephyr.elf del APPCPU>

Con nm y objdump de la cadena xtensa del Zephyr SDK:
  - cada función de la ruta dura (RUTA_DURA) debe existir y estar en IRAM;
  - también todo lo que esas funciones llaman directamente (call0/4/8/12): una
    función `static inline` que el compilador no expandió aparece aquí;
  - y cualquier copia suelta de `biquad` o `pin_set` (p. ej. biquad.constprop.0).
Las llamadas indirectas (API de drivers) no se ven así: por eso i2s_esp32_write, que
el CMakeLists del APPCPU lleva a IRAM renombrando sus secciones, está en la lista.
Sale con 1 si algo queda fuera de [0x40370000, 0x403E0000).
"""

from __future__ import annotations

import glob
import os
import re
import subprocess
import sys
from pathlib import Path

IRAM = (0x40370000, 0x403E0000)
RUTA_DURA = [
    "audio", "dsp_procesar_bloque", "seguridad_alimentar",
    "seguridad_avisar_vacio", "i2s_esp32_write", "ipm_rx", "wdt_mordida",
    "consola_rb_mirar", "consola_rb_liberar", "consola_rb_ocupados",
    "ciclo_bloque",
    "dma_esp32_isr_handle_tx", "i2s_esp32_tx_callback", "i2s_esp32_tx_compl_transfer",
    "dma_esp32_reload", "dma_esp32_start",
    "dma_esp32_cache_flush_data", "dma_esp32_cache_invd_data",
    "cache_data_flush_range", "cache_data_invd_range",
    "gdma_hal_read_intr_status", "gdma_hal_clear_intr",
    "gdma_hal_reset", "gdma_hal_enable_intr", "gdma_hal_start_with_desc",
    "gdma_ahb_hal_read_intr_status", "gdma_ahb_hal_clear_intr",
    "gdma_ahb_hal_reset", "gdma_ahb_hal_enable_intr", "gdma_ahb_hal_start_with_desc",
]
# Obligatorias solo si su opción está activa en el .config de la imagen (al lado del ELF).
CONDICIONALES = {"gen_tono_bloque24": "CONFIG_CONSOLA_GENERADOR"}
SUELTAS = re.compile(r"^(biquad|pin_set)\b")
# Funciones que la ruta dura alcanza con l32r + callx (llamada larga) y pueden quedar
# en la flash porque solo corren fuera del bloque periódico:
PERMITIDAS_EN_FLASH = {
    "i2s_iniciar",            # iniciación del I2S, antes del primer bloque
    "i2s_arrancar",           # iniciación y rearranque tras un error del I2S
    "i2s_rearrancar",         # rearranque tras un error del I2S (se cuenta en i2s_reinicios)
    "seguridad_wdt_arrancar", # arranca el watchdog una vez, antes del primer bloque
    "dsp_iniciar",            # estado inicial del DSP, antes del primer bloque
    "ciclo_iniciar",          # estado inicial de arranque, antes del primer bloque
    "gen_tono_iniciar",       # tabla del tono (libm), una vez al arrancar
    "k_sleep",                # solo con K_FOREVER: memoria inválida, I2S que no arranca o
                              # `colgar` (con -O2 gcc la saca a una copia en la flash)
}
PREFIJO = "xtensa-espressif_esp32s3_zephyr-elf-"


def herramienta(nombre: str) -> str:
    """nm u objdump de la cadena xtensa del SDK (ZEPHYR_SDK_INSTALL_DIR o ~/zephyr-sdk-*)."""
    bases = [os.environ.get("ZEPHYR_SDK_INSTALL_DIR", "")] + sorted(
        glob.glob(str(Path.home() / "zephyr-sdk-*")), reverse=True)
    for base in filter(None, bases):
        ruta = Path(base) / "gnu" / PREFIJO.rstrip("-") / "bin" / (PREFIJO + nombre)
        if ruta.exists():
            return str(ruta)
    sys.exit(f"comprobar_iram: no encuentro {PREFIJO}{nombre} en el Zephyr SDK")


def en_iram(direccion: int) -> bool:
    return IRAM[0] <= direccion < IRAM[1]


def main() -> int:
    elf = sys.argv[1]
    nm = subprocess.run([herramienta("nm"), elf], capture_output=True, text=True,
                        check=True).stdout
    simbolos: dict[str, int] = {}
    funciones: set[int] = set()  # direcciones de todas las funciones (t/T), aun repetidas
    for linea in nm.splitlines():
        partes = linea.split()
        if len(partes) == 3 and partes[1].lower() == "t":
            simbolos.setdefault(partes[2], int(partes[0], 16))
            funciones.add(int(partes[0], 16))

    config = (Path(elf).parent / ".config").read_text(encoding="utf-8")
    ruta_dura = RUTA_DURA + [f for f, opcion in CONDICIONALES.items()
                             if re.search(rf"^{opcion}=y$", config, re.MULTILINE)]

    malos: list[str] = []
    faltan = [f for f in ruta_dura if f not in simbolos]
    revisar = {f for f in ruta_dura if f in simbolos}
    revisar |= {s for s in simbolos if SUELTAS.match(s)}
    # Destinos de l32r que son funciones (llamadas largas). Por dirección: dos funciones
    # estáticas pueden llamarse igual (p. ej. dos copias de pin_set).
    largas: set[tuple[str, int]] = set()

    objdump = herramienta("objdump")
    for f in sorted(revisar):
        if f not in ruta_dura:
            continue
        salida = subprocess.run([objdump, "-d", f"--disassemble={f}", elf],
                                capture_output=True, text=True, check=True).stdout
        for destino in re.findall(r"\scall(?:0|4|8|12)\s+[0-9a-f]+ <([^>+]+)>", salida):
            revisar.add(destino)
        # Con -mlongcalls, una llamada fuera de alcance (p. ej. a la flash) es l32r + callx.
        # objdump escribe: l32r a8, 403b547c <_init_end+0x7c> (43e0040c <pin_set>)
        for valor, nombre in re.findall(
                r"l32r\s+\S+,\s*[0-9a-f]+(?: <[^>]*>)? \(([0-9a-f]+) <([^>+]+)>\)", salida):
            if int(valor, 16) in funciones:  # una función, no una constante
                largas.add((nombre, int(valor, 16)))

    for s in sorted(revisar):
        d = simbolos.get(s)
        if d is not None and not en_iram(d):
            malos.append(f"{s} en 0x{d:08x}")
    for nombre, d in sorted(largas):
        base = re.split(r"[$.]", nombre)[0]  # sin sufijos de gcc ($constprop$0, .isra.0)
        if base not in PERMITIDAS_EN_FLASH and not en_iram(d):
            malos.append(f"{nombre} en 0x{d:08x} (llamada larga l32r + callx)")
    for f in faltan:
        malos.append(f"{f} no existe (¿se expandió o cambió de nombre?)")

    if malos:
        print("comprobar_iram: fuera de IRAM:\n  " + "\n  ".join(malos))
        return 1
    print(f"comprobar_iram: {len(revisar)} funciones de la ruta dura en IRAM ({elf})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
