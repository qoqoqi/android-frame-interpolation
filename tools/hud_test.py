"""GPU checks for HUD detection and synthesis. Requires numpy and moderngl (OpenGL 4.5)."""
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

    def test_grid_alignment(self):
        for w, h in [(2412, 1084), (2208, 1768), (1084, 2412), (1920, 1080), (3840, 2160)]:
            plan = mplan.build(w, h, hud=True)
            ops = {op.kernel: op for op in plan.ops if isinstance(op, mplan.Dispatch)}
            grow, synth = ops['hud_grow'], ops['hud_synth']
            for axis in (0, 1):
                analysis = ops['hud_stroke'].i[axis]
                self.assertAlmostEqual(synth.f[4+axis] * grow.i[axis] * 4, analysis)
                self.assertAlmostEqual(grow.f[axis] * synth.f[4+axis], synth.f[axis])

    def test_synthesis(self):
        ctx = moderngl.create_standalone_context(require=450)
        shaders = MOTION / 'shaders'
        source = (shaders / 'common.glsl').read_text() + '\n#define HUD\n' + (shaders / 'synth.comp').read_text()
        program = ctx.compute_shader(source.replace('set = 0, ', '').replace('push_constant', 'std140, binding = 0'))
        size = (32, 16)
        op = next(op for op in mplan.build(*size, hud=True).ops if getattr(op, 'kernel', '') == 'hud_synth')
        data = bytearray(128)
        struct.pack_into('6i', data, 0, *op.i)
        struct.pack_into('16f', data, 64, *op.f)
        params = ctx.buffer(data)
        params.bind_to_uniform_block(0)
        out = ctx.texture(size, 4, dtype='f1')
        out.bind_to_image(4)
        a = np.zeros((16, 32, 4), np.uint8)
        b = a.copy()
        a[12, 10] = b[12, 10] = 255  # fixed pixel for padded-grid alignment
        a[12, 16] = 255  # outgoing caption
        a[4, 16] = b[4, 16] = 255  # single-pixel sight before confidence builds
        b[4, 19] = 128
        # No contrast at the first diagonal probe, but a clear edge to the left.
        a[5:7, 17:19] = b[5:7, 17:19] = 255
        # A moving silhouette with a large disagreement between warped samples.
        a[8, 24] = 255
        b[8, 27] = 128
        field = ctx.texture((1, 1), 4, struct.pack('4f', 1., 0., .35, 1.), dtype='f4')
        masks = ctx.texture((1, 1), 4, dtype='f4')
        inputs = [ctx.texture(size, 4, img.tobytes()) for img in (a, b)] + [field, masks]
        for unit, tex in enumerate(inputs):
            tex.repeat_x = tex.repeat_y = False
            tex.use(unit)

        def render(mask, caption, support=0.):
            masks.write(struct.pack('4f', 0., mask, support, caption))
            program.run(4, 2)
            ctx.memory_barrier()
            return np.frombuffer(out.read(), np.uint8).reshape(16, 32, 4)

        self.assertEqual(render(1, 1)[12, 16, 0], 255)
        # A changing pixel on a stationary background must not become a second silhouette.
        self.assertEqual(render(1, 0)[12, 16, 0], render(0, 0)[12, 16, 0])
        self.assertAlmostEqual(int(render(1, 0, 1.)[12, 16, 0]), 128, delta=1)
        self.assertEqual(render(0, 0)[4, 16, 0], 255)
        self.assertEqual(render(1, 0)[8, 24, 0], render(0, 0)[8, 24, 0])
        self.assertAlmostEqual(int(render(1, 0, .1)[8, 24, 0]), 128, delta=1)
        self.assertLess(int(render(1, 0, .1)[12, 16, 0]), 20)

        # On the padded two-row mask the fixed pixel is just above the
        # midpoint. Sampling pos directly would blend only the empty row.
        mask_data = np.zeros((2, 3, 4), np.float32)
        mask_data[0, :, 1] = 1
        padded = ctx.texture((3, 2), 4, mask_data.tobytes(), dtype='f4')
        padded.use(3)
        program.run(4, 2)
        ctx.memory_barrier()
        value = np.frombuffer(out.read(), np.uint8).reshape(16, 32, 4)[12, 10, 0]
        v = 12.5 / 16 * op.f[5]
        self.assertAlmostEqual(int(value), 255 * (1.5 - 2*v), delta=1)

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
            params.write(struct.pack("2f", 1., .9), offset=64)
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
        text = ctx.texture((8, 5), 4, bytes(8*5*16), dtype='f4')
        field = ctx.texture((8, 5), 4, bytes(8*5*16), dtype='f4')

        def coverage(x, y):
            run(0, [x, y, cut, field], history)
            run(1, [history], reduced)
            run(2, [reduced, cut, text], mask)
            return np.frombuffer(mask.read(), np.float16).reshape(9, 16, 4)

        self.assertEqual(coverage(a, b)[:, :, 1].max(), 0)
        confidence = round(.18*255)
        for _ in range(8):
            result = coverage(b, a) if _ % 2 else coverage(a, b)
            confidence = round(.82*confidence + .18*255)
        state = np.frombuffer(history.read(), np.uint8).reshape(36, 64, 4)
        self.assertEqual(state[16, 28, 0], confidence)
        self.assertGreater(result[4, 8, 1], .95)
        self.assertEqual(result[4, 0, 1], 0)
        self.assertEqual(result[:, :, 2].max(), 0)
        # Only the first cut texel contains the global zero-motion cost.
        moving = np.zeros((5, 8, 4), np.uint8)
        moving[0, 0, 2] = 32
        cut.write(moving.tobytes())
        result = coverage(a, b)
        self.assertGreater(result[4, 8, 2], .9)
        self.assertAlmostEqual(float(result[4, 0, 2]), .1, delta=.001)
        self.assertEqual(coverage(a, a)[:, :, 1].max(), 0)
        flags = np.zeros((5, 8, 4), np.uint8)
        flags[0, 0, 0] = flags[0, 0, 3] = 255
        flags[3, :, 3] = 255
        cut.write(flags.tobytes())
        result = coverage(a, b)
        self.assertFalse(any(history.read()))
        self.assertAlmostEqual(float(result[6, 8, 3]), .75, delta=.01)
        np.testing.assert_array_equal(result[0, 0], [1, 0, 0, 1])


if __name__ == '__main__':
    unittest.main()
