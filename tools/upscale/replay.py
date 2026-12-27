"""Train small luma residual models and replay disjoint 1080p gameplay references."""
import argparse
import csv
import hashlib
from pathlib import Path

import cv2 as cv
import numpy as np
import torch
from torch import nn
from torch.nn import functional as F

TRAIN = ('3vi6o5', '6a362u', 'dtb7wc', 'dwc614')
TEST = ('50ouyb', 'b2s5lv', 'f5toxl', 'i9z3pe')
AREA = cv.INTER_AREA


def samples(path, count):
    cap = cv.VideoCapture(str(path))
    try:
        w, h, n = [int(cap.get(k)) for k in (3, 4, 7)]
        if w < 1920 or h < 1080 or n < count:
            raise ValueError(path)
        for j in range(count):
            i = int(n * (j + .5) / count)
            cap.set(1, i)
            ok, frame = cap.read()
            if not ok or round(cap.get(1)) != i + 1:
                raise ValueError((path, i))
            height = w * 9 // 16
            y = (h - height) // 2
            yield i, cv.resize(frame[y:y+height], (1920, 1080), interpolation=AREA)
    finally:
        cap.release()


def tensor(x):
    return torch.as_tensor(x, device='cuda').float()[None, None] / 255


def model(scale):
    return nn.Sequential(nn.PixelUnshuffle(1 if scale == 2 else 2),
                         nn.Conv2d(1 if scale == 2 else 4, 24, 3, padding=1), nn.ReLU(),
                         nn.Conv2d(24, 16, 3, padding=1), nn.ReLU(),
                         nn.Conv2d(16, scale**2, 3, padding=1), nn.PixelShuffle(scale)).cuda()


def reduce_area(ref, scale):
    if scale == 2:
        return F.avg_pool2d(ref, 2)
    # Exact 3-to-2 area resampling along each axis.
    for axis in (-1, -2):
        a, b, c = ref.unflatten(axis, (-1, 3)).unbind(axis)
        ref = torch.stack(((2*a+b)/3, (b+2*c)/3), dim=axis).flatten(axis-1, axis)
    return ref


def train(inputs, scale, steps):
    torch.manual_seed(42)
    net = model(scale)
    opt = torch.optim.Adam(net.parameters(), lr=.002)
    schedule = torch.optim.lr_scheduler.CosineAnnealingLR(opt, steps)
    for step in range(steps):
        k = torch.randint(len(inputs), (48,), device='cuda')
        y = torch.randint(12, 1080-60, (48,), device='cuda') // 6 * 6
        x = torch.randint(12, 1920-60, (48,), device='cuda') // 6 * 6
        t = torch.arange(48, device='cuda')
        ref = inputs[k[:, None, None], y[:, None, None]+t[None, :, None],
                     x[:, None, None]+t[None, None, :]].float()[:, None] / 255
        low = reduce_area(ref, scale)
        base = F.interpolate(low, size=48, mode='bicubic', align_corners=False)
        loss = F.l1_loss((net(low)+base)[:, :, 9:-9, 9:-9], ref[:, :, 9:-9, 9:-9])
        opt.zero_grad()
        loss.backward()
        opt.step()
        schedule.step()
    print(scale, loss.item(), flush=True)
    return net.eval()


def gray(img):
    return cv.cvtColor(img, cv.COLOR_BGR2GRAY)


def gradient(img):
    return cv.morphologyEx(gray(img), cv.MORPH_GRADIENT, np.ones((3, 3), np.uint8))


def compare(low, net):
    size = (1920, 1080)
    yield 'linear', cv.resize(low, size, interpolation=cv.INTER_LINEAR)
    base = cv.resize(low, size, interpolation=cv.INTER_CUBIC)
    yield 'cubic', base
    blur = cv.GaussianBlur(base, (5, 5), 1)
    yield 'sharp', cv.addWeighted(base, 1.5, blur, -.5, 0)
    with torch.no_grad():
        residual = net(tensor(gray(low)))[0, 0].cpu().numpy() * 255
    yield 'cnn', np.clip(np.rint(base + residual[..., None]), 0, 255).astype(np.uint8)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('clips', type=Path)
    parser.add_argument('out', type=Path)
    parser.add_argument('--steps', type=int, default=3000)
    args = parser.parse_args()
    args.out.mkdir(exist_ok=True, parents=True)
    cv.setNumThreads(4)
    torch.backends.cudnn.deterministic = True
    print(torch.cuda.get_device_name(), torch.__version__, cv.__version__, flush=True)
    paths = {s: args.clips / (s + '.mp4') for s in TRAIN + TEST}
    with (args.out / 'sources.csv').open('w', newline='') as f:
        writer = csv.writer(f, lineterminator='\n')
        writer.writerow(['source', 'split', 'sha256'])
        for s, path in paths.items():
            with path.open('rb') as stream:
                writer.writerow([s, 'train' if s in TRAIN else 'test', hashlib.file_digest(stream, 'sha256').hexdigest()])
    data = torch.as_tensor(np.stack([gray(frame) for s in TRAIN for _, frame in samples(paths[s], 24)]), device='cuda')
    models = {h: train(data, scale, args.steps) for h, scale in [(540, 2), (720, 3)]}
    for h, net in models.items():
        torch.save(net.state_dict(), args.out / f'{h}.pt')
    with (args.out / 'quality.csv').open('w', newline='') as f:
        writer = csv.writer(f, lineterminator='\n')
        writer.writerow(['source', 'frame', 'height', 'method', 'mae', 'psnr', 'edge_mae'])
        for s in TEST:
            for i, ref in samples(paths[s], 24):
                mask = gradient(ref) >= 24
                for h, net in models.items():
                    low = cv.resize(ref, (h * 16 // 9, h), interpolation=AREA)
                    for name, pred in compare(low, net):
                        err = cv.absdiff(ref, pred)
                        writer.writerow([s, i, h, name, err.mean(), cv.PSNR(ref, pred), err[mask].mean()])
            print(s, flush=True)


if __name__ == '__main__':
    main()
