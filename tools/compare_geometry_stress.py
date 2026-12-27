#!/usr/bin/env python3
"""Confronto fra campagne complete della stessa matrice, per stadio e per posa."""
import argparse
import json
from pathlib import Path
from run_geometry_stress import ORDERS, POSES, case, difference, rounded_volume_error


def campaign(path, profiles, seed, first_profile=0):
    ids = range(first_profile * len(ORDERS), (first_profile + profiles) * len(ORDERS))
    data = {}
    with path.open(encoding='utf-8') as stream:
        for line in stream:
            row = json.loads(line)
            i = row['id']
            if i in data or i not in ids:
                raise ValueError(f'{path}, ID duplicato o fuori matrice {i}')
            if set(row.get('extra_poses', {})) != set(POSES[1:]):
                raise ValueError(f'{path}, pose incomplete per ID {i}')
            for pose in (row, row['rotated'], *row['extra_poses'].values()):
                if not row['reread'] or any(pose[k] != v for k, v in case(i, seed).items()):
                    raise ValueError(f'{path}, parametri o modalità diversi per ID {i}')
                if pose['status'] not in ('ok', 'rejected'):
                    raise ValueError(f"{path}, ID {i}, esito {pose['status']}")
                error = rounded_volume_error(pose, pose['completed'])
                if error:
                    raise ValueError(f'{path}, ID {i}, {error}')
            data[i] = row
    if len(data) != len(ids):
        raise ValueError(f'{path}, campagna incompleta')
    return data


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('reference', type=Path)
    parser.add_argument('candidates', nargs='+', type=Path)
    parser.add_argument('--profiles', type=int, default=90)
    parser.add_argument('--first-profile', type=int, default=0, help='primo profilo della matrice, come nel generatore')
    parser.add_argument('--seed', type=int, default=26)
    args = parser.parse_args()
    if args.profiles < 1:
        parser.error('numero di profili non positivo')
    if args.first_profile < 0:
        parser.error('indice del primo profilo negativo')
    base = campaign(args.reference, args.profiles, args.seed, args.first_profile)
    failures = 0
    for path in args.candidates:
        rows = campaign(path, args.profiles, args.seed, args.first_profile)
        for i, a in base.items():
            b = rows[i]
            for label, x, y in (('base', a, b), ('standard', a['rotated'], b['rotated']),
                                *((k, a['extra_poses'][k], b['extra_poses'][k]) for k in POSES[1:])):
                delta = difference(x, y)
                if delta:
                    print(path, i, a['seq'], label, delta, x['stage'], y['stage'])
                    failures += 1
    print(len(base), 'catene per piattaforma,', failures, 'differenze fra pose corrispondenti')
    return int(bool(failures))


if __name__ == '__main__':
    raise SystemExit(main())
