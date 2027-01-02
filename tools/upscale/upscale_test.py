import unittest

import cv2
import numpy as np
import torch

from replay import TRAIN, TEST, compare, reduce_area


class UpscaleTest(unittest.TestCase):
    def test_split(self):
        self.assertEqual(len(set(TRAIN + TEST)), 8)

    def test_area_matches_opencv(self):
        x = np.random.default_rng(1).random((48, 48), dtype=np.float32)
        for scale, n in ((2, 24), (3, 32)):
            expected = cv2.resize(x, (n, n), interpolation=cv2.INTER_AREA)
            actual = reduce_area(torch.from_numpy(x)[None, None], scale)
            np.testing.assert_allclose(actual.numpy()[0, 0], expected, atol=1e-6)

    @unittest.skipUnless(torch.cuda.is_available(), 'requires CUDA')
    def test_zero_residual_matches_cubic(self):
        for h in (540, 720):
            low = np.random.default_rng(1).integers(256, size=(h, h*16//9, 3), dtype=np.uint8)
            outputs = dict(compare(low, lambda x: x.new_zeros((1, 1, 1080, 1920))))
            np.testing.assert_array_equal(outputs['cubic'], outputs['cnn'])


if __name__ == '__main__':
    unittest.main()
