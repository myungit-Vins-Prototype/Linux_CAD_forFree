"""Regressioni del confronto JSONL delle catene B-rep."""
from copy import deepcopy
import math
from pathlib import Path
import sys
import unittest

from run_geometry_stress import POSES, case, compare_pose, difference, validate_record, validate_stage_data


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
