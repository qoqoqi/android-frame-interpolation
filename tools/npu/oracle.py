"""Perfect candidate selection on real middle frames. No training or NPU inference."""
import argparse
import csv
import hashlib
from pathlib import Path
import shutil
import subprocess
import sys

import cv2
import numpy as np

ROOT = Path(__file__).resolve().parents[2]
SOURCES = ('3vi6o5', '50ouyb', 'b2s5lv', 'c9yvn0', 'dtb7wc', 'dwc614', 'f5toxl', 'i9z3pe')
# Hand-marked character neighborhoods in 224x126 previews, zero-based windows.
# Includes nearby scenery. These are not semantic segmentation masks.
BOXES = {
    ('50ouyb', 1): (54, 37, 157, 126),
    ('50ouyb', 2): (84, 25, 148, 122),
    ('50ouyb', 3): (84, 25, 148, 122),
    ('b2s5lv', 1): (124, 15, 165, 69),
    ('b2s5lv', 3): (100, 24, 145, 93),
    ('dtb7wc', 0): (48, 32, 94, 90),
    ('dtb7wc', 2): (89, 28, 135, 88),
    ('dwc614', 0): (75, 20, 159, 114),
    ('dwc614', 1): (13, 5, 145, 126),
    ('dwc614', 3): (96, 17, 148, 99),
    ('dwc614', 5): (17, 14, 85, 91),
    ('f5toxl', 0): (113, 37, 157, 97),
    ('f5toxl', 1): (91, 45, 147, 104),
    ('f5toxl', 2): (79, 31, 132, 106),
    ('f5toxl', 3): (120, 19, 174, 99),
    ('f5toxl', 4): (99, 20, 157, 118),
    ('f5toxl', 5): (99, 20, 160, 117),
}
CANDIDATES = ('engine', 'a', 'b', 'mean', 'wa', 'wb')
SETS = {'still': (0, 1, 2, 3), 'warp': (0, 4, 5), 'four': (0, 3, 4, 5), 'six': tuple(range(6))}


def block_sum(image, size):
    # RGB absolute errors are integers <= 765. Integral sums fit exactly in float64.
    i = cv2.integral(image.astype(np.float32), sdepth=cv2.CV_64F)[::size, ::size]
    return (i[1:, 1:] + i[:-1, :-1] - i[:-1, 1:] - i[1:, :-1]).astype(np.int32)


def choose(costs, ids):
    subset = costs[list(ids)]
    return np.asarray(ids)[subset.argmin(axis=0)]


def evaluate(rgb, truth, box=None):
    h, w = truth.shape[:2]
    assert (h, w) == (1080, 1920)
    # Full RGB L1. Alpha is ignored.
    errors = []
    for image in rgb:
        d = cv2.absdiff(image, truth)
        errors.append(d[:, :, 0].astype(np.uint16) + d[:, :, 1] + d[:, :, 2])
    errors = np.stack(errors)
    gray = [cv2.cvtColor(im, cv2.COLOR_RGBA2GRAY) for im in (rgb[1], rgb[2], truth)]
    change = cv2.absdiff(gray[0], gray[1])
    edge = cv2.morphologyEx(gray[2], cv2.MORPH_GRADIENT, np.ones((3, 3), np.uint8)) >= 24
    moving = edge & (change >= 12)
    char = np.zeros_like(moving)
    if box:
        x0, y0, x1, y1 = (round(v * w / 224) for v in box)
        char[y0:y1, x0:x1] = moving[y0:y1, x0:x1]
    masks = {'moving': moving, 'character': char}
    row = {'pixels': h*w, 'moving_pixels': int(moving.sum()), 'character_pixels': int(char.sum()),
           'ab_change': int(change.sum())}

    def record(name, err):
        row[name] = int(err.sum())
        for key, mask in masks.items():
            row[key + '_' + name] = int(err[mask].sum())

    row['a'], row['b'] = int(errors[1].sum()), int(errors[2].sum())
    record('engine', errors[0])
    record('mean', errors[3])
    record('pixel', errors.min(axis=0))
    for size in (24, 12, 6):
        costs = np.stack([block_sum(e, size) for e in errors])
        if size != 12:
            row['grid' + str(w // size)] = int(costs.min(axis=0).sum())
            continue
        for name, ids in SETS.items():
            # Score regions under the SAME full-cell decision, never reselect on the mask.
            sel = choose(costs, ids)
            if name == 'six':
                for i, count in enumerate(np.bincount(sel.ravel(), minlength=6)):
                    row['cells_' + CANDIDATES[i]] = int(count)
            record(name, np.take_along_axis(errors, sel.astype(np.uint8).repeat(size, 0).repeat(size, 1)[None], axis=0)[0])
    return row


def build(out, glslang, validator):
    base = out / 'engine'
    subprocess.run([sys.executable, str(ROOT/'motion/build_shaders.py'), glslang, str(base), validator],
                   check=True, stdout=subprocess.DEVNULL)
    shaders = ROOT / 'motion/shaders'
    code = (shaders/'common.glsl').read_text() + '\n' + (shaders/'synth.comp').read_text()
    marker = 'wb = textureLod(T1, ub, 0.0).rgb;'
    if code.count(marker) != 1:
        raise RuntimeError('Review warp instrumentation against current synth.comp')
    for name in ('wa', 'wb'):
        dst = out / name
        shutil.copytree(base, dst, dirs_exist_ok=True)
        src = dst / 'synth.comp'
        src.write_text(code.replace(marker, marker + '\n    return ' + name + ';'))
        subprocess.run([glslang, '-V', '--target-env', 'vulkan1.1', '-Os', '-o',
                        str(dst/'synth.spv'), str(src)], check=True, stdout=subprocess.DEVNULL)
        subprocess.run([validator, '--target-env', 'vulkan1.1', str(dst/'synth.spv')], check=True)


def samples(cap, center):
    cap.set(cv2.CAP_PROP_POS_FRAMES, center - 5)
    for i in range(center - 5, center + 8):
        ok, frame = cap.read()
        if not ok or round(cap.get(cv2.CAP_PROP_POS_FRAMES)) != i + 1:
            raise ValueError(f'Unexpected decode position at frame {i}')
        frame = cv2.resize(frame, (1920, 1080), interpolation=cv2.INTER_AREA)
        yield cv2.cvtColor(frame, cv2.COLOR_BGR2RGBA)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('clips', type=Path)
    parser.add_argument('out', type=Path)

    parser.add_argument('--glslang', default='glslangValidator')
    parser.add_argument('--validator', default='spirv-val')
    args = parser.parse_args()
    sys.path.insert(0, str(ROOT/'motion'))
    import mplan

    import oracle_vk

    cv2.setNumThreads(4)
    build(args.out, args.glslang, args.validator)
    runners = [oracle_vk.Host(args.out/name) for name in ('engine', 'wa', 'wb')]
    for runner in runners:
        runner.load(mplan.build(1920, 1080))
    print(runners[0].name, flush=True)
    with (args.out/'frames.csv').open('w', newline='') as stream:
        writer = None
        for source in SOURCES:
            path = args.clips / (source + '.mp4')
            cap = cv2.VideoCapture(str(path))
            length = int(cap.get(cv2.CAP_PROP_FRAME_COUNT))
            fps = cap.get(cv2.CAP_PROP_FPS)
            assert 59 < fps < 61
            digest = hashlib.sha256(path.read_bytes()).hexdigest()
            for window in range(6):
                center = int(length * (window + .5) / 6)
                for runner in runners:
                    runner.reset()
                frames = samples(cap, center)
                a = next(frames)
                for j in range(6):
                    truth, b = next(frames), next(frames)
                    engine, wa, wb = [r.run(a, b) for r in runners]
                    if j >= 2:
                        mean = cv2.addWeighted(a, .5, b, .5, 0)
                        row = dict(source=source, sha256=digest, window=window,
                                   middle=center + 2*(j-2), fps=round(fps, 4))
                        row.update(evaluate([engine, a, b, mean, wa, wb], truth, BOXES.get((source, window))))
                        if not writer:
                            writer = csv.DictWriter(stream, fieldnames=row.keys(), lineterminator='\n')
                            writer.writeheader()
                        writer.writerow(row)
                    a = b
                stream.flush()
            cap.release()
            print(source, flush=True)
    for runner in runners:
        runner.close()


if __name__ == '__main__':
    main()
