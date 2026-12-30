"""Host checks for the frame probe. No device or SDK required."""
from argparse import Namespace
import json
import os
import struct
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
from types import SimpleNamespace

from frame_probe import analyse, build, capture, report, select_engine


TRACE = """DISPLAY 1920 1080 120
R 10000000 40000000 38000000
M 30000000 50000000 48000000
R 30000000 60000000 58000000
STAT rest=0 in_fps=50.0 out_fps=100.0 in_gaps=[ 2:8 ] lost=1 late=12.25% gpu_p95=2.3
M 50000000 72000000 68000000
R 50000000 80000000 78000000
R 123
"""


class TestCapture(unittest.TestCase):
    # ADB is not available on the host; verify the shell protocol and engine
    # staging independently of Vulkan, using the same capture() entry point.
    remote = '/data/local/tmp/fg_probe.AbCd1234'

    def simulate(self, package, *, trial=False, mismatch=False, busy=False, scene='check', servers=False):
        calls = []
        def run(cmd, **kwargs):
            calls.append(cmd)
            def response(out):
                return SimpleNamespace(stdout=out)
            if cmd[1] == 'push':
                return response('')
            sh = cmd[2]
            if sh.startswith('pidof '):
                return response('123' if busy or '_broker' in sh else '')
            if sh.startswith('dumpsys power'):
                return response('mWakefulness=Awake')
            if sh.startswith('pm path '):
                return response('package:/data/app/abc/base.apk' if sh.split()[2] == package else '')
            if sh.startswith('test -d '):
                return response('yes' if trial else '')
            if sh.startswith('test -r '):
                return response('yes')
            if sh.startswith('mktemp '):
                return response(self.remote)
            if sh.startswith(('cp ', 'rm ')):
                return response('')
            if sh.startswith('cd '):
                return response('different' if mismatch and self.remote not in sh else 'checksum')
            if sh == 'getprop ro.build.version.sdk':
                return response('35')
            if sh.startswith('CLASSPATH='):
                if 'ServerJars' in sh:
                    return response('system display library loads\nFG_SERVERS_OK' if servers else 'failed')
                return response('DISPLAY 1920 1080 120\nSTATE 2')
            if sh == 'getprop ro.product.model':
                return response('Test')
            if sh.startswith('dumpsys package '):
                return response('versionName=0.25')
            if sh.startswith('dumpsys thermalservice '):
                return response('Thermal Status: 0')
            raise AssertionError(sh)
        args = Namespace(adb='adb', serial=None, scene=scene, edition='auto', engine='auto',
                         seconds=20, mode='interp', low_latency=False)
        with patch('frame_probe.subprocess.run', side_effect=run), patch('frame_probe.build', side_effect=lambda d: d/'classes.dex'):
            if mismatch or busy:
                with self.assertRaises(SystemExit):
                    capture(args)
            else:
                trace = capture(args)
                self.assertIn('STATE 2', trace)
                self.assertIn(package, trace)
                self.assertIn('engine-files-sha256=', trace)
        return [c[2] for c in calls if c[1] == 'shell']

    def test_editions_and_trial(self):
        for package, directory in [('local.fg.control', 'fg_control'),
                                   ('local.fg.control.ayn', 'fg_control_ayn'),
                                   ('local.fg.control.beta', 'fg_control_beta')]:
            for trial in (False, True):
                calls = self.simulate(package, trial=trial)
                path = '/data/local/tmp/' + directory + ('/trial' if trial else '')
                self.assertTrue(any(f'cp {path}/*.spv {path}/liblive.so {path}/engine.zip ' in c for c in calls))
                start = next(c for c in calls if c.startswith('CLASSPATH='))
                self.assertTrue(start.startswith(f'CLASSPATH={self.remote}/probe.dex:{self.remote}/engine.zip '))
                self.assertNotIn('base.apk', start)
                self.assertIn(f'pidof fg_live fg_beta_live fg_ayn_live fg_probe || true', calls)
                self.assertTrue(calls[-1].startswith(f'rm -f {self.remote}/*'))

    def test_explicit_edition(self):
        def shell(cmd):
            if cmd.startswith('pm path '):
                return 'package:/data/app/abc/base.apk'
            if cmd.startswith('pidof '):
                return '123'
            if cmd.startswith('test -r '):
                return 'yes'
            raise AssertionError(cmd)
        with self.assertRaisesRegex(SystemExit, 'More than one'):
            select_engine(shell, 'auto', 'bundled')
        self.assertEqual(select_engine(shell, 'ayn', 'bundled'), ('local.fg.control.ayn', '/data/local/tmp/fg_control_ayn'))
        self.assertEqual(select_engine(shell, 'ayn', 'trial'), ('local.fg.control.ayn', '/data/local/tmp/fg_control_ayn/trial'))
        with self.assertRaisesRegex(SystemExit, 'Engine files unavailable'):
            select_engine(lambda cmd: 'package:/data/app/base.apk' if cmd.startswith('pm path ') else '123' if cmd.startswith('pidof ') else '', 'general', 'bundled')

    def test_changed_engine_does_not_start(self):
        calls = self.simulate('local.fg.control', mismatch=True)
        self.assertFalse(any(c.startswith('CLASSPATH=') for c in calls))
        self.assertTrue(calls[-1].startswith(f'rm -f {self.remote}/*'))
        self.assertEqual(len(self.simulate('local.fg.control.ayn', busy=True)), 1)

    def test_server_library_trial(self):
        for ok in (True, False):
            calls = self.simulate('local.fg.control.ayn', scene='game', servers=ok)
            trial, start = [c for c in calls if c.startswith('CLASSPATH=')]
            self.assertIn(f'CLASSPATH={self.remote}/engine.zip timeout 10', trial)
            self.assertEqual('FG_NO_SERVERS=1' in start, not ok)

    @unittest.skipUnless(os.environ.get('FRAME_PROBE_BUILD') == '1', 'requires Android SDK')
    def test_real_dex_build(self):
        with tempfile.TemporaryDirectory() as tmp:
            dex = build(Path(tmp)).read_bytes()
            self.assertEqual(dex[:4], b'dex\n')
            # Read class definitions (not just references in the DEX string pool).
            get = lambda offset: struct.unpack_from('<I', dex, offset)[0]
            string_ids, type_ids, classes = get(60), get(68), get(100)
            defined = []
            for i in range(get(96)):
                offset = get(string_ids + get(type_ids + 4 * get(classes + 32*i)) * 4)
                while dex[offset] & 0x80:  # string length, unsigned LEB128
                    offset += 1
                offset += 1
                defined.append(dex[offset:dex.index(0, offset)])
            self.assertIn(b'LFrameProbe;', defined)
            self.assertTrue(all(name.startswith(b'LFrameProbe') for name in defined), defined)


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

    def test_120hz_budget_and_holds(self):
        trace = """PROBE Duo stall60 interp 40
DISPLAY 1920 1080 120.00001
R 10000000 40000000 38000000
M 30000000 52500000 47000000
R 30000000 60800000 55000000
R 50000000 73300001 70000000
"""
        for scene in ('60', 'stall60'):
            data, *_ = analyse(trace.replace('stall60', scene), 0)
            self.assertEqual(data['12.5ms 초과 간격 수'], 1)
            self.assertEqual(data['12.5ms 초과 비율 (%)'], 33.333)
            self.assertEqual(data['초과 주사 수'], 1)
            self.assertEqual(data['3주사 이상 간격 수'], 0)
            self.assertEqual(data['원본 연속 표시'], 1)
            self.assertEqual(data['보간 예약 여유 P50 (ms)'], 17)
            self.assertEqual(data['보간 예약 여유 P95 (ms)'], 17)
        for other in (trace.replace('interp', 'bypass'), trace.replace('120.00001', '90'),
                      trace + 'refresh now 16.667 ms\n', trace.replace('stall60', '40')):
            self.assertNotIn('12.5ms 초과 간격 수', analyse(other, 0)[0])
        no_mid = trace.replace('M 30000000', 'R 30000000')
        self.assertIsNone(analyse(no_mid, 0)[0]['보간 예약 여유 P95 (ms)'])

    def test_120hz_hold_distribution(self):
        # Cover the same four refreshes as 3+1 and 2+2.
        trace = """PROBE Duo stall60 interp 20
DISPLAY 1920 1080 120
R 10000000 40000000 38000000
M 30000000 65000000 63000000
M 50000000 73333333 71000000
"""
        for middle, long, severe in (('65000000', 1, 1), ('56666667', 2, 0)):
            data, *_ = analyse(trace.replace('65000000', middle), 0)
            self.assertEqual(data['12.5ms 초과 간격 수'], long)
            self.assertEqual(data['3주사 이상 간격 수'], severe)
            self.assertEqual(data['초과 주사 수'], 2)
            self.assertEqual(data['보간 연속 표시'], 1)

    def test_wrong_pair(self):
        data, *_ = analyse(TRACE.replace('M 50000000', 'M 49000000'), 0)
        self.assertEqual(data['중앙 배치 표본'], 1)

    def test_truncated_due(self):
        data, frames, _, notes = analyse(TRACE + 'M 138537776531837 138537806427669 1385\n', 0)
        self.assertEqual(len(frames), 5)
        self.assertEqual(data['출력 FPS'], 100)
        self.assertIn('잘린 예약 시각 제외', notes)

    def test_30fps_midpoint(self):
        # Centred reservations, but the second real is shown one tick later.
        trace = """R 10000000 40000000 35000000
M 30000000 56600000 51600000
R 30000000 81500000 68200000
"""
        data, *_ = analyse(trace, 0)
        self.assertEqual(data['예약 중앙 오차 P95 (ms)'], 0)
        self.assertEqual(data['중앙 오차 P95 (ms)'], 4.15)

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
