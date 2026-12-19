"""Exercise motion-gated history with packed 64x16 luma and an 8x2 motion grid."""
from pathlib import Path
import struct

import moderngl
import numpy as np

from hud_test import render


def main():
    ctx = moderngl.create_standalone_context(require=450)
    src = Path(__file__).resolve().parents[1] / 'motion/shaders'
    code = (src / 'common.glsl').read_text() + '\n' + (src / 'hud_motion.comp').read_text()
    shader = ctx.compute_shader(code.replace('set = 0, ', '').replace('push_constant', 'std140, binding = 0'))
    history, result, field = [ctx.texture((8, 2), 4, bytes(128), dtype='f2') for _ in range(3)]
    packed = [ctx.texture((64, 16), 4) for _ in range(2)]
    flag = ctx.texture((1, 1), 4, dtype='f2')
    params = ctx.buffer(reserve=128)

    def step(a, b, dx, cost=.01, cut=False):
        for tex, pic in zip(packed, (a, b)):
            l = pic.reshape(16, 3, 64, 3).mean(axis=(1, 3)).round().astype('u1')
            pad = np.pad(l, ((0, 4), (0, 4)), mode='edge')
            tex.write(np.stack([pad[y:y+16, x:x+64] for y in (0, 4) for x in (0, 4)], axis=2).tobytes())
        field.write(struct.pack('4e', dx/3, 0, cost, .05) * 16)
        flag.write(struct.pack('4e', int(cut), 0, 0, 0))
        params.bind_to_uniform_block(0)
        for copy, out in enumerate((result, history)):
            inputs = [result, flag, result, result] if copy else [*packed, history, field]
            for i, tex in enumerate(inputs):
                tex.use(i)
            params.write(struct.pack('4i', 8, 2, copy, 0))
            out.bind_to_image(4, read=False)
            shader.run(1, 1)
            ctx.memory_barrier()
        return np.frombuffer(history.read(), dtype='f2').reshape(2, 8, 4)[:, :, 1]

    y, x = np.indices((48, 192))
    stroke = (x >= 96) & (x < 96 + y // 16 + 1)
    for dx in (6, -6):
        def pan(t):
            return (24 + (x - dx * t) % 96).astype('u1')

        for i in range(1, 15, 2):
            a, b = [np.where(stroke, 245, pan(t)).astype('u1') for t in (i-1, i+1)]
            if i == 1:
                assert not step(a, b, 0).any()
                assert not step(a, b, dx, cost=.05).any()
            confidence = step(a, b, dx)
            if i <= 3:
                assert np.array_equal(render(ctx, 4, a, b, dx, mask=history), render(ctx, 0, a, b, dx))
        assert confidence[:, 4].min() > .95
        off = render(ctx, 0, a, b, dx)
        protected = render(ctx, 4, a, b, dx, mask=history)
        ref = np.where(stroke, 245, pan(i))
        for k in range(3):
            roi = stroke & (y // 16 == k)
            before, after = [np.abs(pic.astype(float) - ref)[roi].mean() for pic in (off, protected)]
            print(dx, k+1, 'px MAE', before, after)
            assert after < before
        assert not step(b, pan(i+3), dx).any()
        for t in range(1, 15, 2):
            a, b = [np.where(stroke, 245, pan(j)).astype('u1') for j in (t-1, t+1)]
            warm = step(a, b, dx)
        assert warm[:, 4].min() > .95
        assert not step(b, a, dx, cut=True).any()
        assert np.array_equal(render(ctx, 4, b, a, dx, mask=history), b)
        for t in range(0, 20, 2):
            a, b = [np.where(np.roll(stroke, dx*j, axis=1), 245, pan(j)).astype('u1') for j in (t, t+2)]
            assert not step(a, b, dx).any()


if __name__ == '__main__':
    main()
