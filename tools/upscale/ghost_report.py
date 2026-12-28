"""Score the exact masks returned by Duo. Truth is used only in metrics()."""

import csv
import sys
from pathlib import Path

import cv2 as cv
import numpy as np
from ghost_data import EXTRA, TEST, gradient

SIZE = (1920, 1080)


def gray(x):
    return cv.cvtColor(x, cv.COLOR_RGB2GRAY)


def mix(images, scores):
    engine, a, b, _mean, _wa, _wb = images
    if np.array_equal(engine, a) or np.array_equal(a, b):
        return engine
    s = scores.astype("f")
    # Linear ramp from ~0.75 to 3 predicted RGB levels of local improvement.
    gain = np.clip((s.max(2) - s[:, :, 0] - 3) / 9, 0, 1)
    best = s.argmax(2)
    result = engine.astype("f")
    for i, im in enumerate(images[1:], 1):
        mask = cv.resize(gain * (best == i), SIZE, interpolation=cv.INTER_LINEAR)
        result += mask[:, :, None] * (im.astype("f") - engine)
    return result.round().clip(0, 255).astype("u1")


def protect(images, proposal):
    # Apply only on disagreeing warps in changing regions. Avoid washing
    # out a substantial existing contour when a block selects a smooth patch.
    e, a, b, _, wa, wb = images

    def ramp(x, lo, hi):
        return np.clip((x.astype("f") - lo) / (hi - lo), 0, 1)

    weight = ramp(cv.absdiff(gray(wa), gray(wb)), 8, 32) * ramp(
        cv.absdiff(gray(a), gray(b)), 4, 16
    )
    weight = cv.GaussianBlur(weight, (5, 5), 1)
    base = gradient(gray(e)).astype("f")
    drop = base - gradient(gray(proposal))
    keep = ramp(base, 12, 32) * ramp(drop, 2, 14)
    weight *= 1 - cv.dilate(keep, np.ones((3, 3), np.uint8))
    return (
        (e + weight[:, :, None] * (proposal.astype("f") - e))
        .round()
        .clip(0, 255)
        .astype("u1")
    )


def metrics(images, truth, result):
    engine, a, b, _mean, wa, wb = images
    change = cv.absdiff(gray(a), gray(b)) >= 12
    conflict = cv.absdiff(gray(wa), gray(wb)) >= 24
    g = gradient(gray(truth))
    edges = change & (g >= 24)
    flat = change & (g < 12)
    masks = {"moving": edges, "conflict": change & conflict, "flat": flat}
    row = {
        "active": int(
            min(cv.norm(truth, im, cv.NORM_L1) for im in (a, b)) >= truth.size * 0.5
        ),
        "changed": int(np.any(engine != result, 2).sum()),
    }
    for key, mask in masks.items():
        row[key + "_pixels"] = int(mask.sum())
    for name, im in [("base", engine), ("htp", result)]:
        error = cv.absdiff(truth, im).sum(2, dtype=np.uint16)
        grad = gradient(gray(im))
        row[name + "_all"] = int(error.sum())
        for key in ("moving", "conflict"):
            row[name + "_" + key] = int(error[masks[key]].sum())
        row[name + "_false"] = int((flat & (grad >= 24)).sum())
        row[name + "_lost"] = int((edges & (grad < 12)).sum())
    return row


def timing(folder):
    with (folder / "timing.csv").open() as f:
        rows = [r[1:] for r in csv.reader(f) if r and r[0] == "htp"]
    if [(int(i), int(j)) for i, j, _ in rows] != [
        (i, j) for i in range(3) for j in range(96)
    ]:
        raise ValueError("unexpected timing sequence")
    with (folder / "ghost_timing.csv").open("w", newline="") as f:
        w = csv.writer(f, lineterminator="\n")
        w.writerow(["pass", "frame", "ms"])
        w.writerows(rows)


def score(folder, keys=TEST):
    cv.setNumThreads(4)
    timing(folder)
    npu = np.fromfile(folder / "ghost.out", "u1").reshape(3, 96, 90, 160, 6)
    cpu = np.fromfile(folder / "cpu.out", "u1").reshape(npu.shape[1:])
    if not np.all(npu == npu[0]):
        raise ValueError("inconsistent replays")
    with (folder / "ghost_scores.csv").open("w", newline="") as f:
        for i, key in enumerate(keys):
            data = np.load(folder / f"{key}.npz")
            for j, frame in enumerate(data["ids"]):
                idx = i * 24 + j
                diff = cv.absdiff(cpu[idx], npu[0, idx])
                row = {
                    "source": key,
                    "middle": int(frame),
                    "sum_delta": int(diff.sum()),
                    "max_delta": int(diff.max()),
                }
                batch = np.load(folder / f"{key}-{j}.npy", mmap_mode="r")
                result = mix(batch[:6], npu[0, idx])
                row.update(metrics(batch[:6], batch[6], result))
                guarded = protect(batch[:6], result)
                m = metrics(batch[:6], batch[6], guarded)
                row.update(
                    {"safe_" + k[4:]: v for k, v in m.items() if k.startswith("htp_")}
                )
                row["safe_changed"] = m["changed"]
                if idx == 0:
                    writer = csv.DictWriter(
                        f, fieldnames=list(row), lineterminator="\n"
                    )
                    writer.writeheader()
                writer.writerow(row)
            print(key, flush=True)


def summarize(rows, variant):
    def total(k):
        return sum(int(r[k]) for r in rows)

    for key, den in [
        ("all", 1920 * 1080 * len(rows) * 3),
        ("moving", total("moving_pixels") * 3),
        ("conflict", total("conflict_pixels") * 3),
        ("false", total("flat_pixels") / 100),
        ("lost", total("moving_pixels") / 100),
    ]:
        before, after = [total(p + "_" + key) for p in ("base", variant)]
        if den and before:
            print(
                key,
                round(before / den, 5),
                round(after / den, 5),
                round(100 * (after / before - 1), 3),
            )


def report(folder, prefix="ghost"):
    with (folder / f"{prefix}_scores.csv").open() as f:
        rows = list(csv.DictReader(f))
    for key in (*sorted({r["source"] for r in rows}), "all", "active"):
        part = [
            r
            for r in rows
            if key == r["source"]
            or key == "all"
            or (key == "active" and int(r["active"]))
        ]
        print(key, len(part))
        for mode in ("htp", "safe"):
            print(mode)
            summarize(part, mode)
    with (folder / f"{prefix}_timing.csv").open() as f:
        print(
            "HTP ms p50/p95/p99",
            np.percentile([float(r["ms"]) for r in csv.DictReader(f)], [50, 95, 99]),
        )


if __name__ == "__main__":
    root = Path(sys.argv[1])
    if sys.argv[2] == "score":
        score(root)
    if sys.argv[2] == "extra":
        score(root, EXTRA)
    report(root, "extra" if sys.argv[2] == "extra-report" else "ghost")
