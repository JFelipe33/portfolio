"""I-02 helper: known masses x repetitions against the calibrated weight node.

Usage (WSL, Zephyr environment active, serial monitor closed, node already
tared and calibrated with "apisens tare" / "apisens cal <kg>"):
    python i02_masas.py --port /dev/serial/by-id/<...> --masas 0.5 1.0 2.0 \
        --reps 5 --out entrega/evidence/F2/<fecha>_I-02.csv

For each repetition of each mass it asks the person to put the mass on the
platform, waits --settle seconds, takes --samples readings of "apisens stats"
one per second, and records their mean and spread. Between repetitions it asks
to take the mass off and records the empty platform too (return to zero).
At the end it prints and saves a summary: mean error, max |error| and
repeatability (std) per mass. Those numbers set the accuracy criterion.

Nothing here is invented: if a reading is missing, the row says so.
"""
import argparse, csv, datetime, re, statistics, sys, time

import serial

GOOD = re.compile(r"last good:\s+(-?[\d.]+) kg, (\d+) s ago")
RAW = re.compile(r"last raw:\s+(-?[\d.]+|nan) uV", re.I)


def stats(s):
    s.reset_input_buffer()
    s.write(b"apisens stats\r\n")
    t0, buf = time.time(), b""
    while time.time() - t0 < 1.2:
        buf += s.read(4096)
    txt = buf.decode(errors="replace")
    g, r = GOOD.search(txt), RAW.search(txt)
    kg = float(g.group(1)) if g and int(g.group(2)) <= 5 else None  # only fresh readings
    raw = float(r.group(1)) if r and r.group(1).lower() != "nan" else None
    return kg, raw


def sample(s, n):
    kgs, raws = [], []
    for _ in range(n):
        kg, raw = stats(s)
        if kg is not None:
            kgs.append(kg)
        if raw is not None:
            raws.append(raw)
        # each stats() call already takes ~1.2 s, so readings come about 1 s apart
    return kgs, raws


def ask(msg):
    input(f"\n>>> {msg}  [Enter cuando este listo] ")


ap = argparse.ArgumentParser()
ap.add_argument("--port", required=True)
ap.add_argument("--masas", type=float, nargs="+", required=True, help="kg de cada masa patron")
ap.add_argument("--reps", type=int, default=5)
ap.add_argument("--samples", type=int, default=5)
ap.add_argument("--settle", type=float, default=5.0)
ap.add_argument("--out", required=True)
a = ap.parse_args()

try:
    s = serial.Serial(a.port, 115200, timeout=0.2)
except serial.SerialException as e:
    sys.exit(f"No se pudo abrir {a.port}: {e}")

kg0, _ = stats(s)
if kg0 is None:
    sys.exit("El nodo no da peso: ¿esta calibrado (apisens tare, apisens cal <kg>)? "
             "Revisa 'apisens stats'.")

rows = []
with open(a.out, "w", newline="") as f:
    w = csv.writer(f)
    w.writerow(["hora_pc", "masa_ref_kg", "repeticion", "estado", "n_muestras",
                "kg_media", "kg_desv", "raw_media_uV", "error_kg"])
    for m in a.masas:
        for rep in range(1, a.reps + 1):
            for estado, ref in (("con_masa", m), ("vacia", 0.0)):
                ask(f"Masa {m} kg, repeticion {rep}/{a.reps}: "
                    + (f"PON la masa de {m} kg en la plataforma" if estado == "con_masa"
                       else "QUITA la masa (plataforma vacia)"))
                time.sleep(a.settle)
                kgs, raws = sample(s, a.samples)
                mean = statistics.fmean(kgs) if kgs else None
                sd = statistics.stdev(kgs) if len(kgs) > 1 else None
                rmean = statistics.fmean(raws) if raws else None
                err = (mean - ref) if mean is not None else None
                row = [datetime.datetime.now().strftime("%H:%M:%S"), m, rep, estado, len(kgs),
                       f"{mean:.4f}" if mean is not None else "",
                       f"{sd:.4f}" if sd is not None else "",
                       f"{rmean:.1f}" if rmean is not None else "",
                       f"{err:+.4f}" if err is not None else ""]
                w.writerow(row)
                f.flush()
                rows.append((m, estado, mean, err))
                print("   ", ", ".join(str(x) for x in row))

print("\n===== Resumen (solo filas con masa) =====")
summary = a.out.rsplit(".", 1)[0] + "_resumen.csv"
with open(summary, "w", newline="") as f:
    w = csv.writer(f)
    w.writerow(["masa_ref_kg", "n", "media_kg", "error_medio_kg", "error_max_abs_kg",
                "repetibilidad_desv_kg", "error_max_rel_pct"])
    worst = 0.0
    for m in a.masas:
        means = [r[2] for r in rows if r[0] == m and r[1] == "con_masa" and r[2] is not None]
        errs = [r[3] for r in rows if r[0] == m and r[1] == "con_masa" and r[3] is not None]
        if not errs:
            print(f"{m} kg: sin datos")
            w.writerow([m, 0, "", "", "", "", ""])
            continue
        emax = max(abs(e) for e in errs)
        worst = max(worst, emax)
        rep_sd = statistics.stdev(means) if len(means) > 1 else 0.0
        line = [m, len(errs), f"{statistics.fmean(means):.4f}", f"{statistics.fmean(errs):+.4f}",
                f"{emax:.4f}", f"{rep_sd:.4f}", f"{100 * emax / m:.2f}"]
        w.writerow(line)
        print(f"{m} kg: media {line[2]} kg, error medio {line[3]} kg, error max {line[4]} kg "
              f"({line[6]} %), repetibilidad {line[5]} kg")
    zeros = [r[3] for r in rows if r[1] == "vacia" and r[3] is not None]
    if zeros:
        print(f"Vuelta a cero: error max {max(abs(z) for z in zeros):.4f} kg")
    print(f"Peor error absoluto con masa: {worst:.4f} kg  -> base para el criterio de exactitud (con margen)")
print(f"Guardado: {a.out} y {summary}")
s.close()
