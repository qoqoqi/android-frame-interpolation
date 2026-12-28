"""Derive per-tensor activation ranges on seven same-scene crops."""

import sys
from pathlib import Path

import numpy as np
import torch
from scene_quality import frames
from super_pc import WEIGHTS, load
from torch.nn import functional as F


@torch.no_grad()
def calibrate(folder, name, inputs):
    weights = np.fromfile(folder / f"{name}.fp16", "<f2")
    pos = 0

    def take(*shape):
        nonlocal pos
        n = int(np.prod(shape))
        t = torch.from_numpy(weights[pos : pos + n].reshape(shape)).float().cuda()
        pos += n
        return t

    ops = (folder / f"{name}.ops").read_text().splitlines()
    remaining = [list(map(int, r.split()[4:])) for r in ops]
    tensors = [inputs]
    ranges = [(0.0, 1.0)]
    for line in ops:
        kind, c, k, _ni, *_idx = line.split()
        c, k = int(c), int(k)
        indexes = remaining.pop(0)
        a, *others = [tensors[i] for i in indexes]
        if kind == "Conv2d":
            w = take(k, k, a.shape[1], c).permute(3, 2, 0, 1)
            y = F.conv2d(a, w, take(c), padding=k // 2)
        elif kind == "LayerNorm":
            y = F.layer_norm(
                a.permute(0, 2, 3, 1), (c,), take(c), take(c), 1e-6
            ).permute(0, 3, 1, 2)
        elif kind == "Sigmoid":
            y = a.sigmoid()
        elif kind == "ElementWiseNeg":
            y = -a
        elif kind == "OnePlus":
            y = 1 + a
        elif kind == "OneMinus":
            y = 1 - a
        elif kind == "HalfShift":
            y = a - 0.5
        elif kind == "ElementWiseMultiply":
            y = a * others[0]
        elif kind == "ElementWiseAdd":
            y = a + others[0]
        elif kind == "ElementWiseDivide":
            y = a / others[0]
        elif kind == "Concat":
            y = torch.cat([a, *others], 1)
        elif kind == "Split":
            y = a.split([16, 48], 1)
        else:
            raise ValueError(kind)
        for t in y if isinstance(y, tuple) else [y]:
            tensors.append(t)
            ranges.append(
                (min(t.min().item() * 1.1, 0.0), max(t.max().item() * 1.1, 0.0))
            )
        for i in indexes:
            if not any(i in r for r in remaining):
                tensors[i] = None
    assert pos == len(weights)
    ranges[-1] = (0.0, 1.0)
    np.asarray(ranges, "<f4").tofile(folder / f"{name}.ranges")
    ref = load(folder, name)(inputs.clone()).clamp(0, 1)
    err = (ref - tensors[-1].clamp(0, 1)).abs().mean().item() * 255
    print(name, len(ranges), "lowered PC MAE", err)
    if not np.isfinite(err) or err > 0.5:
        raise ValueError("check lowered graph before HTP replay")


if __name__ == "__main__":
    folder = Path(sys.argv[1])
    raw = frames(folder / "scene480.rgb", 480, 852)
    x = (
        torch.from_numpy(raw[::40, 220:412, 302:558].copy())
        .cuda()
        .permute(0, 3, 1, 2)
        .float()
        / 255
    )
    for key in WEIGHTS:
        calibrate(folder, key, x)
