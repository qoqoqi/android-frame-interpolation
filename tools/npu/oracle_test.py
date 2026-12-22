"""Small exact checks for the oracle objective, independent of Vulkan."""
import unittest

import numpy as np

from oracle import block_sum, choose


class OracleObjective(unittest.TestCase):
    def test_integer_totals(self):
        image = np.random.default_rng(1).integers(0, 766, (48, 72), dtype=np.uint16)
        for size in (6, 12, 24):
            expected = image.reshape(48 // size, size, 72 // size, size).sum(axis=(1, 3))
            np.testing.assert_array_equal(block_sum(image, size), expected)

    def test_one_choice_per_cell(self):
        # Each pixel has a perfect candidate. A single choice for both halves
        # cannot achieve that bound. Resolve ties in favor of the engine.
        errors = np.zeros((3, 12, 24), dtype=np.uint16)
        errors[0, :, :12] = 2
        errors[1, :, :6] = 8
        errors[2, :, 6:12] = 2
        costs = np.stack([block_sum(e, 12) for e in errors])
        self.assertEqual(errors.min(axis=0).sum(), 0)
        self.assertEqual(costs.min(axis=0).sum(), 144)
        np.testing.assert_array_equal(choose(costs, (0, 2)), [[2, 0]])
        np.testing.assert_array_equal(choose(costs, (0, 1)), [[0, 0]])

    def test_full_tile_not_region(self):
        errors = np.zeros((2, 12, 12), dtype=np.uint16)
        errors[0, 0, 0] = 10
        errors[1] = 1
        costs = np.stack([block_sum(e, 12) for e in errors])
        # The marked pixel must still get the engine's error, not its own optimum.
        selected = choose(costs, (0, 1))
        self.assertEqual(errors[selected[0, 0], 0, 0], 10)


if __name__ == '__main__':
    unittest.main()
