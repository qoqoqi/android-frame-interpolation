"""GPU sequence checks for the temporal HUD variant. Run with python tools/temporal_test.py."""
from pathlib import Path
import struct

import moderngl
import numpy as np

from hud_test import render


class Mask:
    def __init__(self, ctx, width, height):
        self.ctx = ctx
        src = Path(__file__).resolve().parents[1] / 'motion/shaders'
        code = (src / 'common.glsl').read_text() + '\n' + (src / 'hud_mask.comp').read_text()
        self.shader = ctx.compute_shader(code.replace('set = 0, ', '').replace('push_constant', 'std140, binding = 0'))
        self.size = (width, height)
        self.history = ctx.texture(self.size, 4, bytes(width * height * 8), dtype='f2')
        self.result = ctx.texture(self.size, 4, dtype='f2')
        self.luma = [ctx.texture(self.size, 1, dtype='f2') for _ in range(2)]
        self.cut = ctx.texture((1, 1), 4, dtype='f2')
        self.params = ctx.buffer(reserve=128)

    def step(self, a, b, cut=False):
        w, h = self.size
        for tex, pic in zip(self.luma, (a, b)):
            # Test images are grayscale. Approximate 3:1 analysis with a box filter.
            tex.write((pic.reshape(h, 3, w, 3).mean(axis=(1, 3)) / 255).astype('f2').tobytes())
        self.cut.write(struct.pack('4e', int(cut), 0, 0, 0))
        self.params.bind_to_uniform_block(0)
        for copy, out in enumerate((self.result, self.history)):
            inputs = [self.result] * 4 if copy else [*self.luma, self.history, self.cut]
            for i, tex in enumerate(inputs):
                tex.use(i)
            self.params.write(struct.pack('4i', w, h, copy, 0))
            out.bind_to_image(4, read=False)
            self.shader.run((w + 7) // 8, (h + 7) // 8)
            self.ctx.memory_barrier()
        return np.frombuffer(self.history.read(), dtype='f2').reshape(h, w, 4)[:, :, 1]


def main():
    ctx = moderngl.create_standalone_context(require=450)
    y, x = np.indices((48, 192))
    stroke = (x >= 96) & (x < 96 + y // 16 + 1)
    for dx in (6, -6):
        def pan(i):
            return (24 + (x - dx * i) % 96).astype('u1')

        mask = Mask(ctx, 64, 16)
        for i in range(1, 15, 2):
            a, b = [np.where(stroke, 245, pan(t)).astype('u1') for t in (i-1, i+1)]
            confidence = mask.step(a, b)
            if i == 1:
                assert confidence.max() < .55
                assert np.array_equal(render(ctx, 3, a, b, dx, mask=mask.result), render(ctx, 0, a, b, dx))
        assert confidence[:, 32].min() > .95
        ref = np.where(stroke, 245, pan(i))
        off = render(ctx, 0, a, b, dx)
        protected = render(ctx, 3, a, b, dx, mask=mask.result)
        for k in range(3):
            roi = stroke & (y // 16 == k)
            before, after = [np.abs(pic.astype(float) - ref)[roi].mean() for pic in (off, protected)]
            print(dx, k+1, 'px fixed stroke MAE:', before, '->', after)
            assert after < before
        assert not mask.step(b, pan(i+3))[:, 32].any()
        for t in range(1, 15, 2):
            a, b = [np.where(stroke, 245, pan(j)).astype('u1') for j in (t-1, t+1)]
            warm = mask.step(a, b)
        assert warm[:, 32].min() > .95
        assert mask.step(b, b)[:, 32].max() < .95
        assert not mask.step(b, a, cut=True).any()
        assert np.array_equal(render(ctx, 3, b, a, dx, mask=mask.result), b)

        # A one-pair coincidence after noisy motion must not enable either restoration path.
        rng = np.random.default_rng(73)
        for i in range(10):
            a = rng.integers(0, 256, size=x.shape, dtype='u1')
            b = np.roll(a, 2 * dx, axis=1)
            mask.step(a, b)
            assert np.array_equal(render(ctx, 3, a, b, dx, mask=mask.result), render(ctx, 0, a, b, dx))
        print('moving texture and cut ok')


if __name__ == '__main__':
    main()
