"""Synthetic point-sampled geometry vs 4x4 coverage. No game captures in training."""
import struct
import sys
from pathlib import Path

import numpy as np
import torch
from torch import nn
from torch.nn import functional as F


def geometry(n):
    def rand():
        return torch.rand(n, 1, 1, 1, device='cuda')

    t = (torch.arange(128, device='cuda') + .5)/4 - 16
    x, y = t[None, :], t[:, None]
    field = rand().expand(n, 1, 128, 128)
    for i in range(5):
        a = rand()*6.283
        u, v = x-28*rand()+14, y-28*rand()+14
        d = u*a.cos()+v*a.sin()
        if i == 1:
            mask = u.square()+v.square() < (rand()*12+2).square()
        elif i == 2:
            mask = (u.abs() < rand()*8) & (v.abs() < rand()*10)
        elif i >= 3:
            mask = d.abs() < rand()*2+.35
        else:
            mask = d > 0
        field = torch.where(mask, rand(), field)
    target = F.avg_pool2d(field, 4)
    sampled = field[:, :, 1::4, 1::4]
    # Randomize the subpixel sample phase and include already filtered pixels.
    sampled = torch.where(rand() < .5, sampled, field[:, :, 2::4, 2::4])
    src = torch.lerp(sampled, target, rand()*.05)
    return (src*255).round()/255, target


def quant(x, step, low, high):
    v = x.clamp(low*step, high*step)
    return v + ((v/step).round()*step-v).detach()


def predict(net, src):
    z = F.pixel_unshuffle(src, 2)
    for j, layer in enumerate(net):
        w = layer.weight
        step = w.detach().abs().amax()/127
        z = F.conv2d(z, quant(w, step, -127, 127), layer.bias, padding=1)
        z = quant(z, 1/255, -128, 127) if j == 2 else quant(z, 1/255, 0, 255)
    return (src+F.pixel_shuffle(z, 2)).clamp(0, 1)


def train(path):
    torch.manual_seed(68)
    net = nn.ModuleList([nn.Conv2d(i, o, 3) for i, o in [(4,16),(16,16),(16,4)]]).cuda()
    opt = torch.optim.Adam(net.parameters(), lr=.003)
    schedule = torch.optim.lr_scheduler.CosineAnnealingLR(opt, 5200)
    test, ref = geometry(256)
    for i in range(5200):
        src, target = geometry(64)
        diff = (predict(net, src)-target)[:, :, 6:-6, 6:-6]
        loss = diff.square().mean()
        opt.zero_grad()
        loss.backward()
        opt.step()
        schedule.step()
    with torch.no_grad():
        for im in (test, predict(net, test)):
            print('synthetic MAE', (im-ref)[:, :, 6:-6, 6:-6].abs().mean().item()*255)
    export(net, path)


def export(net, path):
    with Path(path).open('wb') as f:
        for layer in net:
            w = layer.weight.detach().cpu().numpy().transpose(2,3,1,0)
            scale = float(np.abs(w).max())/127
            f.write(struct.pack('<f', scale))
            f.write((128+np.rint(w/scale)).astype('uint8').tobytes())
            f.write(np.rint(layer.bias.detach().cpu().numpy()*255/scale).astype('<i4').tobytes())


if __name__ == '__main__':
    train(sys.argv[1])
