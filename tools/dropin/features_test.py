"""python tools/dropin/features_test.py BARE.dll FILE.dll: what the drop-in file must do (BARE: built with --bare, to compare with), on a desktop GPU (chain.py; READ_AS and QUALITY there)."""
from functools import lru_cache
from pathlib import Path
import struct
import sys
import unittest

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(Path(__file__).resolve().parent), str(ROOT / 'tools'), str(ROOT / 'tools/npu'), str(ROOT / 'motion')]
import chain
import overlay_test as material
from build import build  # noqa: F401  (fails early if the sources do not fit the table)
import hlsl
from slots import OFFSET, OFFSET_DXBC, OFFSET_RF, QUALITY, SLOTS


@lru_cache(None)
def noise(w, h, seed):
    small = np.random.default_rng(seed).integers(0, 256, (h // 12, w // 12, 3), dtype=np.uint8)
    return np.asarray(Image.fromarray(small).resize((w, h), Image.Resampling.BICUBIC))


def scene(w, h, seed, x=0):
    """Smooth noise that moves x whole pixels to the right."""
    assert x == int(x)
    return np.dstack([np.roll(noise(w, h, seed), int(x), axis=1), np.full((h, w), 255, np.uint8)])


def error(x, y, margin=80):
    return float(np.abs(x[margin:-margin, margin:-margin, :3].astype(int) - y[margin:-margin, margin:-margin, :3]).mean())


def bindings(code):
    """Numbers of the bindings of a SPIR-V module as they come, after the checks of a careful reader."""
    w = struct.unpack(f'<{len(code) // 4}I', code)
    assert w[0] == 0x07230203 and w[1] == 0x10000 and w[3] and not w[4]  # SPIR-V 1.0 exactly: Skull RF refuses 1.1 and later
    at, entry, out = 5, False, []
    while at < len(w):
        n, op = w[at] >> 16, w[at] & 0xffff
        assert n and at + n <= len(w)
        entry |= op == 15 and w[at + 1] == 5
        if op == 71 and w[at + 2] == 33: out.append(w[at + 3])
        at += n
    assert entry
    return out


class Files(unittest.TestCase):
    def test_every_shader_is_there(self):
        every = {**SLOTS, **QUALITY}
        self.assertEqual(set(every), set(range(255, 303)))
        for file in FILES:
            found = chain.read(file)
            self.assertLessEqual(len(file), 32 << 20)
            self.assertIn(b'Android Frame Interpolation', found[1])
            self.assertIn(b'Not Lossless Scaling', found[1])
            for id, (name, kinds) in every.items():
                with self.subTest(name):
                    for offset in (OFFSET, OFFSET_RF): self.assertEqual(bindings(found[id + offset]), list(range(len(kinds))))
                    code = found[id + OFFSET_DXBC]
                    self.assertEqual(code[4:20], hlsl.checksum(code[20:]))
                    text = hlsl.disassemble(code)  # refuses a damaged file
                    for kind, word in (('U', 'dcl_constantbuffer'), ('S', 'dcl_sampler'), ('I', 'dcl_resource_texture2d'), ('O', 'dcl_uav_typed_texture2d')):
                        self.assertEqual(text.count(word), sum(k[0] == kind for k in kinds))
                    # an image that is read gets another format there: only match reads one, its second, and never writes it
                    self.assertEqual({x.split(',')[-1].strip()[:2] for x in text.splitlines() if 'ld_uav_typed' in x}, {'u1'} if name == 'match' else set())
                    if name == 'match': self.assertNotIn('store_uav_typed u1', text)


class Motion(unittest.TestCase):
    def play(self, file, w=1920, h=1080, step=16, value=0.0, pairs=5, **k):
        c = chain.Chain(file, w, h, **k)
        try:
            c.reset(value)
            for i in range(pairs): out = c.run(scene(w, h, 3, step * i), scene(w, h, 3, step * (i + 1)))
        finally:
            c.close()
        return out if isinstance(out, list) else [out]

    def moves(self, step=16, **k):
        w, h, n = k.get('w', 1920), k.get('h', 1080), k.get('generations', 1)
        for file in FILES:
            for i, o in enumerate(self.play(file, step=step, **k)):
                e = error(o, scene(w, h, 3, step * (4 + (i + 1) / (n + 1))))
                blend = error((scene(w, h, 3, step * 4) / 2 + scene(w, h, 3, step * 5) / 2), scene(w, h, 3, step * 4.5))
                print(k, i + 1, round(e, 2), 'plain mean', round(blend, 2), flush=True)
                self.assertLess(e, .25 * blend)

    def test_sizes(self):
        for w, h in ((1920, 1080), (1280, 720), (1280, 800), (2560, 1440), (960, 544), (800, 480)):
            with self.subTest((w, h)): self.moves(w=w, h=h)

    def test_flow_scale(self):
        for flow in (.75, .5):
            with self.subTest(flow): self.moves(flow=flow)

    def test_more_pictures(self):
        for n in (2, 3):
            with self.subTest(n): self.moves(generations=n, step=4 * (n + 1))

    def test_whatever_the_memory_holds(self):
        """A program does not clear its images."""
        for file in FILES:
            good = self.play(file, pairs=1)[0]
            for value in (1.0, .5, .2):
                with self.subTest(value):
                    e = error(self.play(file, value=value, pairs=1)[0], good), error(self.play(file, value=value, pairs=6)[0], scene(1920, 1080, 3, 88))
                    print('memory', value, [round(x, 2) for x in e], flush=True)
                    self.assertLess(e[1], 1.5)
                    if file is FILES[0]: self.assertLess(e[0], 1.5)  # HUD protection needs a few pictures to forget

    def test_cut(self):
        for file in FILES:
            c = chain.Chain(file)
            for i in range(3): c.run(scene(1920, 1080, 3, 16 * i), scene(1920, 1080, 3, 16 * i + 16))
            a = scene(1920, 1080, 3, 48)
            self.assertTrue(np.array_equal(c.run(a, scene(1920, 1080, 9))[..., :3], a[..., :3]))
            self.assertGreater(error(c.run(scene(1920, 1080, 9), scene(1920, 1080, 9, 16)), scene(1920, 1080, 9), 80), 1)  # and on it goes
            c.close()


class Overlays(unittest.TestCase):
    def test_new_caption_in_every_picture(self):
        old, new = material.caption(material.OLD, 930), material.caption(material.NEW, 930)
        ink, bg = np.maximum(old[1], new[1])[..., 0] > .3, material.background(35, 175, 8, (54, 100, 130))

        def frame(x, layer):
            p = np.roll(bg, x, axis=1) / 255 * (1 - layer[1]) + layer[0] * layer[1]
            return np.dstack([(p * 255 + .5).astype(np.uint8), np.full(p.shape[:2], 255, np.uint8)])
        c = chain.Chain(FILES[1], generations=3)
        for i in range(material.WARM): out = c.run(frame(16 * i, old), frame(16 * i + 16, new if i == material.WARM - 1 else old))
        c.close()
        for k, o in enumerate(out):
            e = min(float(np.abs(o[..., :3].astype(int) - frame(16 * i + 4 * k + 4, x)[..., :3])[ink].mean()) for x in (old, new))
            print('caption, picture', k + 1, round(e, 2), flush=True)
            self.assertLess(e, 20)

    def test_hud(self):
        t = material.OverlayTest()
        t.hosts = dict(zip(('plain', 'hud'), map(chain.Chain, FILES)))
        t.soft, t.busy = material.background(60, 115, 24, (60, 85, 105)), material.background(35, 175, 8, (54, 100, 130))
        last = 2 * material.WARM
        old, new, lines = material.caption(material.OLD, 930), material.caption(material.NEW, 930), material.layer(material.rings)

        def errors(before, after, truths, ink):
            out, _, _ = t.play(('plain', 'hud'), lambda at: [after if at == last else before])
            e = {n: min(float(np.abs(o - t.frame(last - 1, c)[..., :3])[ink].mean()) for c in truths) for n, o in out.items()}
            print({n: round(x, 2) for n, x in e.items()}, flush=True)
            return e
        for t.bg in (t.soft, t.busy):
            e = errors(old, new, (old, new), np.maximum(old[1], new[1])[..., 0] > .3)
            self.assertLess(e['hud'], .3 * e['plain'])
        e = errors(lines, lines, (lines,), lines[1][..., 0] > 0)
        self.assertLess(e['hud'], .45 * e['plain'])
        for h in t.hosts.values(): h.close()


if __name__ == '__main__':
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    FILES = [Path(sys.argv.pop(1)).read_bytes() for _ in range(2)]
    unittest.main()
