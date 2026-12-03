#!/usr/bin/env python3
"""Graba las dos imágenes (PROCPU y APPCPU) por el conector UART de la placa (CH343).

Sirve en Windows y en Linux. Desde que el enlace va por el USB nativo, el conector USB
ya no es el USB Serial/JTAG mientras corre el firmware, así que se graba por el UART.

    python scripts/grabar.py build/consola            # busca solo el puerto del CH343
    python scripts/grabar.py build/consola COM12      # o con el puerto indicado

Necesita esptool (pip install esptool). Las direcciones son las de la partición de
cada imagen: el PROCPU (con el bootloader simple) en 0x0 y el APPCPU en 0x2c0000.
"""

import subprocess
import sys
from pathlib import Path

from serial.tools import list_ports

CH343_VID = 0x1A86
IMAGENES = (("0x0", "app_procpu"), ("0x2c0000", "app_appcpu"))


def puerto_ch343() -> str:
    for p in list_ports.comports():
        if p.vid == CH343_VID:
            return p.device
    sys.exit("grabar: no encuentro el CH343; conecta el conector UART o indica el puerto")


def main() -> int:
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    build = Path(sys.argv[1])
    puerto = sys.argv[2] if len(sys.argv) > 2 else puerto_ch343()
    args = []
    for dir_, img in IMAGENES:
        binario = build / img / "zephyr" / "zephyr.bin"
        if not binario.is_file():
            sys.exit(f"grabar: falta {binario}; compila primero con --sysbuild")
        args += [dir_, str(binario)]
    print(f"grabar: {puerto}", flush=True)
    return subprocess.call([sys.executable, "-m", "esptool", "--chip", "esp32s3", "-p", puerto,
                            "-b", "921600", "write-flash", "--flash-mode", "dio",
                            "--flash-freq", "80m", "--flash-size", "8MB", *args])


if __name__ == "__main__":
    sys.exit(main())
