"""Optional desktop GPU smoke test: pip install moderngl, then python motion/check_synth.py."""
from pathlib import Path
import struct

import moderngl

ctx = moderngl.create_standalone_context(require=450)
src = Path(__file__).parent / 'shaders'
# Use OpenGL bindings for the same compute shader body and 128-byte parameter block.
code = (src / 'common.glsl').read_text() + '\n' + (src / 'synth.comp').read_text()
shader = ctx.compute_shader(code.replace('set = 0, ', '').replace('push_constant', 'std140, binding = 0'))
params = ctx.buffer(reserve=128)
params.bind_to_uniform_block(0)
a, b = ctx.texture((8, 8), 4), ctx.texture((8, 8), 4)
field, cut = ctx.texture((1, 1), 4, dtype='f4'), ctx.texture((1, 1), 4, dtype='f4')
for unit, tex in enumerate((a, b, field, cut)):
    tex.repeat_x = tex.repeat_y = False
    tex.use(unit)
out = ctx.texture((8, 8), 4)
out.bind_to_image(4, read=False)
a.write(bytes([40, 40, 40, 255]) * 64)
b.write(bytes([200, 200, 200, 255]) * 64)


def render(dx, dy, scene=0, cost=0, soft=2):
    field.write(struct.pack('4f', dx, dy, cost, 0))
    cut.write(struct.pack('4f', scene, 0, 0, 0))
    params.write(struct.pack('16i16f', 8, 8, 0, 1, 1, *([0] * 11),
                             1, 1, 1/8, 1/8, 1, 1, .06, .6, .4, .001, 0, .1, 0, soft, .75, 0))
    shader.run()
    ctx.memory_barrier()
    return out.read()[::4]


assert render(2, 0, scene=1) == bytes([40] * 64)
assert render(0, 0) == render(2, 0, cost=1) == bytes([120] * 64)
row = bytes([200, 200, 120, 120, 120, 120, 40, 40])
assert render(2, 0) == render(2, 0, soft=0) == row * 8
assert render(-2, 0) == row[::-1] * 8
assert render(0, 2) == bytes(v for v in row for _ in range(8))
# Cell 0 in A maps to cell 1 in B and back. The other two endpoints lack a match.
code = (src / 'common.glsl').read_text() + '\n' + (src / 'occl.comp').read_text()
occl = ctx.compute_shader(code.replace('set = 0, ', '').replace('push_constant', 'std140, binding = 0'))
forward, backward, mask = [ctx.texture((2, 1), 4, dtype='f2') for _ in range(3)]
for tex in (forward, backward, mask):
    tex.repeat_x = tex.repeat_y = False
forward.write(struct.pack('8e', 8, 0, 0, 0, 0, 0, 0, 0))
backward.write(struct.pack('8e', 0, 0, 0, 0, -8, 0, 0, 0))
for scene in (0, 1):
    cut.write(struct.pack('4f', scene, 0, 0, 0))
    forward.use(0)
    backward.use(1)
    cut.use(2)
    mask.bind_to_image(4, read=False)
    params.write(struct.pack('16i16f', 2, 1, 1, *([0] * 13), 8, 1, 1, *([0] * 13)))
    occl.run()
    ctx.memory_barrier()
    assert struct.unpack('8e', mask.read()) == (0, 1, scene, 0, 1, 0, scene, 0)
    for unit, tex in enumerate((a, b, field, mask)):
        tex.use(unit)
    field.write(bytes(16))
    out.bind_to_image(4, read=False)
    params.write(struct.pack('16i16f', 8, 8, 1, 1, 1, *([0] * 11),
                             1, 1, 1/8, 1/8, 1, 1, .06, .6, .4, .001, 0, .1, 0, 2, .75, 0))
    shader.run()
    ctx.memory_barrier()
    pixels = out.read()[::4]
    assert pixels[0] == 40 and pixels[7] == (40 if scene else 200)
print('synthesis ok', ctx.info['GL_RENDERER'])
