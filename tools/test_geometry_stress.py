"""Regressioni del confronto JSONL delle catene B-rep."""
from copy import deepcopy
import math
from pathlib import Path
import sys
import unittest

from run_geometry_stress import (POSES, boss_closure, case, compare_pose, difference, rounded_volume_error,
                                 validate_record, validate_stage_data, wall_interference)


RUNNER = Path(sys.argv.pop(1)).resolve() if __name__ == '__main__' and len(sys.argv) > 1 else None


def chain(n=4):
    row = case(432, 731)
    seq = row['seq']
    return dict(row, status='ok' if n == len(seq) else 'rejected', stage=seq[min(n, len(seq)-1)],
                completed=[f'ok {op} 7 6' for op in seq[:n]],
                metrics=[dict(op=op, area=28., centroid=[1., 2., 3.], vertices=8, edges=12, shells=1)
                         for op in seq[:n]])


class GeometryComparison(unittest.TestCase):
    @unittest.skipUnless(RUNNER, 'richiede forgekernel_stress')
    def test_cone_at_opening(self):
        for index, seed in ((466, 731), (476, 731), (3802, 26), (3812, 26)):
            for factor in (None, .9999, 1.0001):
                with self.subTest(index=index, factor=factor):
                    row = case(index, seed)
                    if factor:
                        # Apice appena sopra e appena sotto il piano di apertura.
                        row['angle'] = math.degrees(math.atan(row['radius']*factor/(12*row['scale'])))
                    record = compare_pose(RUNNER, row, 20, reread=True)
                    self.assertEqual(record['status'], 'ok', record['detail'])
                    m = record['metrics'][-1]
                    self.assertEqual((m['vertices'], m['edges']), (22, 31) if 'U' in row['seq'] else (18, 27))

    @unittest.skipUnless(RUNNER, 'richiede forgekernel_stress')
    def test_original_order(self):
        # Foro chiuso e le sette permutazioni con cavità e apice.
        for index in (442, 452, 1665, 1667, 1677, 1689, 1691, 1701, 1713):
            with self.subTest(index=index):
                record = compare_pose(RUNNER, case(index, 26), 20, reread=True)
                self.assertEqual(record['status'], 'ok', record['detail'])
                self.assertEqual(len(record['completed']), 4)

    @unittest.skipUnless(RUNNER, 'richiede forgekernel_stress')
    def test_boss_diagnostic(self):
        for index in (385, 394, 898, 1115):
            with self.subTest(index=index):
                row = case(index, 26)
                record = compare_pose(RUNNER, row, 20, reread=True)
                self.assertEqual(record['status'], 'rejected')
                self.assertIn('cavità del risalto', record['detail'])
                if index in (385, 394):
                    self.assertIn('da quota -2 a 0 mm', record['detail'])
                    continue
                a = math.radians(row['angle'])
                w, r = row['wall'], 2 * row['scale']
                # Svuota misura verso il risalto, Sformo lungo il tiro.
                height = (w / math.cos(a) - r if index == 898 else w - r) / math.tan(a)
                reported = float(record['detail'].split('quota ')[1].split()[0])
                self.assertAlmostEqual(height, reported, places=7)

    def test_boss_closure(self):
        for index, stage, expected in ((385, 'S', 'senza sezione'), (394, 'S', 'senza sezione'),
                                       (898, 'S', 'isolata'), (1115, 'D', 'isolata')):
            self.assertIn(expected, boss_closure(dict(case(index, 26), stage=stage)))
        for factor in (.9999, 1.0001):
            # A S già eseguito la bocca si chiude a t = (w-R)/w.
            row = dict(seq='RUSD', stage='D', scale=1., wall=1.9,
                       angle=math.degrees(math.atan(-factor*.1/1.9)))
            self.assertEqual(bool(boss_closure(row)), factor > 1.)
            # A D già eseguito il limite è w = R cos(a)/(1+sin(a)).
            a = math.radians(6.)
            row = dict(seq='RUDS', stage='S', scale=1., angle=6.,
                       wall=factor*2*math.cos(a)/(1+math.sin(a)))
            self.assertEqual(bool(boss_closure(row)), factor > 1.)

    def test_independent_volumes(self):
        # Controprove B-rep: operandi sformati separatamente, poi booleana.
        for index, volume in ((442, 7006551.4769601636), (1665, 3337840.0820126981),
                              (1667, 3756265.2881658198), (1689, 3379212.1271922817),
                              (1691, 3377689.6433164221), (1713, 2426658.679592506)):
            with self.subTest(index=index):
                row = case(index, 26)
                prefix = [''] * row['seq'].index('D')
                self.assertFalse(rounded_volume_error(row, prefix+[f'ok D {volume} 8']))
                self.assertTrue(rounded_volume_error(row, prefix+[f'ok D {volume*1.001} 8']))

        row = case(442, 26)
        stages = ['', '', 'ok D 7006551.4769601636 8', 'ok S 2073156.8597562774 15']
        self.assertFalse(rounded_volume_error(row, stages))
        stages[-1] = 'ok S 2073157.8597562774 15'
        self.assertTrue(rounded_volume_error(row, stages))

    def test_interference(self):
        row = dict(seq='SRDB', scale=1., angle=0., wall=1., radius=1.)
        self.assertFalse(wall_interference(row))
        row['angle'] = math.degrees(math.atan(1.01/24))
        self.assertIn('bocca', wall_interference(row))
        row['angle'] = 0.
        critical = 1/(1-1/math.sqrt(2))
        row['radius'] = critical*.9999
        self.assertFalse(wall_interference(row))
        row['radius'] = critical*1.0001
        self.assertIn('bisettrice', wall_interference(row))
        row['seq'] = 'RSDB'
        self.assertFalse(wall_interference(row))

    def test_changed_prefix(self):
        for n in (2, 4):
            for value in ('ok D 7.4 6', 'ok D 7 8'):
                changed = chain(n)
                changed['completed'][0] = value
                self.assertIn('dopo D', difference(chain(n), changed, baseline=True))
        self.assertFalse(difference(chain(2), chain(4), baseline=True))
        self.assertTrue(difference(chain(2), chain(1), baseline=True))
        self.assertTrue(difference(chain(2), chain(4)))

    def test_same_volume(self):
        for key, value in (('centroid', [1., 2., 3.000001]), ('area', 29.), ('edges', 13),
                           ('vertices', 9), ('shells', 2)):
            changed = chain()
            changed['metrics'][1][key] = value
            self.assertIn('dopo R', difference(chain(), changed, baseline=True))

    def test_legacy_only_as_reference(self):
        old = chain()
        del old['metrics']
        validate_stage_data(old)
        self.assertFalse(difference(old, chain(), baseline=True))
        self.assertTrue(difference(chain(), old, baseline=True))
        self.assertTrue(difference(old, chain()))

    def test_invalid_stages(self):
        for n in range(5):
            validate_stage_data(chain(n))
        for change in (dict(stage='D'), dict(status='ok'), dict(metrics=[]),
                       dict(completed=['ok R 7 6']), dict(completed=['ok D nan 6']),
                       dict(completed=['ok D 7 0'])):
            with self.assertRaises(ValueError):
                validate_stage_data(dict(chain(1), **change))
        invalid = chain()
        invalid['metrics'][-1]['centroid'][1] = math.inf
        with self.assertRaises(ValueError):
            validate_stage_data(invalid)

    def test_poses(self):
        row = dict(chain(), reread=True, rotated=chain(), extra_poses={k: chain() for k in POSES[1:]})
        validate_record(row, case(432, 731), True, True)
        for key in ('missing', 'angle', 'edges'):
            bad = deepcopy(row)
            far = bad['extra_poses']['far']
            if key == 'missing':
                del bad['extra_poses']['far']
            elif key == 'angle':
                far[key] += 1
            else:
                far['metrics'][0][key] += 1
            with self.assertRaises(ValueError):
                validate_record(bad, case(432, 731), True, True)


if __name__ == '__main__':
    unittest.main()
