"""Subtitles and see-through HUD lines on a moving background with known frames between, for features_test.py."""
import numpy as np
from PIL import Image, ImageDraw, ImageFont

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


class Player:
    """Plays layers over a moving background (bg) on every one of `hosts`."""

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
