"""Regression checks over published aggregate data; no weights or game frames needed."""

import csv
import tempfile
import unittest
from pathlib import Path

from super_report import read_timing


def rows(name):
    with Path(__file__).with_name(name).open() as f:
        return list(csv.DictReader(f))


class SuperTest(unittest.TestCase):
    def test_reference_pairs(self):
        data = rows("super_quality.csv")
        self.assertEqual(len(data), 41 * 3)
        for i in range(41):
            group = data[i * 3 : i * 3 + 3]
            self.assertEqual([r["model"] for r in group], ["in", "SPAN", "RPLKSR_S"])
            self.assertEqual({int(r["ref"]) for r in group}, {i})
            for key in ("two", "distance"):
                self.assertEqual(len({r[key] for r in group}), 1)
        self.assertEqual(sum(float(r["distance"]) <= 2 for r in data), 34 * 3)

    def test_full_frame_coverage(self):
        data = rows("super_htp.csv")
        self.assertEqual(len(data), 9)
        for group in (data[:3], data[3:6], data[6:]):
            self.assertEqual([int(r["index"]) for r in group], [0, 1, 2])
            for r in group:
                w, h = int(r["width"]), int(r["height"])
                halo = 0 if (w, h) == (852, 480) else 24
                nx, ny = w - 2 * halo, h - 2 * halo
                self.assertEqual(
                    int(r["tiles"]), ((852 + nx - 1) // nx) * ((480 + ny - 1) // ny)
                )
                self.assertGreater(float(r["mae_vs_input"]), 0)
                self.assertLess(float(r["mae_vs_pc"]), 2)
                self.assertGreaterEqual(float(r["loop_ms"]), float(r["htp_ms"]))

    def test_short_run_rejected(self):
        with tempfile.TemporaryDirectory() as d:
            p = Path(d) / "run.csv"
            p.write_text("SPAN,160,144,0,40,1,2\n")
            with self.assertRaises(ValueError):
                read_timing(p, "SPAN")
