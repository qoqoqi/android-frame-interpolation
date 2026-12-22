"""python plans.py <java_classpath>: checks that src/Plan.java builds the same plans as ../motion/mplan.py, byte by byte.

The classpath holds local.fg.control.Plan and PlanTest (../test). Used by build.py and ../tools/test.sh."""
import sys, subprocess, base64
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent.parent / 'motion'))
import mplan, device

SIZES = [(w, h) for a, b in ((1920, 1080), (1280, 960), (1280, 720), (1600, 720), (1920, 1200), (2340, 1080), (2400, 1080), (2412, 1084), (2560, 1600), (2880, 1800), (2688, 1216), (3200, 1440),
                             (1240, 1080), (1024, 768), (854, 480), (640, 480), (720, 720), (2208, 1768), (1919, 1079), (1279, 719), (853, 479), (641, 481)) for w, h in ((a, b), (b, a))]  # the device's plans are compared for these


def check(classpath):
    made = subprocess.run(['java', '-cp', str(classpath), 'local.fg.control.PlanTest', *(f'{w}x{h}' for w, h in SIZES)], check=True, capture_output=True, text=True).stdout.split()
    want = [device.encode(p) for w, h in SIZES for p in
            [*(mplan.build(w, h, **k, **s) for s in ({}, mplan.SAVE) for k in ({}, mplan.LIGHT, {'hud': True}, {**mplan.LIGHT, 'hud': True})), mplan.fine(w, h)]]
    assert [base64.b64decode(m) for m in made] == want, 'src/Plan.java and motion/mplan.py differ'
    print(len(want), 'plans equal')


if __name__ == '__main__':
    check(sys.argv[1])
