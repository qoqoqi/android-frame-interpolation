"""Replay gameplay to compare fixed-budget tile selectors and an N=6 search proxy."""
import argparse
from contextlib import ExitStack
import csv
import hashlib
from pathlib import Path
import sys

import cv2
import numpy as np

import oracle


TILE = 12
BUDGETS = (10, 20, 40)


def ranked(score, center):
    # Prefer central tiles on ties, including flat areas.
    return np.lexsort((-center.ravel(), -score.astype(np.float64).ravel()))


def scores(a, b):
    gray = [cv2.cvtColor(image, cv2.COLOR_RGBA2GRAY) for image in (a, b)]
    change = cv2.absdiff(*gray)
    edges = np.maximum(*(cv2.morphologyEx(g, cv2.MORPH_GRADIENT, np.ones((3, 3), np.uint8))
                         for g in gray))
    y, x = np.indices(change.shape, dtype=np.float32)
    center = -(((x + .5) / change.shape[1] - .5)**2 + ((y + .5) / change.shape[0] - .5)**2)
    return dict(center=center, change=change, edge=change.astype(np.float32) * edges)


def cost(image, truth):
    d = cv2.absdiff(image, truth)
    return oracle.block_sum(d[:, :, 0].astype(np.uint16) + d[:, :, 1] + d[:, :, 2], TILE)


def measure(a, b, outputs, truth):
    engine, wa, wb, dense = outputs
    # No middle frame or warp output is needed for these rankings.
    small = [cv2.resize(i, (160, 90), interpolation=cv2.INTER_AREA) for i in (a, b)]
    maps = scores(*small)
    base = cost(engine, truth)
    delta = base - cost(dense, truth)
    best = base.copy()
    for img in (a, b, cv2.addWeighted(a, .5, b, .5, 0), wa, wb):
        np.minimum(best, cost(img, truth), out=best)
    gain = base - best
    row = dict(engine=base.sum(), six_gain=gain.sum(), dense_gain=delta.sum())
    for name, score in dict(**maps, oracle=gain, error=base).items():
        order = ranked(score, maps['center'])
        for pct in BUDGETS:
            idx = order[:base.size * pct // 100]
            row[f'{name}_{pct}_gain'] = gain.ravel()[idx].sum()
            if name in maps:
                row[f'{name}_{pct}_dense'] = delta.ravel()[idx].sum()
            if name == 'error':
                row[f'error_{pct}_mass'] = base.ravel()[idx].sum()
    return row


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('clips', type=Path)
    parser.add_argument('out', type=Path)
    parser.add_argument('--glslang', default='glslangValidator')
    parser.add_argument('--validator', default='spirv-val')
    args = parser.parse_args()
    sys.path.insert(0, str(oracle.ROOT / 'motion'))
    import mplan
    import oracle_vk

    cv2.setNumThreads(4)
    oracle.build(args.out, args.glslang, args.validator)
    with ExitStack() as stack:
        hosts = []
        for name, kwargs in [('engine', {}), ('wa', {}), ('wb', {}),
                             ('engine', dict(N=6, packed=False))]:
            host = oracle_vk.Host(args.out / name)
            host.load(mplan.build(1920, 1080, **kwargs))
            stack.callback(host.close)
            hosts.append(host)
        print(hosts[0].name, flush=True)
        stream = stack.enter_context((args.out / 'roi.csv').open('w', newline=''))
        writer = None
        for source in oracle.SOURCES:
            path = args.clips / (source + '.mp4')
            with path.open('rb') as video:
                digest = hashlib.file_digest(video, 'sha256').hexdigest()
            cap = cv2.VideoCapture(str(path))
            try:
                if not 59 < cap.get(cv2.CAP_PROP_FPS) < 61:
                    raise ValueError(path)
                length = int(cap.get(cv2.CAP_PROP_FRAME_COUNT))
                for window in range(6):
                    center = int(length * (window + .5) / 6)
                    for host in hosts:
                        host.reset()
                    frames = oracle.samples(cap, center)
                    a = next(frames)
                    for j in range(6):
                        truth, b = next(frames), next(frames)
                        outputs = [host.run(a, b) for host in hosts]
                        if j >= 2:
                            row = dict(source=source, sha256=digest, window=window,
                                       middle=center + 2*(j-2))
                            row.update(measure(a, b, outputs, truth))
                            if writer is None:
                                writer = csv.DictWriter(stream, fieldnames=row, lineterminator='\n')
                                writer.writeheader()
                            writer.writerow(row)
                        a = b
            finally:
                cap.release()
            stream.flush()
            print(source, flush=True)


if __name__ == '__main__':
    main()
