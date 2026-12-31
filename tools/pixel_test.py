"""python tools/pixel_test.py SPV_DIR: the pictures the shaders make, against drawn scenes whose true middle frame is known.

Any Vulkan device will do; GitHub runs it on the CPU (Mesa's lavapipe) for every push. SPV_DIR comes from motion/build_shaders.py.
Every scene is played for a few frames, as the search builds on its last result, and the last picture is judged: its mean difference
from the truth, of 255, must stay close to what was MEASURED before. The table is that of GitHub's runner, which has no GPU:
Mesa's lavapipe rounds more coarsely, so a real GPU comes out up to .13 lower and passes too. A run that fails prints its own
table. After a change that is meant to alter the pictures take it from the log on GitHub; a higher number needs a reason."""
import sys
import time
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / 'motion'), str(ROOT / 'tools')]
import mplan
import oracle_vk

PAIRS = 4
SIZES = (1280, 720), (1207, 543)  # the second divides by nothing: grids and pictures must still line up
SCENES = {SIZES[0]: ('pan', 'objects', 'zoom', 'panel'), SIZES[1]: ('pan', 'panel')}
# Mean differences from the truth, in the order of SCENES; the last one is of the fixed panel alone.
# objects was 0.357 until near.comp: where the discs cover and uncover the random patches, what is unlike all near by is pulled to the mean of
# both pictures. On footage of games the same rule scores equal or better and takes away 13 to 93 % of the dark spots (docs/QUALITY_SEARCH.md).
MEASURED = {
    (1280, 720): [0.349, 0.448, 0.614, 0.386, 0.041],
    (1207, 543): [0.387, 0.388, 0.012],
}

# The same for the moments a quarter and three quarters of the way: pan, objects, panel; the worse of the two. From an RTX 5070 plus the
# .13 that Mesa's lavapipe was off by at most; the runner's own numbers may replace them.
MOMENTS = {(1280, 720): [0.49, 0.444, 0.574], (1207, 543): [0.61, 0.508, 0.711]}


def limit(measured):
    return round(1.1 * measured + .05, 3)


def texture(W, H, seed):
    """Soft patches, fine grain and a few hard edges, larger than the picture on every side."""
    rng = np.random.default_rng(seed)
    w, h = W + 400, H + 400
    x = np.zeros((h, w, 3), np.float32)
    for cell, strength in (160, 70), (40, 35), (10, 18), (3, 8):
        small = rng.integers(0, 256, (h // cell + 2, w // cell + 2, 3), np.uint8)
        x += (np.asarray(Image.fromarray(small).resize((w, h), Image.Resampling.BICUBIC), np.float32) - 128) / 128 * strength
    im = Image.fromarray(np.clip(x + 120, 0, 255).astype(np.uint8))
    d = ImageDraw.Draw(im)
    for _ in range(40):
        a, b, s = int(rng.integers(0, w)), int(rng.integers(0, h)), int(rng.integers(12, 70))
        d.rectangle((a, b, a + s, b + s // 2), tuple(int(v) for v in rng.integers(20, 236, 3)))
        d.line((a, b, a + 3 * s, b + s), (235, 235, 225), 2)
    return np.asarray(im)


class Scenes:
    """scene(t): the picture of moment t. Shown are the even moments, the odd ones are the truth."""

    def __init__(self, W, H):
        self.W, self.H = W, H
        self.back, self.other = texture(W, H, 1), texture(W, H, 2)
        y, x = np.mgrid[:H, :W]
        self.x, self.y = x, y

    def cut(self, im, x, y):
        return im[200 + y:200 + y + self.H, 200 + x:200 + x + self.W]

    def still(self, t):
        return self.cut(self.back, 0, 0)

    def pan(self, t):
        return self.cut(self.back, 9 * t, 3 * t)

    def objects(self, t):
        """Two discs against a moving background: what they cover and uncover has no counterpart in the other frame."""
        im = self.cut(self.back, -5 * t, 0).copy()
        for cx, cy, r, vx, vy in (self.W // 4, self.H // 2, self.H // 5, 8, 2), (3 * self.W // 4, self.H // 3, self.H // 9, -6, 5):
            m = (self.x - cx - vx * t) ** 2 + (self.y - cy - vy * t) ** 2 < r * r
            im[m] = self.cut(self.other, -vx * t, -vy * t)[m]
        return im

    def zoom(self, t):
        s = 1.012 ** -t
        im = Image.fromarray(self.back).transform((self.W, self.H), Image.Transform.AFFINE,
                                                  (s, 0, 200 + self.W / 2 * (1 - s), 0, s, 200 + self.H / 2 * (1 - s)), Image.Resampling.BICUBIC)
        return np.asarray(im)

    def panel(self, t):
        """A fixed panel with bars over a moving picture."""
        im = self.pan(t).copy()
        im[30:90, 40:360] = 24
        for k in range(8):
            im[42:78, 56 + 38 * k:56 + 38 * k + (4 if k % 2 else 22)] = (240, 230, 210)
        return im

    def logo(self):
        """A sign on black, then a white plate at once, shrinking, with a dark sign of its own coming."""
        W, H = self.W, self.H
        x0, y0, first = self.x - W / 2, self.y - H / 2, np.zeros((H, W, 3), np.uint8)
        first[(abs(y0) < .08 * H) & (abs(x0) < .28 * H) & (np.mod(x0, 46) < 30)] = 90
        out = [first, first]
        for k in range(20):
            far = max(0, 1 - k / 12)
            x, y, late = x0 / (H * (1 + far)), y0 / (H * (1 + far)), max(0, 12 - k) / 120
            plate = (abs(x) < .16) & (abs(y) < .21)
            im = np.zeros((H, W, 3), np.uint8)
            im[plate] = 255
            if k > 5: im[plate & (abs(x + .5 * y - late) < .05) & (abs(y + late) < .15)] = int(255 * (1 - min(1, (k - 5) / 8)))
            out.append(im)
        return out


def opaque(im):
    return np.dstack([im, np.full(im.shape[:2], 255, np.uint8)])



def pick_cost(spv):
    """The same long vector must not pay OVER again just because refinement has more passes."""
    W, H, X = 160, 32, 20
    gw, gh = W // 4, H // 4
    # Only luma differs. The two matching endpoints have luma 100, while the centre is brighter in BOTH frames.
    # The end cells do not move with the long vector. Matching costs at the centre are raw=0 and still=(b-128)/255.
    A = np.full((H, W, 4), 128, np.uint8)
    A[..., 0] = 100
    seen = np.zeros((gh, gw, 4), np.float16)
    seen[..., 3] = 1
    # b=154: one OVER charge=.03137; three such charges incorrectly make standing still win.
    # A 20px vector: the charge is below .03, so later passes take the early-return path. Keep the last charge for mix.comp.
    # The last case reaches the final pass with a small new charge, enough to make standing still win despite fitting < .03.
    for a, b, length, camera, reject in ((128, 154, 24, False, False), (128, 154, 20, False, False),
                                         (128, 154, 24, True, False), (128, 140, 24, False, True),
                                         (103, 104, 20, False, True)):
        A[:, 4 * X - 7:4 * X + 12, 0] = a
        B = A.copy()
        B[:, 4 * X - 7:4 * X + 12, 0] = b
        field = np.zeros_like(seen)
        field[:, X - 1:X + 2, 0] = length
        field[..., 3] = (b - a) / 255
        if camera: field[..., 0] = length
        # A coherent camera field is tested directly on the last pass; the synthetic frames are not a true pan,
        # so a full sequence would legitimately change the endpoint vectors.
        for jump in ((1,) if camera or a == 103 else (8, 4, 2, 1)):
            i = [gw, gh, W, H, gw, gh, jump, int(jump == 8)]
            plan = mplan.Plan(W, H, [(0, W, H)] * 2 + [(2, gw, gh)] * 3, [
                mplan.Dispatch('pick', gw, gh, [0, 1, 3, 4], 2, i, [4, 4, 1, .002, .03, .008, .02])])
            host = oracle_vk.Host(spv)
            try:
                host.load(plan, inputs=(0, 1, 3, 4))
                host.reset()
                field = host.run(A, B, field, seen)
                got = field[gh // 2, X]
                print(f'pick cost: a={a} b={b} length={length} camera={camera} jump={jump} {got.tolist()}', flush=True)
                assert got[0] == (0 if reject else length) and got[1] == 0, got
                far = (length - 12) / 12
                far = far * far * (3 - 2 * far)
                expected = ((b - a) / 255 if reject else
                            (0.8 * 5 * (a - 100 - (b - a)) / 255 * far if jump == 1 and not camera else 0))
                assert abs(float(got[2]) - expected) < .0005, (got, expected)
            finally:
                host.close()

def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    spv, failed, began, table = Path(sys.argv[1]), [], time.time(), {}
    pick_cost(spv)

    def judge(what, value, most):
        ok = value <= most
        print(f'{what:34} {value:7.3f}  limit {most:<7} {"ok" if ok else "FAILED"}', flush=True)
        if not ok: failed.append(what)

    for size in SIZES:
        scenes = Scenes(*size)
        host = oracle_vk.Host(spv)
        try:
            host.load(mplan.fine(*size))
            if size == SIZES[0]: print(host.name)

            def play(scene, last=None):
                host.reset()
                for k in range(PAIRS):
                    a, b = scene(2 * k), scene(2 * k + 2)
                    if last is not None and k == PAIRS - 1: b = last
                    out = host.run(opaque(a), opaque(b))[..., :3].astype(np.float32)
                return out, a, b

            tag = f'{size[0]}x{size[1]}'
            was, now = MEASURED.get(size, [0] * 9), []
            for scene in SCENES[size]:
                out, a, b = play(getattr(scenes, scene))
                off = np.abs(out - getattr(scenes, scene)(2 * PAIRS - 1))
                judge(f'{tag} {scene}', float(off.mean()), limit(was[len(now)]))
                now.append(round(float(off.mean()), 3))
            fixed = float(off[30:90, 40:360].mean())
            judge(f'{tag} panel, itself', fixed, limit(was[len(now)]))
            table[size] = [*now, round(fixed, 3)]
            out, a, _ = play(scenes.still)
            judge(f'{tag} still, largest', float(np.abs(out - a).max()), 1)
            # To a darker scene, and to an empty screen: one of the two pictures as it is, never a mixture. Scenes as bright and
            # as rough as each other are not always told apart (cut.comp), so there is no such pair here.
            for to, last in ('scene', (scenes.cut(scenes.other, 0, 0) * .45).astype(np.uint8)), ('empty', np.full((size[1], size[0], 3), 40, np.uint8)):
                out, a, b = play(scenes.pan, last)
                judge(f'{tag} cut to {to}', min(float(np.abs(out - v).mean()) for v in (a, b)), .1)
        finally:
            host.close()
        # Any moment between two frames can be drawn (30 to 120 fps). The pictures move twice as far for that, so that
        # a quarter and three quarters are whole pixels, too.
        for quarter in 1, 3:
            plan = mplan.fine(*size)
            mid = next(o for o in plan.ops if getattr(o, 'kernel', '') == 'mid')
            mid.f = [*mid.f[:4], quarter / 4]
            host = oracle_vk.Host(spv)
            try:
                host.load(plan)
                for k, scene in enumerate(('pan', 'objects', 'panel')):
                    draw = getattr(scenes, scene)
                    host.reset()
                    for at in range(0, 4 * PAIRS, 4):
                        out = host.run(opaque(draw(at)), opaque(draw(at + 4)))[..., :3].astype(np.float32)
                    judge(f'{size[0]}x{size[1]} {scene} at {quarter}/4', float(np.abs(out - draw(at + quarter)).mean()), limit(MOMENTS[size][k]))
            finally:
                host.close()
    size = SIZES[0]
    scenes, host = Scenes(*size), oracle_vk.Host(spv)
    try:
        host.load(mplan.fine(*size))
        # What came at once leaves vectors that point anywhere; the pairs after it must not go on from them. Share of the pixels far
        # darker or brighter than all within 4 pixels in both pictures
        logo, off = scenes.logo(), []
        near = lambda im, f: np.asarray(Image.fromarray(im).filter(f(9))).astype(np.int16)
        for a, b in zip(logo, logo[1:]):
            out = host.run(opaque(a), opaque(b))[..., :3].astype(np.int16)
            lo = np.minimum(near(a, ImageFilter.MinFilter), near(b, ImageFilter.MinFilter))
            hi = np.maximum(near(a, ImageFilter.MaxFilter), near(b, ImageFilter.MaxFilter))
            off.append(100 * float((np.maximum(lo - out, out - hi).max(-1) > 20).mean()))
        judge(f'{size[0]}x{size[1]} logo, % outside', float(np.mean(off[2:])), 0.02)
    finally:
        host.close()
    print(f'{time.time() - began:.0f} s')
    if failed:
        for k, v in table.items():
            print(f'    {k}: {v},')
        sys.exit(f'{len(failed)} failed: ' + ', '.join(failed))


if __name__ == '__main__':
    main()
