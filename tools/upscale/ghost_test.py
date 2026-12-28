import csv
import unittest
from pathlib import Path

import numpy as np
from ghost_data import EXTRA, TEST, TRAIN, features
from ghost_report import mix, protect

HERE = Path(__file__).parent


class GhostTest(unittest.TestCase):
    def test_split(self):
        self.assertEqual(len(set(TRAIN + TEST + EXTRA)), 13)

    def test_features(self):
        candidates = np.zeros((6, 12, 12, 3), "u1")
        candidates[5] = 255
        grid = features(candidates)
        self.assertEqual(grid.shape, (90, 160, 16))
        self.assertTrue((grid[:, :, 11] == 255).all())
        self.assertFalse(grid[:, :, 10].any())

    def test_cut_and_tie(self):
        images = np.zeros((6, 1080, 1920, 3), "u1")
        images[2] = 255
        scores = np.zeros((90, 160, 6), "u1")
        scores[:, :, 2] = 200
        self.assertTrue(np.array_equal(mix(images, scores), images[0]))
        images[0] = 64
        scores.fill(128)
        self.assertTrue(np.array_equal(mix(images, scores), images[0]))

    def test_agreeing_warps(self):
        images = np.zeros((6, 32, 32, 3), "u1")
        images[2] = 255
        images[0] = 80
        np.testing.assert_array_equal(protect(images, images[2]), images[0])

    def test_device_results(self):
        for prefix, keys in [("ghost", TEST), ("extra", EXTRA)]:
            with (HERE / f"{prefix}_scores.csv").open() as f:
                rows = list(csv.DictReader(f))
            self.assertEqual(
                [r["source"] for r in rows], [k for k in keys for _ in range(24)]
            )
            for row in rows:
                self.assertLessEqual(int(row["max_delta"]), 4)
                for variant in ("base", "htp", "safe"):
                    self.assertLessEqual(
                        int(row[variant + "_lost"]), int(row["moving_pixels"])
                    )
                    self.assertLessEqual(
                        int(row[variant + "_false"]), int(row["flat_pixels"])
                    )
            with (HERE / f"{prefix}_timing.csv").open() as f:
                times = list(csv.DictReader(f))
            self.assertEqual(
                [(int(r["pass"]), int(r["frame"])) for r in times],
                [(i, j) for i in range(3) for j in range(96)],
            )
            self.assertTrue(all(float(r["ms"]) > 0 for r in times))
