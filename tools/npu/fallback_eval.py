"""Compare two builds of the engine on real middle frames: python fallback_eval.py OLD_SPV NEW_SPV CLIP... [--hud] [--light]

A and B go in, the frame between them is the truth. Repeated frames and cuts are left out.
l1      mean RGB error                    edge   error of the brightness gradient (blur and torn outlines)
double  % of the picture that is wrong and closer to the plain mean of A and B than to the truth
flicker change of the error from one interpolated frame to the next where the picture is steady
apart   % of the picture the two builds make differently, and by how much at most
"""
import argparse
from pathlib import Path
import sys

import cv2
import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'motion'))
import mplan
import oracle_vk
from oracle import samples

LUMA = np.array([.299, .587, .114], np.float32)
KEYS = ('l1', 'edge', 'double', 'flicker')


def gradient(y):
    return np.stack([cv2.Sobel(y, cv2.CV_32F, 1, 0), cv2.Sobel(y, cv2.CV_32F, 0, 1)]) / 4


def usable(a, t, b):
    d = [np.abs(x[::6, ::6, :3].astype(np.int16) - t[::6, ::6, :3]).mean() for x in (a, b)]
    return min(d) >= 1 and max(d) <= 4 * min(d) and max(d) < 45


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('old', type=Path)
    parser.add_argument('new', type=Path)
    parser.add_argument('clips', type=Path, nargs='+')
    parser.add_argument('--windows', type=int, default=12)
    parser.add_argument('--hud', action='store_true')
    parser.add_argument('--light', action='store_true')
    args = parser.parse_args()
    cv2.setNumThreads(4)
    hosts = [oracle_vk.Host(d) for d in (args.old, args.new)]
    for h in hosts:
        h.load(mplan.build(1920, 1080, hud=args.hud, light=args.light))
    print('clip,frames,' + ','.join(f'{k}_old,{k}_new' for k in KEYS) + ',apart,most')
    for path in args.clips:
        cap = cv2.VideoCapture(str(path))
        length = int(cap.get(cv2.CAP_PROP_FRAME_COUNT))
        rows, apart, most = [], [], 0
        for w in range(args.windows):
            for h in hosts:
                h.reset()
            frames = samples(cap, int(length * (w + .5) / args.windows))
            a, before, steady = next(frames), [None, None], None
            for j in range(6):
                t, b = next(frames), next(frames)
                out = [h.run(a, b)[..., :3].astype(np.float32) for h in hosts]
                ya, yt, yb = (x[..., :3] @ LUMA for x in (a, t, b))
                errors = [o @ LUMA - yt for o in out]
                if j >= 2 and usable(a, t, b):
                    mean, g = .5 * (ya + yb), gradient(yt)
                    calm = (np.abs(ya - yb) < 8) & (np.abs(yt - steady) < 8)
                    row = []
                    for o, e, p in zip(out, errors, before):
                        two = (np.abs(mean - yt) > 12) & (np.abs(e) > 12) & (np.abs(e + yt - mean) < .5 * np.abs(mean - yt))
                        row.append([np.abs(o - t[..., :3]).mean(), np.abs(gradient(o @ LUMA) - g).sum(0).mean(),
                                    100 * two.mean(), np.abs(e - p)[calm].mean() if calm.any() else np.nan])
                    rows.append(row)
                    d = np.abs(out[0] - out[1]).max(-1)
                    apart.append(100 * (d > 0).mean())
                    most = max(most, int(d.max()))
                a, before, steady = b, errors, yt
        cap.release()
        if rows:
            m = np.nanmean(np.array(rows), 0)
            print(f'{path.stem},{len(rows)},' + ','.join(f'{m[0][k]:.3f},{m[1][k]:.3f}' for k in range(4))
                  + f',{np.mean(apart):.1f},{most}', flush=True)
    for h in hosts:
        h.close()


if __name__ == '__main__':
    main()
