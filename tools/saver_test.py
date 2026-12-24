"""python saver_test.py GLSLANG SPV WORK CLIP [OLD_SPV]: picture quality of the GPU saver on real middle frames, on a desktop GPU (docs/GPU_SAVER.md).

A and B go in, the frame between them is the truth. VRS is tried with the usual method, HUD protection and the finer method. Desktop GPUs have other tiles than phones, so the coarse drawing is imitated: a
compute shader made of engine/rate.comp and the synthesis takes every pixel at the centre of the block it would share.
OLD_SPV: shaders of an older version; with the option off the pictures have to be the same, bit by bit.
Prints one line per frame: clip, window, frame, variant, l1, mse, edge error, double %, flicker, shaded %, shows A (a cut)."""
from pathlib import Path
import shutil
import subprocess
import sys

import cv2
import numpy as np

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / 'motion'), str(ROOT / 'tools/npu')]
import mplan
import oracle_vk
from fallback_eval import LUMA, gradient, usable
from oracle import samples

OFFSETS = (.2, .5, .8)  # where in each tenth of the clip


def once(text, *pairs):
    for a, b in pairs:
        assert text.count(a) == 1, a
        text = text.replace(a, b)
    return text


def coarse(glslang, spv, out, show_rate=False):
    """A copy of spv whose last shader (synth, hud_synth, mid) draws like the engine with VRS, or paints the share of pixels it shades."""
    shutil.copytree(spv, out, dirs_exist_ok=True)
    rate = (ROOT / 'engine/rate.comp').read_text('utf-8')
    rate = rate[rate.index('const int TILE'):]
    rate = once(rate, ('void main() {\n    ivec2 g = ivec2(gl_GlobalInvocationID.xy);\n', 'uint rateOf(ivec2 g) {\n'),
                ('    if (any(greaterThanEqual(g, imageSize(O0)))) return;\n', ''),
                ('        imageStore(O0, g, uvec4(0u));\n        return;\n', '        return 0u;\n'),
                ('imageStore(O0, g, uvec4(ok.x ? 5u : ok.y ? 4u : ok.z ? 1u : 0u));', 'return ok.x ? 5u : ok.y ? 4u : ok.z ? 1u : 0u;'))
    shaders = ROOT / 'motion/shaders'
    for name, file, head in ('synth', 'synth', ''), ('hud_synth', 'synth', '#define HUD\n'), ('mid', 'mid', ''):
        last(glslang, shaders, out, name, file, head, rate.replace('pc.i[3].y == 1', str(name == 'mid').lower()), show_rate)
    return out


def last(glslang, shaders, out, name, file, head, rate, show_rate):
    synth = once((shaders / f'{file}.comp').read_text('utf-8'), ('void main() {', rate + 'void main() {'),
                 ('    vec2 uv = (vec2(g) + 0.5) / vec2(pc.i[0].xy);\n', '''    uint r = rateOf(g / TILE);
    ivec2 share = ivec2(1 << (r >> 2), 1 << (r & 3u));
    vec2 uv = (vec2(g / share * share) + 0.5 * vec2(share)) / vec2(pc.i[0].xy);
'''))
    if show_rate:
        synth = once(synth, ('    mediump vec3 c = synthesize(uv);\n', '    mediump vec3 c = vec3(1.0 / float(share.x * share.y));\n'))
    src = out / f'{name}_coarse.comp'
    src.write_text((shaders / 'common.glsl').read_text('utf-8').replace('#version 450\n', '#version 450\n' + head, 1) + '\n' + synth, 'utf-8')
    subprocess.run([glslang, '-V', '--target-env', 'vulkan1.1', '-S', 'comp', '-Os', '-o', str(out / f'{name}.spv'), str(src)], check=True, stdout=subprocess.DEVNULL)


def main():
    glslang, spv, work, clip = sys.argv[1], Path(sys.argv[2]), Path(sys.argv[3]), Path(sys.argv[4])
    vrs, share = coarse(glslang, spv, work / 'vrs'), coarse(glslang, spv, work / 'rate', True)
    variants = {'off': (spv, {}), 'search': (spv, mplan.SAVE), 'vrs': (vrs, {}), 'both': (vrs, mplan.SAVE),
                'hud': (spv, dict(hud=True)), 'hud+search': (spv, dict(hud=True, **mplan.SAVE)),
                'hud+vrs': (vrs, dict(hud=True)), 'fine': (spv, None), 'fine+vrs': (vrs, None), 'light': (spv, mplan.LIGHT)}
    if len(sys.argv) > 5:
        variants['old'] = Path(sys.argv[5]), {}
        variants['old-hud'] = Path(sys.argv[5]), dict(hud=True)
        variants['old-light'] = Path(sys.argv[5]), mplan.LIGHT
    hosts = {}
    for name, (d, k) in {**variants, 'rate': (share, {}), 'fine-rate': (share, None)}.items():
        hosts[name] = oracle_vk.Host(d)
        hosts[name].load(mplan.fine(1920, 1080) if k is None else mplan.build(1920, 1080, **k))
    cv2.setNumThreads(2)
    cap = cv2.VideoCapture(str(clip))
    length = int(cap.get(cv2.CAP_PROP_FRAME_COUNT))
    kernel = np.ones((3, 3), np.uint8)
    for w in range(10 * len(OFFSETS)):
        for h in hosts.values():
            h.reset()
        frames = samples(cap, int(length * (w // len(OFFSETS) + OFFSETS[w % len(OFFSETS)]) / 10))
        a, before, steady = next(frames), {}, None
        for j in range(4):
            t, b = next(frames), next(frames)
            raw = {k: h.run(a, b) for k, h in hosts.items()}
            for k in ('', '-hud', '-light'):
                if 'old' + k in raw:
                    assert np.array_equal(raw['old' + k], raw[k[1:] or 'off']), 'the picture changed with the option off'
            shaded, finer = (100 * raw.pop(k)[..., 0].mean() / 255 for k in ('rate', 'fine-rate'))
            truth = t[..., :3].astype(np.float32)
            yt = truth @ LUMA
            if j >= 2 and usable(a, t, b):
                ya, yb = (x[..., :3] @ LUMA for x in (a, b))
                mean, g = .5 * (ya + yb), gradient(yt)
                edge = (cv2.dilate(yt, kernel) - cv2.erode(yt, kernel) >= 24) & (np.abs(ya - yb) >= 12)
                calm = (np.abs(ya - yb) < 8) & (np.abs(yt - steady) < 8)
            else:
                edge = None
            for k in variants:
                if k.startswith('old'):
                    continue
                o = raw[k][..., :3].astype(np.float32)
                e = o @ LUMA - yt
                if edge is not None:
                    two = (np.abs(mean - yt) > 12) & (np.abs(e) > 12) & (np.abs(e + yt - mean) < .5 * np.abs(mean - yt))
                    row = (np.abs(o - truth).mean(), ((o - truth) ** 2).mean(), np.abs(o - truth).mean(-1)[edge].mean() if edge.any() else 0,
                           100 * two.mean(), np.abs(e - before[k])[calm].mean() if calm.any() else -1,
                           finer if k == 'fine+vrs' else shaded if 'vrs' in k or k == 'both' else 100, int(np.array_equal(raw[k][..., :3], a[..., :3])))
                    print(clip.stem, w, j, k, *(round(float(x), 4) for x in row), sep=',', flush=True)
                before[k] = e
            a, steady = b, yt
    for h in hosts.values():
        h.close()


if __name__ == '__main__':
    main()
