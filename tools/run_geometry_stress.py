#!/usr/bin/env python3
"""Campagna B-rep ripetibile. Un solo caso per processo, nessun documento CAD."""
import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from itertools import permutations
import json
import math
from pathlib import Path
import random
import subprocess
import sys
import time

# scala, angolo in gradi, raggio e parete prima della scala
PROFILES = [(1, 1, 2, 1), (1, 4, 2, 1), (1, -3, 1, 1),
            (0.1, 2, 1.5, 1.5), (10, -1, 0.6, 1), (1, 6, 3, 2)]
ORDERS = [''.join(p) for op in 'BUI' for p in permutations('DRS' + op)]


def case(index, seed):
    profile, order = divmod(index, len(ORDERS))
    if profile < len(PROFILES):
        scale, angle, radius, wall = PROFILES[profile]
    else:
        rng = random.Random(f'{seed}/{profile}')
        scale = rng.choice([0.1, 1, 10])
        wall = round(rng.uniform(0.5, 2), 5)
        radius = round(wall * rng.choice([0.8, 1, 1.2, 2]), 5)
        # Vicino all'incontro delle pareti del prisma di altezza 12.
        angle = math.degrees(math.atan(wall / 24)) * rng.choice([0.99, 1.01, -1, 2])
    return dict(id=index, seq=ORDERS[order], seed=seed, scale=scale,
                angle=angle, radius=radius*scale, wall=wall*scale)


def execute(runner, row, timeout, rotated=False, reread=False):
    cmd = [str(runner)] + [str(row[k]) for k in ('seq', 'scale', 'angle', 'radius', 'wall')]
    if rotated:
        cmd.append('--rotated-reread' if reread else '--rotated')
    start = time.monotonic()
    try:
        p = subprocess.run(cmd, capture_output=True, timeout=timeout)
        stdout, stderr = p.stdout, p.stderr
        status = {0: 'ok', 1: 'error', 2: 'rejected'}.get(p.returncode, 'crash')
        row['exit_code'] = p.returncode
    except subprocess.TimeoutExpired as exc:
        stdout, stderr, status = exc.stdout or b'', exc.stderr or b'', 'timeout'
    lines = stdout.decode('utf-8', 'replace').splitlines()
    stages = [line.split()[1] for line in lines if line.startswith('stage ') and len(line.split()) == 2]
    completed = [line for line in lines if line.startswith('ok ')]
    detail = stderr.decode('utf-8', 'replace').strip()
    if status == 'ok' and (''.join(stages) != row['seq'] or len(completed) != len(stages)):
        status, detail = 'error', 'risposta incompleta'
    if status == 'rejected' and not detail.startswith('rejected '):
        status = 'error'
    return dict(row, status=status, stage=stages[-1] if stages else '-', detail=detail,
                completed=completed, seconds=round(time.monotonic()-start, 5), command=cmd)


def difference(original, rotated):
    if original['status'] != rotated['status'] or original['stage'] != rotated['stage']:
        mismatch = 'esito o stadio'
    elif len(original['completed']) != len(rotated['completed']):
        mismatch = 'numero di lavorazioni completate'
    else:
        mismatch = ''
        for left, right in zip(original['completed'], rotated['completed']):
            _, op, volume, faces = left.split()
            _, op2, volume2, faces2 = right.split()
            if op != op2 or faces != faces2 or not math.isclose(float(volume), float(volume2), rel_tol=1e-6):
                mismatch = 'volume o facce dopo ' + op
                break
    return mismatch


def compare_pose(runner, row, timeout, reread=False):
    original = execute(runner, row, timeout)
    rotated = execute(runner, row, timeout, rotated=True, reread=reread)
    mismatch = difference(original, rotated)
    result = dict(original, rotated=rotated, reread=reread, pose_difference=mismatch)
    if original['status'] in ('ok', 'rejected'):
        if rotated['status'] not in ('ok', 'rejected'):
            result.update(status=rotated['status'], detail='posa ruotata, ' + rotated['detail'])
        elif mismatch:
            result.update(status='pose', detail=mismatch)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('runner', type=Path)
    parser.add_argument('--output', type=Path, help='nuovo file JSON Lines, uno per esecuzione')
    parser.add_argument('--jobs', type=int, default=2)
    parser.add_argument('--seed', type=int, default=26)
    parser.add_argument('--timeout', type=float, default=20)
    parser.add_argument('--compare-pose', action='store_true',
                        help='ripeti con pezzo e utensili ruotati e confronta esiti, volumi e facce')
    parser.add_argument('--reread', action='store_true',
                        help='con --compare-pose rilegge il B-rep del pezzo ruotato e degli utensili prima di lavorarli')
    parser.add_argument('--baseline', type=Path, help='JSONL precedente, stessi ID e parametri. Segnala catene riuscite perse')
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument('--case', type=int, help='riproduci un singolo ID')
    modes.add_argument('--profiles', type=int, default=len(PROFILES), help='72 sequenze per profilo')
    modes.add_argument('--smoke', action='store_true', help='sequenze nominali obbligatorie')
    args = parser.parse_args()
    if args.reread and not args.compare_pose:
        parser.error('--reread richiede --compare-pose')
    if not (args.jobs > 0 and args.profiles > 0 and 0 < args.timeout < math.inf and
            (args.case is None or args.case >= 0)):
        parser.error('indici da zero, quantità e tempo positivi')
    runner = args.runner.resolve(strict=True)
    ids = range(args.profiles * len(ORDERS))
    if args.case is not None:
        ids = [args.case]
    if args.smoke:
        ids = [ORDERS.index(seq) for seq in ('DRSB', 'RDSB', 'SDRB', 'BRDS', 'DRSU', 'DRSI', 'BDRS', 'UDRS')]
    baseline = {}
    if args.baseline:
        with args.baseline.open(encoding='utf-8') as stream:
            for line in stream:
                row = json.loads(line)
                if row['id'] in baseline:
                    parser.error('ID duplicato nel riferimento')
                baseline[row['id']] = row
        for i in ids:
            if i not in baseline or ('rotated' in baseline[i]) != args.compare_pose or baseline[i].get('reread', False) != args.reread or any(baseline[i].get(k) != v for k, v in case(i, args.seed).items()):
                parser.error(f'riferimento assente o parametri diversi per ID {i}')
    lost = 0
    counts = Counter()
    output = args.output.open('x', encoding='utf-8') if args.output else None
    try:
        with ThreadPoolExecutor(max_workers=args.jobs) as pool:
            def test(i):
                row = case(i, args.seed)
                if args.compare_pose:
                    return compare_pose(runner, row, args.timeout, args.reread)
                return execute(runner, row, args.timeout)
            for record in pool.map(test, ids):
                status = record['status']
                counts[status] += 1
                if baseline:
                    old = baseline[record['id']]['status']
                    record['previous_status'] = old
                    if old == 'ok' and status != 'ok':
                        lost += 1
                        print("regressione", record['id'], record['command'], flush=True)
                if output:
                    print(json.dumps(record, ensure_ascii=False), file=output, flush=True)
                if not output or status not in ('ok', 'rejected') or (args.smoke and status != 'ok'):
                    print(record['id'], status, record['stage'], record['detail'], record['command'], flush=True)
    finally:
        if output:
            output.close()
    print(dict(counts))
    if baseline:
        print('Catene riuscite perse:', lost)
    return int(lost > 0 or any(key != 'ok' and (key != 'rejected' or args.smoke) for key in counts)
               or not counts['ok'])


if __name__ == '__main__':
    sys.exit(main())
