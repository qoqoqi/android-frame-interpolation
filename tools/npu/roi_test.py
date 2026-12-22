"""Synthetic checks for ROI evaluation, no Vulkan device needed."""
import unittest

import numpy as np

from roi_eval import measure, ranked, scores


class RoiTest(unittest.TestCase):
    def test_center_ties_and_direction(self):
        a = np.zeros((10, 10, 4), np.uint8)
        b = a.copy()
        b[0, 0, :3] = 255
        maps = scores(a, b)
        self.assertEqual(ranked(maps['change'], maps['center'])[0], 0)
        self.assertEqual(ranked(maps['edge'], maps['center'])[0], 0)
        self.assertEqual(set(ranked(maps['center'], maps['center'])[:4]), {44, 45, 54, 55})

    def test_exact_budget_and_signed_regression(self):
        a = np.zeros((1080, 1920, 4), np.uint8)
        b = np.full_like(a, 20)
        engine = np.full_like(a, 10)
        row = measure(a, b, [engine, a, a, b], a)
        self.assertEqual(row['engine'], 1080 * 1920 * 3 * 10)
        self.assertEqual(row['dense_gain'], -row['engine'])
        for pct in (10, 20, 40):
            target = row['engine'] * pct // 100
            for name in ('center', 'change', 'edge'):
                self.assertEqual(row[f'{name}_{pct}_gain'], target)
                self.assertEqual(row[f'{name}_{pct}_dense'], -target)

    def test_no_improvement_when_engine_is_correct(self):
        a = np.zeros((1080, 1920, 4), np.uint8)
        b = np.full_like(a, 200)
        row = measure(a, b, [a, b, b, a], a)
        self.assertTrue(all(value == 0 for value in row.values()))


if __name__ == '__main__':
    unittest.main()
