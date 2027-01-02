"""Train on separate gameplay clips with simulated 2x point sampling."""
import sys
from pathlib import Path

import cv2 as cv
import numpy as np
import torch
from torch import nn
from torch.nn import functional as F

from replay import TRAIN, TEST, samples
from train_aa import predict, export


def load(folder, keys, count):
    frames = [cv.resize(cv.cvtColor(im, cv.COLOR_BGR2GRAY), (1704,960), interpolation=cv.INTER_AREA)
              for key in keys for _, im in samples(folder/(key+'.mp4'), count)]
    return torch.as_tensor(np.stack(frames), device='cuda')


def batch(frames, count):
    k = torch.randint(len(frames), (count,1,1), device='cuda')
    x = torch.randint(1704-96, k.shape, device='cuda')
    y = torch.randint(960-96, k.shape, device='cuda')
    t = torch.arange(96, device='cuda')
    ref = frames[k, y+t[None,:,None], x+t[None,None,:]].float()[:,None]/255
    phases = F.pixel_unshuffle(ref, 2)
    phase = torch.randint(4, (count,1,1,1), device='cuda')
    low = phases.gather(1, phase.expand(-1,1,48,48))
    low = torch.lerp(low, phases.mean(1,keepdim=True), torch.rand_like(phase.float())**3)
    return (low*255).round()/255, ref


def up(src):
    return F.interpolate(src, scale_factor=2, mode='bicubic', align_corners=False).clamp(0,1)


def train(folder, path):
    torch.manual_seed(6802)
    assert not set(TRAIN).intersection(TEST)
    data = load(folder, TRAIN, 24)
    net = nn.ModuleList(nn.Conv2d(a,b,3) for a,b in [(4,16),(16,16),(16,4)]).cuda()
    opt = torch.optim.Adam(net.parameters(), lr=.002)
    schedule = torch.optim.lr_scheduler.CosineAnnealingLR(opt, 5000)
    for _ in range(5000):
        src, ref = batch(data, 48)
        aa = predict(net, src)
        err = (up(aa)-ref)[:,:,12:-12,12:-12]
        loss = err.abs().mean()+2*err.square().mean()
        opt.zero_grad()
        loss.backward()
        opt.step()
        schedule.step()
    export(net, path)
    with torch.no_grad():
        held = load(folder, TEST, 6)
        src, ref = batch(held, 512)
        for v in (src, predict(net, src)):
            print('held-out MAE', (up(v)-ref)[:,:,12:-12,12:-12].abs().mean().item()*255)


if __name__ == '__main__':
    train(Path(sys.argv[1]), sys.argv[2])
