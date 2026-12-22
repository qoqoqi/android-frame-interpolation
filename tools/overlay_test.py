"""python tools/overlay_test.py SPV_DIR: changing subtitles and see-through HUD lines in HUD protection, on a moving
background with known frames between. Desktop Vulkan (numpy, Pillow, vulkan); SPV_DIR comes from motion/build_shaders.py."""
import sys
import unittest
from itertools import product
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / 'motion'), str(ROOT / 'tools/npu')]
import mplan
import oracle_vk

W, H, SHIFT = 1920, 1080, 9  # the background moves this many pixels from one shown frame to the next
WARM = 14
OLD, NEW = 'CLOSE THE DOOR BEHIND YOU', 'THEY ARE ALREADY INSIDE'


def background(low, high, grain, line):
    rng = np.random.default_rng(83)
    im = Image.fromarray(rng.integers(low, high, (H // grain, W // grain, 3), dtype=np.uint8)).resize((W, H), Image.Resampling.BICUBIC)
    d = ImageDraw.Draw(im)
    for x in range(0, W, 96):
        d.line((x, 0, x - 240, H), line, 5)
    return np.asarray(im)


def layer(draw):
    im = Image.new('RGBA', (W, H))
    draw(ImageDraw.Draw(im))
    x = np.asarray(im, np.float32) / 255
    return x[..., :3], x[..., 3:]


def caption(text, y, dx=0):
    return layer(lambda d: text and d.text((W // 2 + dx, y), text, 'white', font=ImageFont.load_default(size=44), anchor='mm',
                                           stroke_width=3, stroke_fill='black'))


def rings(d):
    for r in (110, 80, 50):
        d.ellipse((300 - r, 500 - r, 300 + r, 500 + r), outline=(255, 255, 255, 115), width=3)


class OverlayTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.soft, cls.busy = background(60, 115, 24, (60, 85, 105)), background(35, 175, 8, (54, 100, 130))
        cls.hosts = {}
        for name in ('hud', 'no_text', 'plain'):
            plan = mplan.build(W, H, hud=name != 'plain')
            if name == 'no_text':  # its mask then stays empty
                plan.ops[:] = [op for op in plan.ops if getattr(op, 'kernel', '') != 'hud_text']
            cls.hosts[name] = oracle_vk.Host(SPV)
            cls.hosts[name].load(plan)

    @classmethod
    def tearDownClass(cls):
        for h in cls.hosts.values():
            h.close()

    def setUp(self):
        self.bg = self.soft

    def frame(self, t, *layers):
        x = np.roll(self.bg, round(SHIFT * t), axis=1).astype(np.float32) / 255
        for c, a in layers:
            x = c * a + x * (1 - a)
        return np.dstack([(x * 255 + .5).astype(np.uint8), np.full((H, W), 255, np.uint8)])

    def play(self, names, at):
        """at(t) = the layers of moment t. The change comes with the last frame."""
        for n in names:
            self.hosts[n].reset()
        for k in range(WARM):
            a, b = self.frame(2 * k, *at(2 * k)), self.frame(2 * k + 2, *at(2 * k + 2))
            out = {n: self.hosts[n].run(a, b)[..., :3].astype(np.float32) for n in names}
        return out, a, b

    def test_changes(self):
        last = 2 * WARM
        for y in (930, 150):
            for name, x, z in (('replace', OLD, NEW), ('appear', '', NEW), ('vanish', OLD, '')):
                with self.subTest(name, y=y):
                    old, new = caption(x, y), caption(z, y)
                    out, _, _ = self.play(('hud', 'no_text'), lambda t: [new if t == last else old])
                    ink = np.maximum(old[1], new[1])[..., 0] > .3
                    err = {n: min(np.abs(o - self.frame(last - 1, c)[..., :3])[ink].mean() for c in (old, new)) for n, o in out.items()}
                    print(name, y, {k: round(float(e), 2) for k, e in err.items()})
                    # the older rule for bottom lines already holds the outgoing one there: then only no harm
                    self.assertLess(err['hud'], max(6, .5 * err['no_text']))

    def test_others_unchanged(self):
        still, posts = caption(OLD, 930), lambda t: layer(lambda d: [d.line((u, 900, u, 944), 'white', 3) for u in range(700 + 9 * t, 1100 + 9 * t, 36)])
        for bg, (name, at) in product((self.soft, self.busy), (('none', lambda t: []), ('steady', lambda t: [still]), ('moving', lambda t: [caption(OLD, 930, 9 * t)]), ('posts', lambda t: [posts(t)]))):
            self.bg = bg
            with self.subTest(name, busy=bg is self.busy):
                out, _, _ = self.play(('hud', 'no_text'), at)
                self.assertLessEqual(np.abs(out['hud'] - out['no_text']).max(), 1)

    def test_translucent_lines(self):
        self.bg, hud = self.busy, layer(rings)
        out, _, _ = self.play(('hud', 'plain'), lambda t: [hud])
        truth, ink = self.frame(2 * WARM - 1, hud)[..., :3], hud[1][..., 0] > 0
        err = {n: float(np.abs(o - truth)[ink].mean()) for n, o in out.items()}
        print('lines', {k: round(e, 2) for k, e in err.items()})
        self.assertLess(err['hud'], .45 * err['plain'])


if __name__ == '__main__':
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    SPV = Path(sys.argv.pop(1))
    unittest.main()
