"""Check exported HWIO weights and HTP/Vulkan RGB output against a CPU reference."""
import sys
from pathlib import Path

import cv2 as cv
import numpy as np

from scene_quality import frames


def read_layers(path):
    layers = []
    with path.open('rb') as f:
        for c, o in [(4,16), (16,16), (16,4)]:
            scale = np.fromfile(f, '<f4', 1)[0]
            weights = np.fromfile(f, 'u1', 9*c*o).reshape(3,3,c,o).astype('f')-128
            bias = np.fromfile(f, '<i4', o)
            if len(bias) != o or not 0 < scale < 1:
                raise ValueError('bad model')
            layers.append((weights, bias, scale))
        if f.read(1):
            raise ValueError('trailing model data')
    return layers


def reference(src, layers):
    import torch
    from torch.nn.functional import conv2d, pixel_shuffle, pixel_unshuffle
    gray = (src.astype('i') @ np.array([77,150,29], dtype='i')+128) >> 8
    z = pixel_unshuffle(torch.from_numpy(gray).float()[None,None], 2)
    for j, (w,b,s) in enumerate(layers):
        y = conv2d(z, torch.from_numpy(w).permute(3,2,0,1), torch.from_numpy(b).float(), padding=1)
        z = (y*float(s)).round().clamp(*((-128,127) if j == 2 else (0,255)))
    delta = pixel_shuffle(z,2)[0,0].numpy()
    delta[:6] = delta[-6:] = 0
    delta[:,:6] = delta[:,-6:] = 0
    return (src+delta[:,:,None]).clip(0,255).astype('u1')


def verify(folder):
    layers = read_layers(Path(__file__).with_name('aa.bin'))
    src, out = [frames(folder/f,480,852) for f in ('in.rgb','out.rgb')]
    if not len(src) or len(src) != len(out):
        raise ValueError('bad frame count')
    errors = []
    for a,b in zip(src,out):
        diff = cv.absdiff(reference(a,layers),b)
        errors.append((diff.mean(), diff.max()))
        if diff[:6].any() or diff[-6:].any() or diff[:,:6].any() or diff[:,-6:].any():
            raise ValueError('border changed')
    print('frames, MAE, max', len(errors), np.mean(errors,axis=0)[0], max(x[1] for x in errors))


if __name__ == '__main__':
    verify(Path(sys.argv[1]))
