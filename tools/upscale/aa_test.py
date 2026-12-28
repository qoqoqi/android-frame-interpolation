import csv
import unittest
from pathlib import Path

import numpy as np

from aa_verify import read_layers, reference

HERE = Path(__file__).parent


class AATest(unittest.TestCase):
    def test_phase_order_and_saturation(self):
        # Force distinct corrections in each 2x2 phase independent of input.
        layers = read_layers(HERE/'aa.bin')
        weights, bias, _ = layers[-1]
        layers[-1] = (weights*0, np.array([-256, -8, 12, 254], dtype=bias.dtype), .5)
        src = np.full((20, 852, 3), 130, dtype=np.uint8)
        result = reference(src, layers)
        np.testing.assert_array_equal(result[6:8,6:8,0], [[2,126],[136,255]])
        np.testing.assert_array_equal(result[:, -6:], src[:, -6:])
        np.testing.assert_array_equal(result[:6], src[:6])

    def test_matching(self):
        with (HERE/'aa_quality.csv').open() as f:
            rows = list(csv.DictReader(f))
        self.assertEqual(len(rows), 82)
        for base, aa in zip(rows[::2], rows[1::2]):
            for field in ['ref','two','distance']:
                self.assertEqual(aa[field], base[field])
            self.assertEqual((base['method'], aa['method']), ('2x','aa'))
            self.assertGreater(float(aa['delta']), 0)

    def test_runs(self):
        with (HERE/'aa_power.csv').open() as f:
            samples = list(csv.DictReader(f))
        with (HERE/'aa_runs.csv').open() as f:
            runs = list(csv.DictReader(f))
        self.assertEqual(len(runs), 8)
        for r in runs:
            tag = r['tag']
            power = [int(p['usb_uA'])*int(p['usb_uV'])/1e12 for p in samples if p['tag']==tag]
            self.assertEqual(len(power), 48)
            self.assertAlmostEqual(float(r['usb_W']), sum(power)/48, delta=.0001)
            self.assertAlmostEqual(float(r['present_fps']),
                                   (int(r['presents'])-1)/float(r['span_s']), delta=.002)
            self.assertEqual(r['surface'], '960x1706' if tag.startswith('c') else '480x852')
            if tag[0] in 'ef':
                self.assertGreater(float(r['htp_p50_ms']), 0)
                self.assertGreater(float(r['pipeline_p50_ms']), float(r['htp_p50_ms']))
