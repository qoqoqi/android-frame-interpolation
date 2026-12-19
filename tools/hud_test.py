"""Optional GPU regression test: python -m pip install moderngl numpy"""
from pathlib import Path
import struct

import moderngl
import numpy as np


def render(ctx, variant, a, b, dx, cut=False, mask=None):
    root = Path(__file__).resolve().parents[1] / 'motion/shaders'
    code = (root / 'common.glsl').read_text() + '\n' + (root / 'synth.comp').read_text()
    if variant:
        code = code.replace('#version 450', f'#version 450\n#define HUD_TEST {variant}', 1)
    shader = ctx.compute_shader(code.replace('set = 0, ', '').replace('push_constant', 'std140, binding = 0'))
    h, w = a.shape
    field = ctx.texture((1, 1), 4, struct.pack('4f', dx, 0, 0, 0), dtype='f4')
    scene = ctx.texture((1, 1), 4, struct.pack('4f', int(cut), 0, 0, 0), dtype='f4')
    if mask is not None:
        scene = mask
    images = [ctx.texture((w, h), 3, np.repeat(t[:, :, None], 3, axis=2).tobytes()) for t in (a, b)]
    for unit, tex in enumerate([*images, field, scene]):
        tex.repeat_x = tex.repeat_y = False
        tex.use(unit)
    out = ctx.texture((w, h), 4)
    out.bind_to_image(4, read=False)
    params = ctx.buffer(struct.pack('16i16f', w, h, 0, 1, 1, *([0] * 11),
                                    1, 1, 1/w, 1/h, 1, 1, .06, .45, .4, .001, 0, .1, 0, 2, .75, 1))
    params.bind_to_uniform_block(0)
    shader.run((w + 7) // 8, (h + 7) // 8)
    ctx.memory_barrier()
    return np.frombuffer(out.read(), dtype=np.uint8).reshape(h, w, 4)[:, :, 0]


def main():
    ctx = moderngl.create_standalone_context(require=450)
    print(ctx.info['GL_RENDERER'])
    x = np.arange(128)[None, :]
    widths = np.arange(1, 4)[:, None]
    hud = (x >= 64) & (x < 64 + widths)
    roi = np.broadcast_to(abs(x - 64) < 16, hud.shape)
    for dx in (4, -4):
        for name in ('fixed', 'moving', 'pan', 'translucent', 'moving-pan', 'moving-alpha'):
            def picture(t):
                bg = 20 if name in ('fixed', 'moving') else 20 + ((x - t * dx) % 32) * 4
                mask = np.roll(hud, t * dx, axis=1) if name.startswith('moving') else hud
                ink = (240 + bg) / 2 if name in ('translucent', 'moving-alpha') else 240
                return np.where(mask, ink, bg).astype(np.uint8)

            a, ref, b = map(picture, (-1, 0, 1))
            results = [render(ctx, v, a, b, dx) for v in range(3)]
            errors = [np.abs(im.astype(float) - ref) for im in results]
            print(name, dx, 'stroke / surrounding MAE (off, static, cross):',
                  [(round(float(e[hud].mean()), 2), round(float(e[roi & ~hud].mean()), 2)) for e in errors])
            if name == 'fixed' or name.startswith('moving'):
                assert errors[2][roi].max() <= 1
            if name == 'fixed':
                assert errors[1][hud].mean() > 100
            if name in ('pan', 'translucent'):
                assert errors[2][hud].mean() < errors[1][hud].mean() / 2
                assert errors[2][roi & ~hud].mean() <= errors[0][roi & ~hud].mean()
            if name == 'pan':
                assert np.array_equal(render(ctx, 2, a, b, dx, cut=True), a)


if __name__ == '__main__':
    main()
