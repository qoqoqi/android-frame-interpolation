"""Lower two pinned 1x checkpoints to NHWC ops for the Duo QNN graph builder."""

import sys
from pathlib import Path

import numpy as np
import torch
from super_pc import WEIGHTS, load


class Graph:
    def __init__(self, model):
        # Materialize fused Conv3XC kernels in SPAN's eval path.
        model(torch.zeros(1, 3, 32, 32, device="cuda"))
        self.state = model.state_dict()
        self.ops = []
        self.data = bytearray()
        self.channels = [3]

    def op(self, kind, c, *inputs, kernel=0):
        i = len(self.channels)
        self.channels.append(c)
        self.ops.append([kind, c, kernel, len(inputs), *inputs])
        return i

    def store(self, x):
        self.data.extend(x.cpu().numpy().astype("<f2").tobytes())

    def conv(self, x, name):
        w = self.state[name + ".weight"]
        c, ci, k, _ = w.shape
        assert ci == self.channels[x]
        self.store(w.permute(2, 3, 1, 0))
        self.store(self.state[name + ".bias"])
        return self.op("Conv2d", c, x, kernel=k)

    def mul(self, a, b):
        return self.op("ElementWiseMultiply", self.channels[a], a, b)

    def add(self, a, b):
        return self.op("ElementWiseAdd", self.channels[a], a, b)

    def span(self):
        x = first = self.conv(0, "conv_1.eval_conv")
        for j in range(1, 7):
            y = x
            for k in range(1, 4):
                y = self.conv(y, f"block_{j}.c{k}_r.eval_conv")
                if k < 3:
                    y = self.mul(y, self.op("Sigmoid", 48, y))
                    if j == 6 and k == 1:
                        tap = y  # in-place SiLU in SPAN
            gate = self.op("HalfShift", 48, self.op("Sigmoid", 48, y))
            x = self.mul(self.add(y, x), gate)
            if j == 1:
                skip = x
        last = self.conv(x, "conv_2.eval_conv")
        cat = self.op("Concat", 192, first, last, skip, tap)
        self.conv(self.conv(cat, "conv_cat"), "upsampler.0")

    def real(self):
        x = self.conv(0, "feats.0")
        for i in range(1, 13):
            base = f"feats.{i}."
            self.store(self.state[base + "layer_norm.weight"])
            self.store(self.state[base + "layer_norm.bias"])
            y = self.op("LayerNorm", 64, x)
            z = self.conv(y, base + "channel_mixer.0")
            # Mish(z) = z * (1-s^2)/(1+s^2), s = sigmoid(-z).
            s = self.op("Sigmoid", 128, self.op("ElementWiseNeg", 128, z))
            sq = self.mul(s, s)
            ratio = self.op(
                "ElementWiseDivide",
                128,
                self.op("OneMinus", 128, sq),
                self.op("OnePlus", 128, sq),
            )
            y = self.conv(self.mul(z, ratio), base + "channel_mixer.2")
            part = self.op("Split", 16, y)
            self.channels.append(48)
            local = self.conv(part, base + "lk.conv")
            y = self.op("Concat", 64, local, part + 1)
            x = self.add(x, self.conv(y, base + "refine"))
        self.add(self.conv(x, "feats.14"), 0)

    def save(self, stem):
        assert self.channels[-1] == 3
        stem.with_suffix(".ops").write_text(
            "".join(" ".join(map(str, op)) + "\n" for op in self.ops), encoding="ascii"
        )
        stem.with_suffix(".fp16").write_bytes(self.data)


@torch.no_grad()
def export(folder):
    for name in WEIGHTS:
        g = Graph(load(folder, name))
        g.span() if name == "SPAN" else g.real()
        g.save(folder / name)
        print(name, len(g.ops), len(g.data))
    raw = np.memmap(folder / "in.rgb", mode="r", dtype="u1").reshape(-1, 480, 852, 3)
    raw[:3].tofile(folder / "probe.rgb")


if __name__ == "__main__":
    export(Path(sys.argv[1]))
