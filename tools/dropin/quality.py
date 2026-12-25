"""python quality.py SPV CLIP NAME=FILE.dll ...: a drop-in file against our own engine on real middle frames, on a desktop GPU.

FILE may also be an installed Lossless.dll of your own: it is only read and run here, nothing of it is written anywhere.
SPV: shaders of the engine (motion/build_shaders.py). A and B go in, the frame between them is the truth.
Prints one line per frame: clip, window, frame, variant, l1, mse, edge error, double %, flicker, shows A (a cut), gpu ms."""
from pathlib import Path
import os
import sys

import cv2
import numpy as np

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / 'motion'), str(ROOT / 'tools/npu'), str(Path(__file__).resolve().parent)]
import chain
import mplan
import oracle_vk
from fallback_eval import LUMA, gradient, usable
from oracle import samples

OFFSETS = (.2, .5, .8)


def main():
    spv, clip = Path(sys.argv[1]), Path(sys.argv[2])
    hosts = {}
    for name, k in {'engine': mplan.build(1920, 1080), 'engine-hud': mplan.build(1920, 1080, hud=True), 'fine': mplan.fine(1920, 1080)}.items():
        hosts[name] = oracle_vk.Host(spv)
        hosts[name].load(k)
    for x in sys.argv[3:]:
        name, file = x.split('=')  # NAME=FILE@quality: the graph of the quality setting
        hosts[name] = chain.Chain(Path(file.removesuffix('@quality')).read_bytes(), quality=file.endswith('@quality'))
    cv2.setNumThreads(2)
    cap = cv2.VideoCapture(str(clip))
    length = int(cap.get(cv2.CAP_PROP_FRAME_COUNT))
    kernel = np.ones((3, 3), np.uint8)
    for w in range(int(os.environ.get('FROM', 0)), 10 * len(OFFSETS), int(os.environ.get('EVERY', 1))):  # EVERY=4: a quick look, or a part of the whole
        for h in hosts.values(): h.reset()
        frames = samples(cap, int(length * (w // len(OFFSETS) + OFFSETS[w % len(OFFSETS)]) / 10))
        a, before, steady = next(frames), {}, None
        for j in range(4):
            t, b = next(frames), next(frames)
            raw = {k: h.run(a, b) for k, h in hosts.items()}
            truth = t[..., :3].astype(np.float32)
            yt = truth @ LUMA
            good = j >= 2 and usable(a, t, b)
            if good:
                ya, yb = (x[..., :3] @ LUMA for x in (a, b))
                mean = .5 * (ya + yb)
                edge = (cv2.dilate(yt, kernel) - cv2.erode(yt, kernel) >= 24) & (np.abs(ya - yb) >= 12)
                calm = (np.abs(ya - yb) < 8) & (np.abs(yt - steady) < 8)
            for k, o in raw.items():
                o = o[..., :3].astype(np.float32)
                e = o @ LUMA - yt
                if good:
                    two = (np.abs(mean - yt) > 12) & (np.abs(e) > 12) & (np.abs(e + yt - mean) < .5 * np.abs(mean - yt))
                    row = (np.abs(o - truth).mean(), ((o - truth) ** 2).mean(), np.abs(o - truth).mean(-1)[edge].mean() if edge.any() else 0,
                           100 * two.mean(), np.abs(e - before[k])[calm].mean() if calm.any() else -1, int(np.array_equal(raw[k][..., :3], a[..., :3])),
                           getattr(hosts[k], 'ms', 0))
                    print(clip.stem, w, j, k, *(round(float(x), 4) for x in row), sep=',', flush=True)
                before[k] = e
            a, steady = b, yt
    for h in hosts.values(): h.close()


if __name__ == '__main__':
    main()
