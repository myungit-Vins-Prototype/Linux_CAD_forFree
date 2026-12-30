#!/usr/bin/env python3
"""Rigenera copie dei PRT locali e confronta i risultati per lavorazione."""

import argparse
import concurrent.futures
import hashlib
import json
import math
import os
from pathlib import Path
import shutil
import subprocess
import tempfile


def digest(path):
    with path.open("rb") as stream:
        h = hashlib.sha256()
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            h.update(block)
    return h.hexdigest()


def rebuild(path, runner, timeout, skip_mass=False, variants=False):
    with tempfile.TemporaryDirectory(prefix="forge-audit-") as directory:
        root = Path(directory)
        copy = root / path.name
        output = root / "report.json"
        sha = digest(path)
        shutil.copyfile(path, copy)
        if digest(copy) != sha:
            raise RuntimeError(f"{path.name} modificato durante la copia")
        env = dict(os.environ, QT_QPA_PLATFORM="offscreen", QT_STYLE_OVERRIDE="Fusion",
                   QT_QPA_PLATFORMTHEME="", QT_QPA_OFFSCREEN_NO_GLX="1")
        command = [runner, "--audit-rebuild", copy, output]
        if skip_mass:
            command.append("--skip-mass")
        if variants:
            command.append("--variants")
        proc = subprocess.run(command, cwd=root,
                              env=env, timeout=timeout, capture_output=True)
        if proc.returncode:
            raise RuntimeError(f"{path.name} (uscita {proc.returncode}) "
                               + proc.stderr[-1024:].decode(errors="replace"))
        if digest(path) != sha:
            raise RuntimeError(f"{path.name} modificato durante la prova")
        return {"sha256": sha, **json.loads(output.read_text(encoding="utf-8"))}


def variant_differences(name, before, after):
    def index(rows):
        return {(v["index"], v["id"], v["percent"]): v for v in rows}

    a, b = index(before), index(after)
    for key in sorted(a.keys() | b.keys()):
        x, y = a.get(key), b.get(key)
        label = f"{name} [{key[0]}] {(x or y)['name']} {key[2]:+d}%"
        if not x or not y or x["distance"] != y["distance"]:
            yield f"{label} prova assente o quota diversa"
            continue
        if x["rejected"] != y["rejected"]:
            yield f"{label} modifica respinta {x['rejected']!r} → {y['rejected']!r}"
        left = {f["id"]: f for f in x["errors"]}
        right = {f["id"]: f for f in y["errors"]}
        if left != right:
            yield f"{label} errori {len(left)} → {len(right)}"
            for fid in sorted(left.keys() | right.keys()):
                old, new = left.get(fid, {}), right.get(fid, {})
                if old != new:
                    yield (f"  ID {fid} {(new or old)['name']} "
                           f"{old.get('error', 'OK')} → {new.get('error', 'OK')}")


def differences(before, after):
    for name in sorted(before.keys() | after.keys()):
        if name not in before or name not in after:
            yield f"{name} assente in una delle campagne"
            continue
        a, b = before[name], after[name]
        if a["sha256"] != b["sha256"]:
            yield f"{name} contenuto del PRT cambiato, confronto impossibile"
            continue
        if a.get("measure_mass", True) != b.get("measure_mass", True):
            yield f"{name} modalità di misura della massa diversa"
            continue
        if a["rebuild_errors"] != b["rebuild_errors"]:
            yield f"{name} errori {a['rebuild_errors']} → {b['rebuild_errors']}"
        if ("variants" in a) != ("variants" in b):
            yield f"{name} campagna delle varianti assente in un rapporto"
        elif "variants" in a:
            yield from variant_differences(name, a["variants"], b["variants"])
        def features(report):
            return {(f["index"], f["id"]): f for f in report["features"]}
        old, new = features(a), features(b)
        for key in sorted(old.keys() | new.keys()):
            left, right = old.get(key, {}), new.get(key, {})
            label = f"{name} [{key[0]}] ID {key[1]} {(right or left)['name']}"
            if not left or not right:
                yield f"{label} lavorazione mancante o spostata"
                continue
            for field in sorted(left.keys() | right.keys()):
                x, y = left.get(field), right.get(field)
                if field == "build_ms":
                    if x is not None and y is not None and x > 0 and round(y * 1e6) * 5 > round(x * 1e6) * 6:
                        print(f"AVVISO {label} costruzione {x:.6f} → {y:.6f} ms (+{100*(y/x-1):.2f}%)")
                    continue
                if field == "volume" and x is not None and y is not None:
                    if math.isclose(x, y, rel_tol=1e-8, abs_tol=1e-6):
                        continue
                if x != y:
                    yield f"{label} {field} {x!r} → {y!r}"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("runner", type=Path, help="forgecad_view_tests")
    parser.add_argument("directory", type=Path, help="cartella locale, senza sottocartelle")
    parser.add_argument("report", type=Path, help="nuovo file JSON fuori dai sorgenti")
    parser.add_argument("--baseline", type=Path, help="rapporto precedente sugli stessi file")
    parser.add_argument("--skip-mass", action="store_true", help="solo ricostruzione, senza le misure di massa successive")
    parser.add_argument("--variants", action="store_true",
                        help="varia singolarmente le estrusioni a distanza di +3%% e -3%% con Undo")
    parser.add_argument("--expect-count", type=int, help="richiedi questo numero di PRT prima della prova")
    parser.add_argument("--jobs", type=int, default=1)
    parser.add_argument("--timeout", type=int, default=1800, help="secondi per documento")
    args = parser.parse_args()
    files = sorted((p for p in args.directory.iterdir() if p.is_file() and p.suffix.lower() == ".prt"),
                   key=lambda p: p.stat().st_size, reverse=True)
    if args.expect_count is not None and len(files) != args.expect_count:
        parser.error(f"attesi {args.expect_count} PRT, trovati {len(files)}")
    if not files or args.jobs < 1 or args.timeout < 1 or not args.runner.is_file():
        parser.error("specificare eseguibile, almeno un PRT, parallelismo e timeout positivi")
    if args.report.suffix.lower() != ".json" or args.report.exists():
        parser.error("scegliere un nuovo rapporto .json")
    before = json.loads(args.baseline.read_text(encoding="utf-8")) if args.baseline else None
    results = {}
    failed = False
    with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as pool:
        tasks = {pool.submit(rebuild, path, args.runner.resolve(), args.timeout, args.skip_mass, args.variants): path.name for path in files}
        for task in concurrent.futures.as_completed(tasks):
            name = tasks[task]
            try:
                result = task.result()
                results[name] = result
                features = result["features"]
                first = next((f for f in features if f["error"]), None)
                print(name, result["sha256"], result["rebuild_errors"], "errori di ricostruzione su", len(features),
                      sum("mass_error" in f for f in features), "mass_error",
                      f"da [{first['index']}] {first['name']} {first['error']}" if first else "", flush=True)
                for f in features:
                    if "mass_error" in f:
                        print(name, "mass_error", f["index"], f["name"], f["mass_error"], flush=True)
                        failed = True
            except (OSError, ValueError, RuntimeError, subprocess.TimeoutExpired) as exc:
                print(name, exc, flush=True)
                failed = True
    if len(results) != len(files):
        return 2
    with args.report.open("x", encoding="utf-8") as stream:
        json.dump(results, stream, sort_keys=True, indent=2, ensure_ascii=False, allow_nan=False)
        stream.write("\n")
    print(len(results), "PRT,", sum(r["rebuild_errors"] for r in results.values()),
          "errori di ricostruzione,", sum("mass_error" in f for r in results.values() for f in r["features"]),
          "mass_error")
    if args.variants:
        variants = [v for report in results.values() for v in report["variants"]]
        print(len(variants), "varianti,", sum(bool(v["rejected"]) for v in variants), "respinte,",
              sum(bool(v["errors"]) for v in variants), "con errori")
    if before is not None:
        for delta in differences(before, results):
            print(delta)
            failed = True
    return int(failed)


if __name__ == "__main__":
    raise SystemExit(main())
