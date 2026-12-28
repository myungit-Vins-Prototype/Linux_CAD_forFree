#!/usr/bin/env python3
"""Campagna Svuota. Le prove riservate non sono usate per scegliere i casi di regressione."""
import argparse
import concurrent.futures
from pathlib import Path
import subprocess
import sys
from collections import Counter


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("runner", type=Path)
    parser.add_argument("--jobs", type=int, default=2)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--series", choices=("matrix", "review", "reserved"), required=True)
    args = parser.parse_args()
    matrix = args.series == "matrix"
    if matrix:
        ids = range(36)
    elif args.series == "review":
        ids = [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14,
               15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29,
               30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44,
               45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59,
               60, 61, 62, 63, 64, 65, 66, 67, 68, 69, 70, 71, 72, 74, 75,
               77, 79, 80, 82, 84, 85, 87, 89, 90, 92, 94, 95, 97, 100, 102,
               105, 107, 110, 112, 115, 117, 120, 125, 400, 401, 402, 403, 404, 405, 406,
               407, 408, 409, 410, 411, 412, 413, 414, 415, 416, 417, 418, 419, 420, 421,
               422, 423, 424, 425, 426, 427, 428, 429, 430, 431, 432, 433, 434, 435, 436,
               437, 438, 439, 440, 441, 442, 443, 444, 445, 447, 448, 449, 451, 452, 453,
               455, 456, 457, 459, 460, 461, 463, 464, 465, 467, 468, 471, 472, 475, 476,
               479, 483, 487, 491, 495, 499, 2000, 2001, 2002, 2003, 2004, 2005, 2006, 2007, 2008,
               2009, 2010, 2011, 2012, 2013, 2014, 2015, 2016, 2017, 2018, 2019, 2020, 2021, 2022, 2023,
               2024, 2025, 2026, 2027, 2028, 2029, 2030, 2031, 2032, 2033, 2034, 2035, 2036, 2037, 2038,
               2039, 2040, 2041, 2042, 2043, 2044, 2045, 2046, 2047, 2048, 2049, 2050, 2051, 2052, 2053,
               2054, 2055, 2057, 2058, 2059, 2060, 2062, 2063, 2064, 2065, 2067, 2068, 2069, 2070, 2072,
               2073, 2074, 2075, 2077, 2078, 2079, 2080, 2082, 2084, 2085, 2087, 2089, 2090, 2092, 2094,
               2095, 2097, 2099, 2100, 2102, 2104, 2105, 2107, 2110]
    else:
        ids = range(73800, 73848)

    def evaluate(index):
        cmd = [args.runner.resolve()] + (["matrix"] if matrix else []) + [str(index)]
        try:
            p = subprocess.run(cmd, capture_output=True, timeout=480 if matrix else 120, text=True)
        except subprocess.TimeoutExpired:
            return [f"{index}\tTIMEOUT"]
        rows = p.stdout.splitlines()
        if len(rows) != (24 if matrix else 1) or p.returncode not in (0, 1):
            print(p.stderr, file=sys.stderr)
            return [f"{index}\tPROCESS\t{p.returncode}"]
        return rows

    counts = Counter()
    with args.output.open("w", encoding="utf-8") as output, concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
        for lines in pool.map(evaluate, ids):
            for line in lines:
                print(line, file=output, flush=True)
                counts[line.split("\t")[1]] += 1
    print(dict(counts))
    return int(any(not name.startswith("ok-") for name in counts))


if __name__ == "__main__":
    sys.exit(main())
