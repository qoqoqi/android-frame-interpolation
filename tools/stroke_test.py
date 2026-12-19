"""Run the real synthesis kernel on Android with a known motion field.

python tools/stroke_test.py path/to/fg_img_host path/to/spv/synth.spv
Requires adb (ANDROID_SERIAL if needed), glslang, numpy and Pillow.
"""
import argparse
from pathlib import Path
import re
import subprocess
import sys
import tempfile

import numpy as np

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'motion'))
import device
import mplan as M

W, H = 64, 16


def inputs():
    a, b = np.zeros((2, H, W), dtype=np.uint8)
    # Left/right border, moving stroke, fixed white/dark strokes, changing glyph.
    a[:, 3] = b[:, 4] = 255
    a[:, 6:8], b[:, 12:14] = 255, 200
    a[:, 20] = b[:, 20] = 255
    b[:, 23] = 128
    a[:, 26:36] = b[:, 26:36] = 255
    a[:, 31] = b[:, 31] = 0
    b[:, 34] = 128
    # Changing glyph with a nearby shared edge must not be treated as static.
    a[:, 42], b[:, 42], b[:, 45] = 255, 64, 150
    # Opposite contrast signs at the same offset are not a shared edge.
    a[:, 50] = b[:, 50] = 128
    a[:, 48:50], b[:, 48:50] = 255, 0
    a[:, 51:53], b[:, 51:53] = 255, 0
    a[:, 47], b[:, 53] = 64, 16
    a[:, 59] = b[:, 60] = 255
    # Same scene played backwards on the lower half.
    a[8:], b[8:] = b[:8], a[:8]
    return a, b


def plan(light):
    p = M.build(W, H, light=light)
    synth = next(o for o in p.ops if isinstance(o, M.Dispatch) and o.kernel == 'synth')
    synth.tex = [0, 1, 3, 4]
    synth.f[:4] = [1, 1, 1/W, 1/H]
    # The host clears image 4 (no cut). Only the temporary test bundle replaces keep.
    field = M.Dispatch('keep', W, H, [0], 3, [W, H])
    return M.Plan(W, H, p.images[:3] + [(M.RGBA16F, W, H), (M.RGBA16F, 1, 1)],
                  [field, M.Mark('field'), synth, M.Mark('synthesis')])


def adb(*args):
    return subprocess.check_output(['adb', *map(str, args)], timeout=30, text=True).strip()


def run(host, shader, tmp):
    field = tmp / 'field.comp'
    field.write_text((ROOT / 'motion/shaders/common.glsl').read_text() + """
layout(set = 0, binding = 4, rgba16f) uniform writeonly image2D result;
void main() {
    ivec2 g = ivec2(gl_GlobalInvocationID.xy);
    imageStore(result, g, vec4(g.y < pc.i[0].y / 2 ? 3.0 : -3.0, 0, 0, 0));
}
""")
    subprocess.run(['glslang', '-V', '-o', tmp / 'keep.spv', field], check=True)
    for name, image in zip('AB', inputs()):
        rgba = np.repeat(image[:, :, None], 4, axis=2)
        rgba[:, :, 3] = 255
        rgba.tofile(tmp / (name + '.rgba'))
    for light, name in enumerate(('normal', 'light')):
        (tmp / name).write_bytes(device.encode(plan(bool(light))))
    remote = adb('shell', 'mktemp -d /data/local/tmp/stroke.XXXXXXXX')
    if not re.fullmatch(r'/data/local/tmp/stroke\.[a-zA-Z0-9]{8}', remote):
        raise RuntimeError(remote)
    try:
        adb('push', host, remote + '/host')
        adb('push', shader, remote + '/synth.spv')
        adb('push', *tmp.iterdir(), remote + '/')
        adb('shell', f'cd {remote} && chmod 755 host && ./host --spv . --repeat 2 . normal light')
        failures = []
        for name in ('normal', 'light'):
            adb('pull', remote + '/out_' + name + '.rgba', tmp / 'out')
            image = np.fromfile(tmp / 'out', np.uint8).reshape(H, W, 4)
            values = image[[4, 12], :, 0][:, [1, 9, 20, 31, 42, 50, 62]]
            print(name, 'border, moving, white, dark, changed, polarity, border', values.tolist())
            if np.max(np.abs(values.astype(int) - [255, 228, 255, 0, 75, 40, 255])) > 2:
                failures.append(name)
        if failures:
            raise AssertionError('stroke regression: ' + ', '.join(failures))
    finally:
        adb('shell', f'rm -f {remote}/* && rmdir {remote}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('host', type=Path)
    parser.add_argument('shader', type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as d:
        run(args.host, args.shader, Path(d))
