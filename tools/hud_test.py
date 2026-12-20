"""GPU checks for the three HUD passes. Requires numpy and moderngl (OpenGL 4.5)."""
from pathlib import Path
import struct
import sys
import unittest

import moderngl
import numpy as np

MOTION = Path(__file__).resolve().parents[1] / "motion"
sys.path.insert(0, str(MOTION))
import mplan


class HudTest(unittest.TestCase):
    def test_opt_in_only(self):
        for light in (False, True):
            plan = mplan.build(1919, 1079, light=light)
            self.assertEqual(plan, mplan.build(1919, 1079, light=light, hud=False))
            self.assertFalse(any(getattr(op, 'kernel', '').startswith('hud_') for op in plan.ops))
            if light:
                self.assertEqual(plan, mplan.build(1919, 1079, light=True, hud=True))

    def test_strokes(self):
        ctx = moderngl.create_standalone_context(require=450)
        shaders = MOTION / 'shaders'
        programs = []
        for name in ('hud_stroke', 'hud_reduce', 'hud_grow'):
            source = (shaders / 'common.glsl').read_text() + '\n' + (shaders / (name + '.comp')).read_text()
            source = source.replace('set=0,', '').replace('set = 0, ', '')
            programs.append(ctx.compute_shader(source.replace('push_constant', 'std140, binding = 0')))
        params = ctx.buffer(reserve=128)
        params.bind_to_uniform_block(0)

        def run(index, inputs, out):
            for unit, tex in enumerate(inputs):
                tex.repeat_x = tex.repeat_y = False
                tex.use(unit)
            params.write(struct.pack('2i', *out.size))
            out.bind_to_image(4)
            programs[index].run(*[(n+7)//8 for n in out.size])
            ctx.memory_barrier()

        # Two thin fixed strokes over a changing background.
        def frame(level):
            x = np.full((36, 64), level, dtype='f4')
            x[10:26, 28:30] = x[10:26, 34:36] = 1
            return ctx.texture((64, 36), 1, x.tobytes(), dtype='f4')

        a, b = frame(.1), frame(.2)
        cut = ctx.texture((8, 5), 4, bytes(8*5*4), dtype='f1')
        history = ctx.texture((64, 36), 4, bytes(64*36*4), dtype='f1')
        reduced = ctx.texture((16, 9), 4, dtype='f1')
        mask = ctx.texture((16, 9), 4, dtype='f2')

        def coverage(x, y):
            run(0, [x, y, cut], history)
            run(1, [history], reduced)
            run(2, [reduced, cut], mask)
            return np.frombuffer(mask.read(), np.float16).reshape(9, 16, 4)

        self.assertEqual(coverage(a, b)[:, :, 1].max(), 0)
        confidence = round(.18*255)
        for _ in range(8):
            result = coverage(a, b)
            confidence = round(.82*confidence + .18*255)
        state = np.frombuffer(history.read(), np.uint8).reshape(36, 64, 4)
        self.assertEqual(state[16, 28, 0], confidence)
        self.assertGreater(result[4, 8, 1], .95)
        self.assertEqual(result[4, 0, 1], 0)
        self.assertEqual(coverage(a, a)[:, :, 1].max(), 0)
        cut.write(bytes([255, 0, 0, 255]) * 40)
        result = coverage(a, b)
        self.assertFalse(any(history.read()))
        np.testing.assert_array_equal(result[0, 0], [1, 0, 0, 1])


if __name__ == '__main__':
    unittest.main()
