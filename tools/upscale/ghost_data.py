"""Generate training costs and held-out midpoint candidates using this branch's Vulkan plan."""

import hashlib
import shutil
import subprocess
import sys
from pathlib import Path

import cv2 as cv
import numpy as np

ROOT = Path(__file__).resolve().parents[2]
TRAIN = ("3vi6o5", "6a362u", "c9yvn0", "dtb7wc", "dwc614")
TEST = ("50ouyb", "b2s5lv", "f5toxl", "i9z3pe")
EXTRA = ("3dyafj", "7zw3qf", "d9stgn", "jjpv6s")
KERNEL = np.ones((3, 3), np.uint8)


def build(dst, glslang, validator):
    base = dst / "engine"
    subprocess.run(
        [
            sys.executable,
            str(ROOT / "motion/build_shaders.py"),
            glslang,
            str(base),
            validator,
        ],
        check=True,
        stdout=subprocess.DEVNULL,
    )
    folder = ROOT / "motion/shaders"
    code = (
        (folder / "common.glsl").read_text() + "\n" + (folder / "mid.comp").read_text()
    )
    marker = "wb = textureLod(T1, ub, 0.0).rgb;"
    if code.count(marker) != 1:
        raise ValueError("review mid.comp instrumentation")
    for name in ("wa", "wb"):
        target = dst / name
        shutil.copytree(base, target, dirs_exist_ok=True)
        shader = target / "mid.comp"
        shader.write_text(code.replace(marker, marker + "\n    return " + name + ";"))
        spv = str(target / "mid.spv")
        subprocess.run(
            [glslang, "-V", "--target-env", "vulkan1.1", "-Os", "-o", spv, str(shader)],
            check=True,
        )
        subprocess.run([validator, "--target-env", "vulkan1.1", spv], check=True)


def grid(im):
    return cv.resize(im, (160, 90), interpolation=cv.INTER_AREA)


def gradient(im):
    return cv.morphologyEx(im, cv.MORPH_GRADIENT, KERNEL)


def features(candidates):
    # E, A, B, unwarped mean, WA, WB. No ground-truth signal.
    y = [cv.cvtColor(x, cv.COLOR_RGB2GRAY) for x in candidates]
    channels = [grid(y[i]) for i in (0, 1, 2, 4, 5)]
    channels.extend(grid(gradient(y[i])) for i in (0, 1, 2, 4, 5))
    channels.extend(
        grid(cv.absdiff(y[i], y[j]))
        for i, j in [(1, 2), (4, 5), (0, 3), (0, 4), (0, 5), (1, 4)]
    )
    return np.stack(channels, axis=-1)


def costs(candidates, truth):
    return np.stack(
        [grid(cv.absdiff(x, truth).astype("f")).mean(2) for x in candidates], axis=-1
    )


def decode(cap, center):
    cap.set(cv.CAP_PROP_POS_FRAMES, center - 5)
    for i in range(center - 5, center + 8):
        ok, im = cap.read()
        if not ok or round(cap.get(cv.CAP_PROP_POS_FRAMES)) != i + 1:
            raise ValueError(i)
        h, w = im.shape[:2]
        top = (h - w * 9 // 16) // 2
        if top < 0:
            raise ValueError("unexpected aspect ratio")
        im = cv.resize(
            im[top : top + w * 9 // 16], (1920, 1080), interpolation=cv.INTER_AREA
        )
        yield cv.cvtColor(im, cv.COLOR_BGR2RGBA)


def generate(clips, dst, runners, extra):
    for key in EXTRA if extra else TRAIN + TEST:
        path = clips / (key + ".mp4")
        cap = cv.VideoCapture(str(path))
        length = int(cap.get(7))
        if abs(cap.get(5) - (30 if extra else 60)) >= 1:
            raise ValueError(key)
        xs, ys, ids = [], [], []
        for window in range(6):
            center = int(length * (window + 0.5) / 6)
            for runner in runners:
                runner.reset()
            frames = decode(cap, center)
            a = next(frames)
            for j in range(6):
                truth, b = next(frames), next(frames)
                e, wa, wb = [r.run(a, b) for r in runners]
                if j >= 2:
                    candidates = np.stack(
                        [e, a, b, cv.addWeighted(a, 0.5, b, 0.5, 0), wa, wb]
                    )[:, :, :, :3].copy()
                    xs.append(features(candidates))
                    ids.append(center + 2 * (j - 2))
                    if key not in TRAIN:
                        np.save(
                            dst / f"{key}-{len(xs) - 1}.npy",
                            np.concatenate([candidates, truth[None, :, :, :3]]),
                        )
                    else:
                        ys.append(costs(candidates, truth[:, :, :3]))
                a = b
        cap.release()
        np.savez(
            dst / f"{key}.npz",
            x=xs,
            y=ys,
            ids=ids,
            sha=hashlib.sha256(path.read_bytes()).hexdigest(),
        )
        print(key, len(xs), flush=True)


def main(clips, dst, glslang, validator, mode="main"):
    if mode not in ("main", "extra"):
        raise ValueError(mode)
    sys.path[:0] = [str(ROOT / "motion"), str(ROOT / "tools")]
    import mplan
    import oracle_vk

    cv.setNumThreads(4)
    build(dst, glslang, validator)
    runners = [oracle_vk.Host(dst / name) for name in ("engine", "wa", "wb")]
    try:
        for r in runners:
            r.load(mplan.fine(1920, 1080))
        generate(clips, dst, runners, mode == "extra")
    finally:
        for r in runners:
            r.close()


if __name__ == "__main__":
    main(Path(sys.argv[1]), Path(sys.argv[2]), *sys.argv[3:])
