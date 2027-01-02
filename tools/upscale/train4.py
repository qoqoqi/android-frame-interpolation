"""Train a 4x luma residual net. Export fixed-shape HWIO weights and held-out inputs."""
import argparse
from pathlib import Path
import struct

import cv2 as cv
import numpy as np
import torch
from torch import nn
from torch.nn import functional as F

from replay import TRAIN, TEST, gray, samples


def quant(x, step, lo, hi):
    value = x.clamp(lo*step, hi*step)
    return value + (torch.round(value/step)*step-value).detach()


def train(data, steps):
    torch.manual_seed(68)
    layers = nn.ModuleList([nn.Conv2d(i, o, 3, padding=1)
                            for i, o in [(1, 32), (32, 32), (32, 16)]]).cuda()
    opt = torch.optim.Adam(layers.parameters(), lr=.002)
    schedule = torch.optim.lr_scheduler.CosineAnnealingLR(opt, steps)
    for it in range(steps):
        k = torch.randint(len(data), (48, 1, 1), device='cuda')
        y = torch.randint(960-96, k.shape, device='cuda')
        x = torch.randint(1704-96, k.shape, device='cuda')
        t = torch.arange(96, device='cuda')
        ref = data[k, y+t[None, :, None], x+t[None, None, :]].float()[:, None] / 255
        low = F.avg_pool2d(ref, 4).mul(255).round()/255
        z = low
        for j, layer in enumerate(layers):
            weight = layer.weight
            if it >= steps//2:
                weight = quant(weight, weight.detach().abs().amax()/127, -127, 127)
            z = F.conv2d(z, weight, layer.bias, padding=1)
            z = quant(z, 1/255, -128, 127) if j == 2 else quant(z, 1/255, 0, 255)
        out = F.interpolate(low, scale_factor=4, mode='bicubic', align_corners=False) + F.pixel_shuffle(z, 4)
        loss = F.l1_loss(out[:, :, 12:-12, 12:-12], ref[:, :, 12:-12, 12:-12])
        opt.zero_grad()
        loss.backward()
        opt.step()
        schedule.step()
    return layers


def generate(clips, split, n):
    for source in split:
        for index, image in samples(clips/(source+'.mp4'), n):
            yield source, index, cv.resize(image, (1704, 960), interpolation=cv.INTER_AREA)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('clips', type=Path)
    parser.add_argument('out', type=Path)
    parser.add_argument('--steps', type=int, default=4000)
    args = parser.parse_args()
    args.out.mkdir(exist_ok=True, parents=True)
    cv.setNumThreads(4)
    torch.backends.cudnn.deterministic = True
    with (args.out/'test.rgb').open('wb') as stream:
        for _, _, image in generate(args.clips, TEST, 6):
            low = cv.resize(image, (426, 240), interpolation=cv.INTER_AREA)
            stream.write(cv.cvtColor(low, cv.COLOR_BGR2RGB).tobytes())
    data = np.stack([gray(im) for _, _, im in generate(args.clips, TRAIN, 24)])
    layers = train(torch.as_tensor(data, device='cuda'), args.steps)
    with (args.out/'sr4.bin').open('wb') as f:
        for m in layers:
            w = m.weight.detach().permute(2, 3, 1, 0).cpu().numpy()
            scale = float(np.abs(w).max())/127
            f.write(struct.pack('<f', scale))
            f.write((128+np.rint(w/scale)).astype('uint8').tobytes())
            f.write(np.rint(m.bias.detach().cpu().numpy()*255/scale).astype('<i4').tobytes())


if __name__ == '__main__':
    main()
