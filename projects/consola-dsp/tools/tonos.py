#!/usr/bin/env python3
"""
Tonos de prueba de 1 kHz en varios formatos para las pruebas de conversión de
la aplicación (S7).

La aplicación debe convertir cualquier formato a 44,1 kHz estéreo de 16 bits. Si un
archivo de 48 kHz se reprodujera sin remuestrear, el tono saldría en
1000 · 44100 / 48000 ≈ 919 Hz: por eso cada archivo es un tono de frecuencia conocida.

Archivos (2 s, −6 dBFS, número entero de ciclos) en tests/salidas/tonos/:
- WAV de referencia (44,1 kHz, estéreo, 16 bits), mono, 48 kHz, 96 kHz y 24 bits.
- MP3 a 192 kbit/s, solo si ffmpeg con libmp3lame ya está instalado; si no, queda
  anotado en tonos.json (no se instala nada).

Los WAV son deterministas (su SHA-256 va en tonos.json); el MP3 depende de la versión
del codificador y no lleva huella. Los .wav y .mp3 no se versionan (.gitignore).

Uso: python tools/tonos.py
"""
from __future__ import annotations

import hashlib
import json
import shutil
import subprocess
import sys
import wave
from pathlib import Path

import numpy as np

RAIZ = Path(__file__).resolve().parents[1]
DESTINO = RAIZ / "tests" / "salidas" / "tonos"

F_TONO_HZ = 1000
DURACION_S = 2
AMPLITUD_DBFS = -6.0
MP3_KBPS = 192

# nombre, frecuencia de muestreo, canales, bits
FORMATOS = [
    ("tono_1k_44k1_estereo_16", 44100, 2, 16),
    ("tono_1k_44k1_mono_16", 44100, 1, 16),
    ("tono_1k_48k_estereo_16", 48000, 2, 16),
    ("tono_1k_96k_estereo_16", 96000, 2, 16),
    ("tono_1k_44k1_estereo_24", 44100, 2, 24),
]
MP3_ORIGEN = "tono_1k_44k1_estereo_16"


def escribir_wav(ruta: Path, fs: int, canales: int, bits: int) -> None:
    n = fs * DURACION_S
    a = 10 ** (AMPLITUD_DBFS / 20)
    x = a * np.sin(2 * np.pi * F_TONO_HZ * np.arange(n) / fs)
    escala = (1 << (bits - 1)) - 1
    m = np.round(x * escala).astype("<i4")
    m = np.repeat(m[:, None], canales, axis=1).reshape(-1)  # intercalado
    if bits == 16:
        datos = m.astype("<i2").tobytes()
    else:  # 24 bits: los tres bytes bajos de cada entero de 32 bits, little endian
        datos = m.view(np.uint8).reshape(-1, 4)[:, :3].tobytes()
    with wave.open(str(ruta), "wb") as w:
        w.setnchannels(canales)
        w.setsampwidth(bits // 8)
        w.setframerate(fs)
        w.writeframes(datos)


def codificar_mp3(origen: Path, destino: Path) -> str | None:
    """Devuelve None si se generó, o el motivo por el que no."""
    ffmpeg = shutil.which("ffmpeg")
    if ffmpeg is None:
        return "no hay ffmpeg instalado"
    r = subprocess.run([ffmpeg, "-hide_banner", "-loglevel", "error", "-y", "-i", str(origen),
                        "-c:a", "libmp3lame", "-b:a", f"{MP3_KBPS}k", "-map_metadata", "-1",
                        "-bitexact", str(destino)], capture_output=True, text=True)
    if r.returncode != 0:
        return f"ffmpeg sin libmp3lame o con error: {r.stderr.strip()[:200]}"
    return None


def main() -> int:
    DESTINO.mkdir(parents=True, exist_ok=True)
    manifiesto = {"f_tono_hz": F_TONO_HZ, "duracion_s": DURACION_S,
                  "amplitud_dbfs": AMPLITUD_DBFS, "archivos": []}
    for nombre, fs, canales, bits in FORMATOS:
        ruta = DESTINO / f"{nombre}.wav"
        escribir_wav(ruta, fs, canales, bits)
        manifiesto["archivos"].append({
            "archivo": ruta.name, "fs_hz": fs, "canales": canales, "bits": bits,
            "sha256": hashlib.sha256(ruta.read_bytes()).hexdigest()})
    mp3 = DESTINO / f"{MP3_ORIGEN.replace('_16', '')}.mp3"
    motivo = codificar_mp3(DESTINO / f"{MP3_ORIGEN}.wav", mp3)
    if motivo is None:
        manifiesto["archivos"].append({"archivo": mp3.name, "fs_hz": 44100, "canales": 2,
                                       "kbps": MP3_KBPS, "sha256": None})
    else:
        manifiesto["mp3_pendiente"] = motivo
    (DESTINO / "tonos.json").write_text(json.dumps(manifiesto, indent=2, ensure_ascii=False)
                                        + "\n", encoding="utf-8")
    for a in manifiesto["archivos"]:
        print(a["archivo"])
    if motivo:
        print("MP3 no generado:", motivo)
    return 0


if __name__ == "__main__":
    sys.exit(main())
