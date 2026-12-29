#!/usr/bin/env python3
"""Ripete le 382 segnalazioni storiche o i 140 casi di Svuota più il 3285, una costruzione per geometria e posa."""

import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
import csv
import math
from pathlib import Path
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("runner", type=Path)
    parser.add_argument("--jobs", type=int, default=2)
    parser.add_argument("--shell", action="store_true", help="Verifica i 140 svuotamenti storici e il caso 3285")
    args = parser.parse_args()
    runner = args.runner.resolve(strict=True)
    table = Path(__file__).resolve().parents[1] / "docs" / ("volumi-140.csv" if args.shell else "volumi-382.csv")
    with table.open(encoding="utf-8", newline="") as stream:
        rows = list(csv.DictReader(stream))
    counts = Counter(row["serie"] for row in rows)
    cases = {}
    seen = set()
    for row in rows:
        series, seed = row["serie"], int(row["seme"])
        key = (series[:2], seed)
        expected = float(row["riferimento"])
        if (series, seed) in seen or cases.setdefault(key, expected) != expected:
            raise ValueError(f"Seme duplicato o riferimenti discordi per {key}")
        seen.add((series, seed))
    if args.shell:
        if counts != {"sh": 140} or len(cases) != 140:
            raise ValueError("Matrice Svuota incompleta")
        # Controprova indipendente per sezioni del triangolo parzialmente
        # collassato. Conservare separatamente tutte le 140 righe storiche.
        if ("sh", 3285) in cases:
            raise ValueError("Il caso 3285 deve essere esterno alla serie storica")
        cases["sh", 3285] = 1966.041876083891
    elif counts != {"rb": 37, "sh2": 43, "sh5": 302} or len(cases) != 369:
        raise ValueError("Matrice incompleta")

    def verify(key):
        series, seed = key
        case = f"{series}:{seed}"
        result = subprocess.run([runner, case], text=True, capture_output=True, timeout=180)
        if result.returncode:
            raise RuntimeError(f"{case} ({result.returncode}) {result.stdout} {result.stderr}")
        name, number, ref, a, b = result.stdout.split()
        baseline = cases[key]
        if (name, int(number)) != key or not math.isclose(float(ref), baseline, rel_tol=1e-10):
            raise ValueError(f"Riferimento cambiato per {case}")
        errors = [abs(float(x) - baseline) / baseline for x in (a, b)]
        if not all(e <= 1e-9 for e in errors):
            raise ValueError(f"{case} scarti relativi {errors}")
        return max(errors), case

    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        worst, case = max(pool.map(verify, cases))
    print(f"{len(rows)} righe, {len(cases)} geometrie in due pose. "
          f"Scarto relativo massimo {worst:.4g} ({case}).")


if __name__ == "__main__":
    main()
