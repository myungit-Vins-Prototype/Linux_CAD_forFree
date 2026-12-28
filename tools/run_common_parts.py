"""Esegue i pezzi comuni in processi separati e confronta le due pose per stadio."""
import argparse
import collections
import concurrent.futures
import json
import math
from pathlib import Path
import subprocess
import sys

FAMILIES = ('guscio stampato', 'bicchiere', 'staffa a L', 'flangia', 'blocco con tasca', 'asola')
# Campagna della sonda iniziale, compresi gli ultimi lotti a passo 11.
ORIGINAL = list(range(600, 712)) + [
    713, 715, 716, 717, 718, 719, 720, 721, 722, 724, 726, 727, 729,
    730, 731, 733, 735, 738, 741, 742, 746, 749, 752, 753, 757, 764,
]
HOLDOUT = list(range(900000, 900060))


def parse(line):
    status, stage, count, parameters, values, detail = line.split('\t', 5)
    volumes = list(map(float, values.split()))
    if len(volumes) != int(count) or not all(math.isfinite(v) and v > 0 for v in volumes):
        raise ValueError('volumi non validi')
    return dict(status=status, first_stop=stage, completed=int(count), parameters=parameters,
                volumes=volumes, detail=detail)


def run(job):
    exe, suite, seed, timeout = job
    row = dict(seed=seed, family=FAMILIES[seed % 6], suite=suite)
    try:
        p = subprocess.run([exe, str(seed), str(int(suite != 'original'))], capture_output=True,
                           text=True, timeout=timeout, encoding='utf-8', errors='replace')
        a, b = map(parse, p.stdout.splitlines())
        row.update(base=a, reread=b)
        if p.returncode not in (0, 2) or a['status'] != ('ok' if not p.returncode else 'rifiuto'):
            return dict(row, status='error', detail=p.stderr)
        return dict(row, status=a['status'])
    except subprocess.TimeoutExpired:
        return dict(row, status='timeout')
    except ValueError as exc:
        return dict(row, status='error', detail=str(exc))


def equal(a, b):
    for field in ('seed', 'family', 'suite', 'status'):
        if a[field] != b[field]:
            return False
    for pose in ('base', 'reread'):
        x, y = a[pose], b[pose]
        if any(x[k] != y[k] for k in ('status', 'first_stop', 'completed')):
            return False
        if not all(math.isclose(i, j, rel_tol=1e-7) for i, j in zip(x['volumes'], y['volumes'], strict=True)):
            return False
    return True


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('runner', type=Path, nargs='?')
    parser.add_argument('--compare', type=Path, nargs='+')
    parser.add_argument('--output', type=Path)
    parser.add_argument('--jobs', type=int, default=2)
    parser.add_argument('--timeout', type=float, default=120)
    parser.add_argument('--suite', choices=('all', 'original', 'holdout', 'smoke'), default='all')
    args = parser.parse_args()
    if args.compare:
        if len(args.compare) < 2:
            parser.error('servono almeno due registri')
        expected = [(s, i) for s, group in [('original', ORIGINAL), ('holdout', HOLDOUT)] for i in group]
        reference = None
        for path in args.compare:
            rows = [json.loads(line) for line in path.read_text(encoding='utf-8').splitlines()]
            if [(r['suite'], r['seed']) for r in rows] != expected:
                sys.exit(f'{path} incompleto o in ordine errato')
            for x, y in zip(reference or rows, rows):
                if y['status'] not in ('ok', 'rifiuto') or not equal(x, y):
                    sys.exit(f"{path} differenza al seme {x['seed']}")
            reference = reference or rows
        print(len(expected), 'pezzi concordi in due pose')
        return
    if not args.runner or args.jobs < 1:
        parser.error('indicare eseguibile e numero positivo di processi')
    groups = {'original': ORIGINAL, 'holdout': HOLDOUT, 'smoke': list(range(600, 606))}
    jobs = [(args.runner.resolve(), s, i, args.timeout)
            for s in (('original', 'holdout') if args.suite == 'all' else (args.suite,)) for i in groups[s]]
    counts = collections.Counter()
    failed = False
    with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
        out = args.output.open('w', encoding='utf-8') if args.output else sys.stdout
        try:
            for row in pool.map(run, jobs):
                print(json.dumps(row), file=out, flush=True)
                counts[row['suite'], row['status']] += 1
                if row['status'] != 'ok' and (row['suite'] != 'holdout' or row['status'] != 'rifiuto'):
                    failed = True
        finally:
            if args.output:
                out.close()
    print(counts, file=sys.stderr)
    return int(failed)


if __name__ == '__main__':
    sys.exit(main())
