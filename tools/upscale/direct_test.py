import csv
from pathlib import Path
import unittest

import numpy as np

from aa_verify import read_layers, reference
from replay import TRAIN, TEST

HERE = Path(__file__).parent


def read_csv(name):
    with (HERE/name).open() as f:
        return list(csv.DictReader(f))


class DirectTest(unittest.TestCase):
    def test_game_model(self):
        self.assertFalse(set(TRAIN).intersection(TEST))
        model = read_layers(HERE/'game.bin')
        src = np.random.default_rng(68).integers(0,256,(32,852,3),dtype=np.uint8)
        out = reference(src, model)
        self.assertTrue(np.any(out != src))
        np.testing.assert_array_equal(src[:6],out[:6])
        np.testing.assert_array_equal(src[:,-6:],out[:,-6:])

    def test_matched_frames(self):
        rows = read_csv('direct_quality.csv')
        self.assertEqual(len(rows), 123)
        for i in range(0,len(rows),3):
            group = rows[i:i+3]
            self.assertEqual([r['method'] for r in group], ['2x','aa','game'])
            for field in ['ref','two','distance']:
                self.assertEqual(len({r[field] for r in group}), 1)
            self.assertGreater(float(group[2]['delta']), 0)

    def test_measurements(self):
        samples = read_csv('direct_power.csv')
        runs = read_csv('direct_runs.csv')
        tags = {r['tag'] for r in runs}
        self.assertTrue({k+str(n) for k in 'bcfg' for n in (1,2)} <= tags)
        for r in runs:
            tag = r['tag']
            power = [int(p['usb_uA'])*int(p['usb_uV'])/1e12 for p in samples if p['tag']==tag]
            self.assertEqual(len(power), 48)
            self.assertAlmostEqual(float(r['usb_W']),sum(power)/48,delta=.0001)
            self.assertAlmostEqual(float(r['present_fps']),
                                   (int(r['presents'])-1)/float(r['span_s']),delta=.002)
            if tag[0] in 'efgh':
                self.assertGreater(float(r['htp_p50_ms']),0)
                self.assertEqual(r['surface'],'480x852')
