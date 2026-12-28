"""INT8-aware blockwise error predictor for midpoint candidates."""

import sys
from pathlib import Path

import numpy as np
import torch
from ghost_data import EXTRA, TEST, TRAIN
from torch import nn
from torch.nn import functional as F
from train_aa import export, quant


def predict(layers, x):
    for i, layer in enumerate(layers):
        w = layer.weight
        step = w.detach().abs().amax() / 127
        x = F.conv2d(x, quant(w, step, -127, 127), layer.bias, padding=1)
        x = quant(x, 1 / 255, -128, 127) if i == 2 else quant(x, 1 / 255, 0, 255)
    return x


def train(folder):
    torch.manual_seed(6803)
    data = [np.load(folder / f"{k}.npz") for k in TRAIN]
    x = np.concatenate([d["x"] for d in data])
    y = np.concatenate([d["y"] for d in data])
    # Avoid learning a left/right preference from repeated frames.
    active = y[:, :, :, 1:3].mean((1, 2)).min(1) >= 0.5
    print("training pairs", active.sum(), flush=True)
    x = torch.tensor(x[active], device="cuda").permute(0, 3, 1, 2).float() / 255
    y = torch.tensor(y[active], device="cuda").permute(0, 3, 1, 2)
    target = ((y[:, :1] - y) / 64).clamp(-0.5, 0.49)
    layers = nn.ModuleList(
        nn.Conv2d(a, b, 3) for a, b in [(16, 16), (16, 16), (16, 6)]
    ).cuda()
    opt = torch.optim.Adam(layers.parameters(), lr=0.003)
    schedule = torch.optim.lr_scheduler.CosineAnnealingLR(opt, 3000)
    for i in range(3000):
        idx = torch.randint(len(x), (12,), device="cuda")
        pred = predict(layers, x[idx])
        loss = (pred - target[idx]).square().mean()
        opt.zero_grad()
        loss.backward()
        opt.step()
        schedule.step()
    export(layers, folder / "ghost.bin")


def reference(folder, extra=False):
    vals = []
    with (folder / "ghost.bin").open("rb") as f:
        for ci, co in [(16, 16), (16, 16), (16, 6)]:
            step = np.fromfile(f, "<f4", 1)[0]
            w = (
                np.fromfile(f, "u1", 9 * ci * co).reshape(3, 3, ci, co).astype("f")
                - 128
            )
            b = np.fromfile(f, "<i4", co).astype("f")
            vals.append(
                (
                    torch.from_numpy(w).permute(3, 2, 0, 1),
                    torch.from_numpy(b),
                    float(step),
                )
            )
        if f.read():
            raise ValueError("bad model length")
    files = [np.load(folder / f"{k}.npz") for k in (EXTRA if extra else TRAIN + TEST)]
    if len({str(d["sha"]) for d in files}) != len(files):
        raise ValueError("duplicate clip")
    x = np.concatenate([d["x"] for d in files[0 if extra else len(TRAIN) :]])
    x.tofile(folder / "ghost.in")
    z = torch.from_numpy(x).permute(0, 3, 1, 2).float()
    for i, (w, b, scale) in enumerate(vals):
        z = (F.conv2d(z, w, b, padding=1) * scale).round()
        z = z.clamp(-128, 127) + 128 if i == 2 else z.clamp(0, 255)
    z.byte().permute(0, 2, 3, 1).numpy().tofile(folder / "cpu.out")


if __name__ == "__main__":
    root = Path(sys.argv[1])
    if sys.argv[2] == "train":
        train(root)
    elif sys.argv[2] == "reference":
        reference(root)
    elif sys.argv[2] == "extra":
        reference(root, True)
    else:
        raise ValueError(sys.argv[2])
