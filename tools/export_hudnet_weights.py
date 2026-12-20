#!/usr/bin/env python3
"""Export HUD mask U-Net weights for motion/shaders/hudnet.comp.

Usage: export_hudnet_weights.py <checkpoint.pt> [-o hudnet_weights.bin] [--check]

The checkpoint is the training artifact (hudnet_v3.pt); it is not kept in
this repository. BatchNorm is folded into each conv's weight scale and a
bias, so the shader only does conv + bias (+ ReLU / sigmoid). The binary
is a header, a per-layer table (name, cin, cout, kernel, weight offset,
bias offset; offsets in float32 units into the blob), then one float32
blob holding every layer's weights ([cout][cin][ky][kx], PyTorch order)
followed by its folded biases. --check compares folded vs original model
output on random input. See docs/hud-mask-model.md.
"""
import argparse
import struct
import sys

import torch
import torch.nn as nn

# Layer order matches the dispatch table in hudnet.comp. Each block is
# Conv3x3+BN+ReLU twice; head is Conv1x1 with bias and no BN/ReLU.
BLOCKS = ["e1", "e2", "e3", "mid", "d3", "d2", "d1"]


def block(cin, cout):
    return nn.Sequential(
        nn.Conv2d(cin, cout, 3, padding=1, bias=False),
        nn.BatchNorm2d(cout),
        nn.ReLU(inplace=True),
        nn.Conv2d(cout, cout, 3, padding=1, bias=False),
        nn.BatchNorm2d(cout),
        nn.ReLU(inplace=True),
    )


class HudNet(nn.Module):
    def __init__(self, base=16):
        super().__init__()
        b = base
        self.e1 = block(3, b)
        self.e2 = block(b, b * 2)
        self.e3 = block(b * 2, b * 4)
        self.mid = block(b * 4, b * 8)
        self.pool = nn.MaxPool2d(2)
        self.up = nn.Upsample(scale_factor=2, mode="nearest")
        self.d3 = block(b * 8 + b * 4, b * 4)
        self.d2 = block(b * 4 + b * 2, b * 2)
        self.d1 = block(b * 2 + b, b)
        self.head = nn.Conv2d(b, 1, 1)

    def forward(self, x):
        e1 = self.e1(x)
        e2 = self.e2(self.pool(e1))
        e3 = self.e3(self.pool(e2))
        m = self.mid(self.pool(e3))
        d3 = self.d3(torch.cat([self.up(m), e3], 1))
        d2 = self.d2(torch.cat([self.up(d3), e2], 1))
        d1 = self.d1(torch.cat([self.up(d2), e1], 1))
        return self.head(d1)


def folded_layers(net):
    """Yield (name, weight, bias) with BatchNorm folded in, dispatch order."""
    for name in BLOCKS:
        seq = getattr(net, name)
        for i, (conv, bn) in enumerate([(seq[0], seq[1]), (seq[3], seq[4])], 1):
            scale = bn.weight / torch.sqrt(bn.running_var + bn.eps)
            w = conv.weight * scale.reshape(-1, 1, 1, 1)
            b = bn.bias - bn.running_mean * scale
            yield f"{name}.conv{i}", w.detach(), b.detach()
    yield "head", net.head.weight.detach(), net.head.bias.detach()


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("checkpoint", help="path to hudnet checkpoint (.pt)")
    ap.add_argument("-o", "--out", default="hudnet_weights.bin")
    ap.add_argument("--check", action="store_true",
                    help="verify folded weights reproduce the model output")
    args = ap.parse_args()

    sd = torch.load(args.checkpoint, map_location="cpu")
    if isinstance(sd, dict):
        sd = sd.get("state", sd.get("state_dict", sd))
    net = HudNet()
    net.load_state_dict(sd)
    net.eval()

    layers = list(folded_layers(net))
    blob = []
    table = []
    for name, w, b in layers:
        cout, cin, kh, kw = w.shape
        assert kh == kw and kh in (1, 3), (name, w.shape)
        table.append((name, cin, cout, kh, len(blob), len(blob) + w.numel()))
        blob.extend(w.flatten().tolist())
        blob.extend(b.flatten().tolist())

    with open(args.out, "wb") as f:
        f.write(struct.pack("<4sII", b"HUDN", 1, len(table)))
        for name, cin, cout, k, woff, boff in table:
            encoded = name.encode()
            f.write(struct.pack("<B", len(encoded)) + encoded)
            f.write(struct.pack("<IIIII", cin, cout, k, woff, boff))
        f.write(struct.pack(f"<{len(blob)}f", *blob))

    for name, cin, cout, k, woff, boff in table:
        print(f"{name:10s} cin={cin:3d} cout={cout:3d} k={k} "
              f"weight_off={woff} bias_off={boff}")
    print(f"wrote {args.out}: {len(blob)} floats, {len(blob) * 4} blob bytes")

    if args.check:
        # Rebuild a bias-only twin from the folded layers and compare.
        twin = HudNet()
        with torch.no_grad():
            for (name, w, b), block_name in zip(layers, [n for n in BLOCKS for _ in (1, 2)] + ["head"]):
                if block_name == "head":
                    twin.head.weight.copy_(w)
                    twin.head.bias.copy_(b)
                else:
                    seq = getattr(twin, block_name)
                    conv, bn = (seq[0], seq[1]) if name.endswith("conv1") else (seq[3], seq[4])
                    conv.bias = nn.Parameter(b.clone())
                    conv.weight.copy_(w)
                    bn.weight.fill_(1.0)
                    bn.bias.zero_()
                    bn.running_mean.zero_()
                    bn.running_var.fill_(1.0 - bn.eps)
        twin.eval()
        torch.manual_seed(0)
        x = torch.rand(2, 3, 72, 128)
        with torch.no_grad():
            diff = (net(x) - twin(x)).abs().max().item()
        print(f"folded vs original max output diff: {diff:.3e}")
        if diff > 1e-4:
            sys.exit("folding check failed")


if __name__ == "__main__":
    main()
