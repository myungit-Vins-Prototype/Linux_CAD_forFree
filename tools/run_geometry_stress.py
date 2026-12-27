#!/usr/bin/env python3
"""Campagna B-rep ripetibile. Un solo caso per processo, nessun documento CAD."""
import argparse
from decimal import Decimal, localcontext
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


def collapse_angle(wall):
    # Le libm possono arrotondare atan su due double diversi. Generiamo
    # gli stessi ingressi anche su macOS. Per 0 < x <= 1/12 il resto
    # della serie alternata è minore di (1/12)^35 / 35.
    with localcontext() as ctx:
        ctx.prec = 48
        x = Decimal.from_float(wall / 24)
        angle = sum((-1)**i * x**(2*i+1) / (2*i+1) for i in range(17))
    return math.degrees(float(angle))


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
        angle = collapse_angle(wall) * rng.choice([0.99, 1.01, -1, 2])
    return dict(id=index, seq=ORDERS[order], seed=seed, scale=scale,
                angle=angle, radius=radius*scale, wall=wall*scale)


POSES = ('standard', 'far', 'x45', 'x90')


def rounded_volume_error(row, completed):
    """Integrale indipendente per sezioni prima e dopo la booleana."""
    seq = row['seq'][:3]
    before_draft = seq in ('RID', 'IRD', 'RUD', 'URD')
    if len(completed) < 3 or (not before_draft and seq not in ('RDS', 'RSD', 'SRD')):
        return ''
    s, r, w = row['scale'], row['radius'], row['wall']
    x, y, h = 30*s, 22*s, 12*s
    angle = math.radians(row['angle'])
    rate = math.tan(angle)

    def integral(a, b, radius, lo, slope):
        def area(z):
            rho = 0. if radius is None else max(0., radius - z*slope)
            return (a - 2*z*slope)*(b - 2*z*slope) - (1 - math.pi/4)*rho**2

        # A tratti l'area è quadratica. Simpson è esatto separando l'apice.
        cuts = [lo, h]
        if radius is not None and slope and lo < radius/slope < h:
            cuts.insert(1, radius/slope)
        return sum((v-u)*(area(u) + 4*area((u+v)/2) + area(v))/6 for u, v in zip(cuts, cuts[1:]))

    # L'intersezione taglia a x=24s prima dello sformo. L'unione
    # aggiunge un risalto sotto la base, anch'esso sformato.
    if 'I' in seq:
        x = 24*s
    expected = integral(x, y, r, 0., rate)
    if before_draft:
        def boss(inset, top):
            # Tronco di cono fra top-2s e top. Nella cavità entrambe
            # le quote salgono di w e il raggio arretra di w/cos(a).
            if 'U' not in seq:
                return 0.
            upper = 2*s - inset - top*rate
            lower = upper + 2*s*rate
            return math.pi*(2*s)/3 * (upper**2 + upper*lower + lower**2)

        expected += boss(0., 0.)
        actual = float(completed[2].split()[2])
        if not math.isclose(actual, expected, rel_tol=1e-8):
            return f'{seq} volume {actual:.17g}, integrale delle sezioni {expected:.17g}'
        if len(completed) < 4:
            return ''
        if 'U' in seq and 2*s - w/math.cos(angle) - w*rate <= 0.:
            return 'cavità del risalto chiusa, verificare il cambio di topologia'
        expected -= boss(w/math.cos(angle), w)
    if before_draft or seq == 'RDS':
        inset = w/math.cos(angle)
        expected -= integral(x-2*inset, y-2*inset, r-inset, w, rate)
    else:
        if w <= 2*h*rate:
            return 'spessore invertito alla bocca della cavità'
        # Se il raccordo si è già esaurito durante S, il fianco interno
        # è vivo. In SRD il raggio è applicato al solo spigolo esterno.
        inside = r-w if seq == 'RSD' and r > w else None
        expected -= integral(x-2*w, y-2*w, inside, w, -rate)
    if before_draft:
        seq = row['seq']
    actual = float(completed[len(seq)-1].split()[2])
    if not math.isclose(actual, expected, rel_tol=1e-8):
        return f'{seq} volume {actual:.17g}, integrale delle sezioni {expected:.17g}'
    return ''


def execute(runner, row, timeout, placement=None, reread=False):
    row = row.copy()
    cmd = [str(runner)] + [str(row[k]) for k in ('seq', 'scale', 'angle', 'radius', 'wall')]
    if placement:
        cmd.extend(['--rotated-reread' if reread else '--rotated', placement])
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
    record = dict(row, status=status, stage=stages[-1] if stages else '-', detail=detail,
                  completed=completed, seconds=round(time.monotonic()-start, 5), command=cmd)
    if status in ('ok', 'rejected'):
        try:
            if (''.join(stages) != row['seq'][:len(completed) + int(status == 'rejected')]
                    or (status == 'rejected' and not detail.startswith('rejected '))):
                raise ValueError('risposta incompleta')
            record['metrics'] = parse_metrics(lines)
            validate_stage_data(record)
        except (ValueError, OverflowError) as error:
            record.update(status='error', detail=str(error))
    return record


def parse_metrics(lines):
    metrics = []
    for line in lines:
        if line.startswith('metrics '):
            _, op, area, x, y, z, vertices, edges, shells = line.split()
            metrics.append(dict(op=op, area=float(area), centroid=list(map(float, (x, y, z))),
                                vertices=int(vertices), edges=int(edges), shells=int(shells)))
    return metrics


def validate_stage_data(row):
    seq, done = row['seq'], row['completed']
    success = row['status'] == 'ok'
    if not success and row['status'] != 'rejected':
        raise ValueError(f"esito {row['status']}")
    if not isinstance(done, list) or (len(done) != len(seq) if success else len(done) >= len(seq)):
        raise ValueError('numero di stadi incoerente')
    if row['stage'] != (seq[-1] if success else seq[len(done)]):
        raise ValueError('stadio finale incoerente')
    if 'metrics' in row and (not isinstance(row['metrics'], list) or len(row['metrics']) != len(done)):
        raise ValueError('misure incomplete')
    for i, line in enumerate(done):
        if not isinstance(line, str):
            raise ValueError('stadio illeggibile')
        tag, op, volume, faces = line.split()
        if (tag != 'ok' or op != seq[i] or not 0 < float(volume) < math.inf or int(faces) <= 0):
            raise ValueError(f'dati non validi allo stadio {i+1}')
        if 'metrics' in row:
            m = row['metrics'][i]
            if (m['op'] != op or not 0 < m['area'] < math.inf or len(m['centroid']) != 3
                    or not all(math.isfinite(x) for x in m['centroid'])
                    or any(type(m[k]) is not int or m[k] <= 0 for k in ('vertices', 'edges', 'shells'))):
                raise ValueError(f'misure non valide dopo {op}')
    error = rounded_volume_error(row, done)
    if error:
        raise ValueError(error)


def difference(original, rotated, *, baseline=False):
    # Un nuovo successo può prolungare una catena, ma ne deve conservare il prefisso.
    if not baseline and (original['status'], original['stage']) != (rotated['status'], rotated['stage']):
        return 'esito o stadio'
    left, right = original['completed'], rotated['completed']
    if len(left) > len(right) or (not baseline and len(left) != len(right)):
        return f'stadi completati {len(left)} → {len(right)}'
    if ('metrics' in original) != ('metrics' in rotated) and not (baseline and 'metrics' not in original):
        return 'formato delle misure diverso'
    for i, (a, b) in enumerate(zip(left, right)):
        _, op, volume, faces = a.split()
        _, op2, volume2, faces2 = b.split()
        if op != op2 or faces != faces2 or not math.isclose(float(volume), float(volume2), rel_tol=1e-6):
            return f'volume o facce dopo {op}: {volume}/{faces} → {volume2}/{faces2}'
        if 'metrics' in original:
            x, y = original['metrics'][i], rotated['metrics'][i]
            for k in ('vertices', 'edges', 'shells'):
                if x[k] != y[k]:
                    return f"{k} dopo {op}: {x[k]} → {y[k]}"
            if not math.isclose(x['area'], y['area'], rel_tol=1e-6):
                return f"area dopo {op}: {x['area']} → {y['area']}"
            delta = math.dist(x['centroid'], y['centroid'])
            if delta > 1e-7:  # kLinearResolution, in mm
                return f'baricentro dopo {op}: scarto {delta:.17g} mm'
    return ''


def placements(row):
    yield 'base', row
    if 'rotated' in row:
        yield 'standard', row['rotated']
        for k in POSES[1:]:
            yield k, row['extra_poses'][k]


def validate_record(row, expected, compare_pose, reread):
    if (('rotated' in row) != compare_pose or row.get('reread', False) is not reread
            or set(row.get('extra_poses', {})) != (set(POSES[1:]) if compare_pose else set())):
        raise ValueError('pose incomplete o modalità diversa')
    for label, pose in placements(row):
        if any(pose[k] != v for k, v in expected.items()):
            raise ValueError(f'{label}, parametri diversi')
        validate_stage_data(pose)
        if label != 'base':
            mismatch = difference(row, pose)
            if mismatch:
                raise ValueError(f'{label}, {mismatch}')


def compare_pose(runner, row, timeout, reread=False):
    original = execute(runner, row, timeout)
    poses = {name: execute(runner, row, timeout, name, reread) for name in POSES}
    result = dict(original, rotated=poses.pop('standard'), extra_poses=poses, reread=reread)
    failures = []
    for name, rotated in [('standard', result['rotated']), *poses.items()]:
        if rotated['status'] not in ('ok', 'rejected'):
            failures.append(name + ' ' + rotated['status'] + ' ' + rotated['detail'])
            if result['status'] in ('ok', 'rejected'):
                result['status'] = rotated['status']
        elif original['status'] in ('ok', 'rejected'):
            mismatch = difference(original, rotated)
            if mismatch:
                failures.append(name + ' ' + mismatch)
    result['pose_difference'] = ', '.join(failures)
    if failures and original['status'] in ('ok', 'rejected'):
        if result['status'] in ('ok', 'rejected'):
            result['status'] = 'pose'
        result['detail'] = result['pose_difference']
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('runner', type=Path)
    parser.add_argument('--output', type=Path, help='nuovo file JSON Lines, uno per esecuzione')
    parser.add_argument('--jobs', type=int, default=2)
    parser.add_argument('--seed', type=int, default=26)
    parser.add_argument('--first-profile', type=int, default=0, help='primo profilo della matrice, da 6 per quelli casuali')
    parser.add_argument('--timeout', type=float, default=20)
    parser.add_argument('--compare-pose', action='store_true',
                        help='ripeti con pezzo e utensili ruotati e confronta esiti, misure e topologia')
    parser.add_argument('--reread', action='store_true',
                        help='con --compare-pose rilegge il B-rep del pezzo ruotato e degli utensili prima di lavorarli')
    parser.add_argument('--baseline', type=Path, help='JSONL precedente, stessi ID e parametri. Controlla ogni stadio già riuscito')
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
    if args.first_profile < 0 or (args.first_profile and (args.smoke or args.case is not None)):
        parser.error("--first-profile richiede una matrice e un indice non negativo")
    ids = range(args.first_profile * len(ORDERS), (args.first_profile + args.profiles) * len(ORDERS))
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
            try:
                validate_record(baseline[i], case(i, args.seed), args.compare_pose, args.reread)
            except (KeyError, TypeError, ValueError, OverflowError) as error:
                parser.error(f'riferimento non valido per ID {i}: {error}')
        legacy = sum('metrics' not in baseline[i] for i in ids)
        if legacy:
            print(f'Riferimento storico per {legacy} ID: confronto limitato a stadi, volumi e facce')
    lost = regressions = 0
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
                    old = baseline[record['id']]
                    record['previous_status'] = old['status']
                    if old['status'] == 'ok' and status != 'ok':
                        lost += 1
                    if status in ('ok', 'rejected'):
                        changes = []
                        for (label, before), (_, after) in zip(placements(old), placements(record)):
                            delta = difference(before, after, baseline=True)
                            if delta:
                                changes.append(label + ' ' + delta)
                        if changes:
                            regressions += 1
                            record['baseline_difference'] = ', '.join(changes)
                            print("regressione", record['id'], record['baseline_difference'], record['command'], flush=True)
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
        print('Catene con stadi persi o modificati:', regressions)
    return int(regressions > 0 or lost > 0 or any(key != 'ok' and (key != 'rejected' or args.smoke) for key in counts)
               or not counts['ok'])


if __name__ == '__main__':
    sys.exit(main())
