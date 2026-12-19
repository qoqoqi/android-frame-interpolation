"""Host checks for the frame probe. No device or SDK required."""
import json
from pathlib import Path
import tempfile
import unittest

from frame_probe import analyse, report, timing_rows


TRACE = """DISPLAY 1920 1080 120
R 10000000 40000000 38000000
M 30000000 50000000 48000000
R 30000000 60000000 58000000
STAT rest=0 in_fps=50.0 out_fps=100.0 in_gaps=[ 2:8 ] lost=1 late=12.25% gpu_p95=2.3
M 50000000 72000000 68000000
R 50000000 80000000 78000000
R 123
"""


class TestProbe(unittest.TestCase):
    def test_timing(self):
        data, frames, windows, notes = analyse(TRACE, 0)
        self.assertEqual(len(frames), 5)
        self.assertEqual(data['출력 FPS'], 100)
        self.assertEqual(data['중앙 배치 표본'], 2)
        self.assertEqual(data['중앙 오차 P95 (ms)'], 2)
        self.assertEqual(data['간격 P99 (ms)'], 12)
        self.assertEqual(data['원본 지연 P95 (ms)'], 30)
        self.assertEqual(windows[0]['late'], '12.25')
        self.assertFalse(notes)

    def test_30fps_jitter(self):
        trace = """PROBE Duo jitter30 interp 12
DISPLAY 1920 1080 120.00001
R 10000000 40000000 38000000
M 30000000 48333333 48000000
R 30000000 73333333 73000000
M 60000000 90000000 89000000
"""
        data, *_ = analyse(trace, 0)
        self.assertEqual(data['출력 FPS'], 60)
        self.assertEqual(data['60fps 간격 이탈 수'], 2)
        self.assertEqual(data['60fps 간격 이탈률 (%)'], 66.67)
        for other in (trace.replace('interp', 'bypass'), trace.replace('120.00001', '90'),
                      trace + 'refresh now 16.667 ms\n'):
            self.assertNotIn('60fps 간격 이탈 수', analyse(other, 0)[0])

    def test_timing_records(self):
        trace = """PROBE Duo sync30 interp 12
DISPLAY 1920 1080 120
PLAN 8 R 10000000 35000000 11000000 3
SUB 9 45000000 45500000
SUB 10 45000000 45500000
C 40000000 5 123
PLAN 9 M 40000000 60000000 41000000 2
PLAN 10 R 40000000 76666667 41000000 2
PRES 9 46000000 47000000
GPU 10 50000000 0.0 0.3
R 10000000 40000000 35000000
VK 9 65000000 12345
M 40000000 65000000 60000000
R 40000000 90000000 76666667
GPU 9 49900000 1.5 1.2
GPU 11 13
"""
        summary, frames, *_ = analyse(trace, 0)
        self.assertEqual(summary['60fps 간격 이탈 수'], 2)
        rows = timing_rows(trace, frames, 1000/120)
        self.assertEqual([r['long_gap'] for r in rows], ['', 'planned', 'display'])
        self.assertEqual(rows[1]['capture_ticks'], 5)
        self.assertEqual(rows[1]['margin_ns'], 12345)
        self.assertEqual(rows[1]['present_end_ns'], 47000000)
        self.assertEqual(rows[1]['submit_start_ns'], rows[2]['submit_start_ns'])
        self.assertEqual([r['gpu_output_ms'] for r in rows], [None, 1.2, 0.3])
        self.assertAlmostEqual(rows[2]['offset_change_ms'], 8.333333)
        with tempfile.TemporaryDirectory() as d:
            report(trace, 0, Path(d))
            self.assertEqual(len((Path(d)/'timing.csv').read_text().splitlines()), 4)

    def test_timing_missing_feedback(self):
        frames = [('R', 1, 25000000, 2), ('M', 2, 50000000, 3)]
        trace = 'PLAN 3 R 1 2 1 1\nPLAN 5 M 2 3 2 1'
        self.assertEqual(timing_rows(trace, frames, 8.33)[1]['long_gap'], 'missing_id')
        self.assertEqual(timing_rows('', frames, 8.33)[1]['long_gap'], 'unknown')
        self.assertEqual(timing_rows(trace, frames)[1]['long_gap'], '')

    def test_wrong_pair(self):
        data, *_ = analyse(TRACE.replace('M 50000000', 'M 49000000'), 0)
        self.assertEqual(data['중앙 배치 표본'], 1)

    def test_stale_feedback(self):
        data, frames, _, notes = analyse(TRACE + 'R 90000000 80000000 78000000\n', 0)
        self.assertEqual(data['무효 표시 기록'], 1)
        self.assertEqual(len(frames), 5)
        self.assertTrue(notes)

    def test_missing(self):
        with self.assertRaises(ValueError):
            analyse('FPS 120 120\n', 0)
        with self.assertRaises(ValueError):
            analyse(TRACE, 2)

    def test_output(self):
        with tempfile.TemporaryDirectory() as d:
            out = Path(d)
            self.assertFalse(report('PROBE <test> 30 interp 20\n' + TRACE, 0, out))
            self.assertNotIn('<test>', (out / 'report.html').read_text(encoding='utf8'))
            self.assertEqual(len((out / 'frames.csv').read_text().splitlines()), 6)
            self.assertEqual(json.loads((out / 'summary.json').read_text(encoding='utf8'))['windows'][0]['lost'], '1')


if __name__ == '__main__':
    unittest.main()
