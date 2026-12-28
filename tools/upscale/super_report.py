"""Join measured HTP timings with the corresponding PC and reference frames."""

import csv
import sys
from pathlib import Path

import cv2 as cv
import numpy as np
from scene_quality import compare, frames


def read_timing(path, name):
    with path.open() as f:
        runs = [r for r in csv.reader(f) if r and r[0] == name]
    if [int(r[3]) for r in runs] != [-2, -1, 0, 1, 2]:
        raise ValueError(path)
    return runs[2:]


def report(folder):
    ref = frames(folder / "scene960.rgb", 960, 1706)
    src = frames(folder / "in.rgb", 480, 852)
    fields = [
        "model",
        "width",
        "height",
        "index",
        "tiles",
        "htp_ms",
        "loop_ms",
        "mae_vs_pc",
        "mae_vs_input",
        "roi_mae",
        "edge_mae",
        "psnr",
    ]
    with (folder / "super_htp.csv").open("w", newline="") as f:
        writer = csv.writer(f, lineterminator="\n")
        writer.writerow(fields)
        for name, stem in [
            ("SPAN", "SPAN"),
            ("RPLKSR_S", "RPLKSR_S"),
            ("SPAN", "whole"),
        ]:
            pc = frames(folder / f"{name}.rgb", 480, 852)
            runs = read_timing(folder / f"{stem}.csv", name)
            out = np.fromfile(folder / f"{stem}.out", dtype="<u2").reshape(
                3, 480, 852, 3
            )
            for i, r in enumerate(runs):
                img = np.rint(out[i].astype("f") / 257).astype("u1")
                delta = cv.absdiff(img, src[i]).mean()
                if not delta or not img.any():
                    raise ValueError("invalid passthrough or black frame")
                target = cv.resize(ref[i], (1704, 960), interpolation=cv.INTER_AREA)[
                    480:900, 512:1192
                ]
                mask = (
                    cv.morphologyEx(
                        cv.cvtColor(target, cv.COLOR_RGB2GRAY),
                        cv.MORPH_GRADIENT,
                        np.ones((3, 3), np.uint8),
                    )
                    >= 24
                )
                crop = cv.resize(img, (1704, 960), interpolation=cv.INTER_CUBIC)[
                    480:900, 512:1192
                ]
                writer.writerow(
                    [
                        *r,
                        cv.absdiff(img, pc[i]).mean(),
                        delta,
                        *compare(crop, target, mask),
                    ]
                )


if __name__ == "__main__":
    report(Path(sys.argv[1]))
