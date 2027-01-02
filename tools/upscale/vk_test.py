import csv
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

from vk_report import ROOT, parse


class VulkanSR4(unittest.TestCase):
    def test_incomplete_capture_and_missing_reference(self):
        with TemporaryDirectory() as work:
            path = Path(work)/'both1.log'
            path.write_text('MIRROR 1920x1080 426x240 119 230\n')
            with self.assertRaises(ValueError):
                list(parse(path, 'both', 1))
            path.write_text(''.join(f'{i},1,2,3,6\n' for i in range(120)) +
                            'MIRROR 1920x1080 426x240 120 230\n')
            with self.assertRaises(ValueError):
                list(parse(path, 'both', 1))

    def test_measured_parity_and_coverage(self):
        with (ROOT/'sr4_vk.csv').open() as f:
            rows = list(csv.DictReader(f))
        expected = {(mode, run, i) for mode, runs, frames in
                    [('both', 5, 120), ('only', 5, 120), ('pair', 5, 24), ('clip', 1, 24)]
                    for run in range(1, runs+1) for i in range(frames)}
        self.assertEqual(len(rows), len(expected))
        for row in rows:
            expected.remove((row['mode'], int(row['run']), int(row['frame'])))
            for prefix in ['vk', 'cpu']:
                if row['mode'] == 'only' and prefix == 'cpu':
                    self.assertFalse(row['cpu_total'])
                    continue
                parts = [float(row[prefix+'_'+k]) for k in ('prepare', 'execute', 'restore')]
                self.assertGreater(min(parts), 0)
                self.assertAlmostEqual(sum(parts), float(row[prefix+'_total']), delta=.000003)
            if row['mode'] != 'only':
                self.assertLessEqual(int(row['max_abs']), 1)
                self.assertLess(int(row['sum_abs'])/(1704*960*3), .001)

    def test_held_out_quality(self):
        def scores(name):
            with (ROOT/name).open() as f:
                return {(r['clip'], r['index'], r['height']): r for r in csv.DictReader(f)
                        if r['method'] == 'htp'}
        old, new = scores('sr4_scores.csv'), scores('sr4_vk_scores.csv')
        self.assertEqual(len(new), 48)
        self.assertEqual(old.keys(), new.keys())
        for key, record in new.items():
            for metric in ('mae', 'edge_mae', 'psnr'):
                self.assertAlmostEqual(float(old[key][metric]), float(record[metric]), delta=.001)


if __name__ == '__main__':
    unittest.main()
