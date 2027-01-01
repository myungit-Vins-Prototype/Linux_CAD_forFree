#!/usr/bin/env python3
"""Esegue i test del kernel compilati con AddressSanitizer e UBSan.

I TIMEOUT di CTest sono tarati sulla build Release. Qui i comandi vengono da
CTest, ma ogni processo ha un unico limite piu' ampio. Le suite aggregata, di Sformo e di quantizzazione
usano un processo per caso. Un test fallisce per codice di uscita o
per qualunque segnalazione dei sanitizer.

    python3 tools/run_sanitizer_tests.py build-sanitizer --jobs 4
"""
import argparse
import concurrent.futures
import json
import os
import re
import subprocess
import sys
import time
from pathlib import Path

REPORT = re.compile(r"ERROR: \w+Sanitizer|runtime error:")


def exact_cases(binary):
    names = subprocess.run([binary, "--list"], check=True, capture_output=True, text=True).stdout.split()
    if not names:
        sys.exit(f"Nessun caso trovato in {binary}")
    # --exact esegue tutte le registrazioni omonime.
    return [(f"{Path(binary).name}/{name}", [binary, "--exact", name]) for name in dict.fromkeys(names)]


def commands(build):
    listing = subprocess.run(["ctest", "--test-dir", str(build), "--show-only=json-v1"],
                             check=True, capture_output=True, text=True).stdout
    result = {}
    for test in json.loads(listing)["tests"]:
        command = test.get("command")
        if not test["name"].startswith("forgekernel"):
            continue
        # CTest omette il comando se l'eseguibile manca.
        if not command or not Path(command[0]).is_file():
            sys.exit(f"Test non compilato: {test['name']}")
        binary = Path(command[0])
        if binary.name == "forgekernel_tests" and len(command) == 1:
            result.update(exact_cases(command[0]))
        else:
            result[test["name"]] = command
    return sorted(result.items())


def execute(item, timeout, environment):
    name, command = item
    start = time.monotonic()
    try:
        done = subprocess.run(command, env=environment, timeout=timeout, stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT, text=True, errors="replace")
        output, code = done.stdout, done.returncode
    except subprocess.TimeoutExpired as expired:
        raw = expired.stdout or b""
        output = raw if isinstance(raw, str) else raw.decode(errors="replace")
        code = "timeout"
    return name, code, bool(REPORT.search(output)), time.monotonic() - start, output


# Queste suite lunghe si sovrapponevano tutte nello stesso shard (oltre
# 12 GiB RSS complessivi con quattro processi). Distribuirle prima delle
# altre rende la separazione indipendente dai nomi dei nuovi test CTest.
HEAVY_SUITES = {"forgekernel_draft_tests", "forgekernel_nurbs_support_tests",
                "forgekernel_quantize_tests"}


def shard_tests(tests, index, count):
    if count > 1:
        tests = sorted(tests, key=lambda item: item[0] not in HEAVY_SUITES)
    # Dividi le suite dopo la distribuzione. Gli altri gruppi conservano
    # i propri test, anche quando si aggiungono casi alla suite.
    selected = []
    for name, command in tests[index - 1::count]:
        if name in {"forgekernel_draft_tests", "forgekernel_quantize_tests"} and len(command) == 1:
            selected.extend(exact_cases(command[0]))
        else:
            selected.append((name, command))
    return selected


def available_memory():
    # Informazione diagnostica del runner Linux, facoltativa sugli altri sistemi.
    try:
        for line in Path("/proc/meminfo").read_text().splitlines():
            if line.startswith("MemAvailable:"):
                return f", RAM disponibile {int(line.split()[1]) // 1024} MiB"
    except (OSError, ValueError, IndexError):
        pass
    return ""


def with_progress(futures, interval=60):
    pending = set(futures)
    start = time.monotonic()
    report_at = start + interval
    while pending:
        done, pending = concurrent.futures.wait(
            pending, timeout=max(0, report_at - time.monotonic()),
            return_when=concurrent.futures.FIRST_COMPLETED)
        yield from done
        now = time.monotonic()
        if pending and now >= report_at:
            active = sorted(futures[f] for f in pending if f.running())
            print(f"[{now - start:.0f} s] {len(futures) - len(pending)}/{len(futures)} terminati"
                  f"{available_memory()}. In corso: {', '.join(active) or '-'}", flush=True)
            report_at = now + interval


# Il raccordo su 46 spigoli può saturare la memoria del runner ASan
# se eseguito insieme alle suite lunghe. Isola ogni raggio nel suo gruppo.
CONTOURS = {"forgekernel_tests/BlendTopContourWithCornerRadiusEqualToFillet",
            "forgekernel_tests/BlendTopContourWithSmallerFillet"}


def run_batches(pool, tests, timeout, environment):
    # I reticoli trattengono molte allocazioni sotto ASan. Due casi
    # alla volta, separati dalle altre suite, col medesimo limite per caso.
    grids = [item for item in tests if item[0].startswith("forgekernel_quantize_tests/")]
    regular = [item for item in tests if item[0] not in CONTOURS and item not in grids]
    isolated = [[item] for item in tests if item[0] in CONTOURS]
    for batch in [regular, *(grids[i:i+2] for i in range(0,len(grids),2)), *isolated]:
        if batch and batch[0][0] in CONTOURS:
            print(f"Prova isolata: {batch[0][0]}{available_memory()}", flush=True)
        futures = {pool.submit(execute, item, timeout, environment): item[0] for item in batch}
        yield from with_progress(futures)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("build", type=Path)
    parser.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 2) // 2))
    parser.add_argument("--timeout", type=int, default=1500, help="secondi per processo")
    parser.add_argument("--shard", default="1/1", help="parte i/n della suite")
    parser.add_argument("--logs", type=Path, help="cartella per l'output dei test falliti")
    options = parser.parse_args()
    index, count = map(int, options.shard.split("/"))
    if not 1 <= index <= count:
        parser.error("--shard richiede i/n con 1 <= i <= n")
    tests = shard_tests(commands(options.build.resolve()), index, count)
    if not tests:
        sys.exit("Nessun test del kernel trovato")
    suppressions = Path(__file__).resolve().parent.parent / "cmake/lsan-suppressions.txt"
    environment = dict(os.environ, UBSAN_OPTIONS="print_stacktrace=1",
                       LSAN_OPTIONS=f"suppressions={suppressions}:print_suppressions=0")
    failed, slowest = [], []
    with concurrent.futures.ThreadPoolExecutor(options.jobs) as pool:
        print(f"Gruppo {index}/{count}, {len(tests)} prove, fino a {options.jobs} processi"
              f"{available_memory()}", flush=True)
        for done in run_batches(pool, tests, options.timeout, environment):
            name, code, reported, seconds, output = done.result()
            slowest.append((seconds, name))
            if code == 0 and not reported:
                continue
            failed.append(name)
            print(f"FALLITO {name}: esito {code}, sanitizer {'si' if reported else 'no'}\n{output[-6000:]}", flush=True)
            if options.logs:
                options.logs.mkdir(parents=True, exist_ok=True)
                (options.logs / (name.replace("/", "_") + ".log")).write_text(output)
    for seconds, name in sorted(slowest, reverse=True)[:8]:
        print(f"{seconds:8.1f} s  {name}")
    print(f"CPU disponibile a {options.jobs} processi, {sum(s for s, _ in slowest):.0f} s cumulati")
    print(f"{len(tests) - len(failed)}/{len(tests)} processi senza errori")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
