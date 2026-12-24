#!/usr/bin/env python3
"""Esegue i test del kernel compilati con AddressSanitizer e UBSan.

I TIMEOUT di CTest sono tarati sulla build Release. Qui i comandi vengono da
CTest, ma ogni processo ha un unico limite piu' ampio. forgekernel_tests e'
divisa in un processo per caso. Un test fallisce per codice di uscita o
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
            names = subprocess.run([command[0], "--list"], check=True, capture_output=True, text=True).stdout.split()
            for name in dict.fromkeys(names):
                result[f"forgekernel_tests/{name}"] = [command[0], "--exact", name]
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
    tests = commands(options.build.resolve())[index - 1::count]
    if not tests:
        sys.exit("Nessun test del kernel trovato")
    suppressions = Path(__file__).resolve().parent.parent / "cmake/lsan-suppressions.txt"
    environment = dict(os.environ, UBSAN_OPTIONS="print_stacktrace=1",
                       LSAN_OPTIONS=f"suppressions={suppressions}:print_suppressions=0")
    failed, slowest = [], []
    with concurrent.futures.ThreadPoolExecutor(options.jobs) as pool:
        for done in concurrent.futures.as_completed(
                pool.submit(execute, item, options.timeout, environment) for item in tests):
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
