"""Local-only 1x SuperScale evaluation on the paired SKULL frames."""

import csv
import hashlib
import sys
from pathlib import Path

import cv2 as cv
import numpy as np
from scene_quality import compare, frames

WEIGHTS = {
    "SPAN": "703e497308ec1ba0efdb720a04d055f4c91422bbd406a91553f77de8f16df489",
    "RPLKSR_S": "8620aa99ef5421d5d0614c103cffa7c605f77050745247f894eb24d41b5fb0ed",
}


def load(folder, name):
    import spandrel

    path = folder / f"1x-SuperScale_{name}.safetensors"
    if hashlib.sha256(path.read_bytes()).hexdigest() != WEIGHTS[name]:
        raise ValueError(path)
    model = spandrel.ModelLoader().load_from_file(str(path)).cuda().eval()
    assert model.scale == 1
    return model.model


def infer(folder):
    import torch

    src = frames(folder / "in.rgb", 480, 852)
    with torch.inference_mode():
        for name in WEIGHTS:
            model = load(folder, name)
            with (folder / f"{name}.rgb").open("wb") as out:
                for im in src:
                    x = (
                        torch.from_numpy(im.copy())
                        .cuda()
                        .permute(2, 0, 1)[None]
                        .float()
                        / 255
                    )
                    y = model(x).clamp(0, 1)
                    out.write(
                        y[0]
                        .permute(1, 2, 0)
                        .mul(255)
                        .round()
                        .byte()
                        .cpu()
                        .numpy()
                        .tobytes()
                    )
            print(name, len(src), flush=True)


def score(folder):
    refs = frames(folder / "scene960.rgb", 960, 1706)
    with (folder / "aa_pairs.csv").open() as f:
        pairs = list(csv.DictReader(f))
    bank = {key: frames(folder / f"{key}.rgb", 480, 852) for key in ("in", *WEIGHTS)}
    if not all(len(v) == len(refs) == len(pairs) for v in bank.values()):
        raise ValueError("Frame count mismatch")
    with (folder / "super_quality.csv").open("w", newline="") as f:
        writer = csv.writer(f, lineterminator="\n")
        writer.writerow(["ref", "two", "distance", "model", "mae", "edge_mae", "psnr"])
        for k, pair in enumerate(pairs):
            assert int(pair["ref"]) == k
            ref = cv.resize(refs[k], (1704, 960), interpolation=cv.INTER_AREA)[
                480:900, 512:1192
            ]
            mask = (
                cv.morphologyEx(
                    cv.cvtColor(ref, cv.COLOR_RGB2GRAY),
                    cv.MORPH_GRADIENT,
                    np.ones((3, 3), np.uint8),
                )
                >= 24
            )
            for key, group in bank.items():
                img = cv.resize(group[k], (1704, 960), interpolation=cv.INTER_CUBIC)[
                    480:900, 512:1192
                ]
                writer.writerow([*pair.values(), key, *compare(img, ref, mask)])


def report(folder):
    with (folder / "super_quality.csv").open() as f:
        rows = list(csv.DictReader(f))
    for limit in (2, 3, np.inf):
        for key in ("in", *WEIGHTS):
            group = [
                r for r in rows if r["model"] == key and float(r["distance"]) <= limit
            ]
            if group:
                print(
                    limit,
                    key,
                    len(group),
                    *[
                        round(np.mean([float(r[k]) for r in group]), 4)
                        for k in ("mae", "edge_mae", "psnr")
                    ],
                )


if __name__ == "__main__":
    root = Path(sys.argv[1])
    if sys.argv[2] == "run":
        infer(root)
        score(root)
    report(root)
