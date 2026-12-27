import csv
import hashlib
import tempfile
import unittest
from pathlib import Path

from report4 import ROOT, parse


class TestSR4(unittest.TestCase):
    def test_model(self):
        data = (ROOT/'sr4.bin').read_bytes()
        self.assertEqual(len(data), sum(4+9*i*o+4*o for i, o in [(1,32),(32,32),(32,16)]))
        self.assertEqual(hashlib.sha256(data).hexdigest(),
                         'a99427dfda9383eee7b578601fdef1a69055f880ce32957b54907edb8b0397ed')

    def test_coverage(self):
        with (ROOT/'sr4_live.csv').open() as f:
            rows = list(csv.DictReader(f))
        self.assertEqual(len(rows), 1704)
        self.assertEqual(len({(r['run'], r['frame']) for r in rows}), len(rows))
        self.assertEqual(sum(r['task']=='paired' for r in rows), 144)
        self.assertEqual(sum(r['task']=='proxy' for r in rows), 390)
        for row in rows:
            total = sum(float(row[k+'_ms']) for k in ('prepare', 'execute', 'restore'))
            self.assertAlmostEqual(total, float(row['total_ms']), delta=.000003)

    def test_reference_methods(self):
        with (ROOT/'sr4_scores.csv').open() as f:
            rows = list(csv.DictReader(f))
        self.assertEqual(len(rows), 144)
        for h in ('960','1080'):
            for m in ('htp','cubic','sharp'):
                self.assertEqual(len({(r['clip'], r['index']) for r in rows
                                      if r['height']==h and r['method']==m}), 24)

    def test_incomplete(self):
        with tempfile.TemporaryDirectory() as d:
            path = Path(d)/'run.txt'
            path.write_text('MIRROR 1920x1080 426x240 119 255')
            with self.assertRaises(ValueError):
                list(parse(path))


if __name__ == '__main__':
    unittest.main()
