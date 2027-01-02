"""Score raw RGB frames actually returned by sr4 on the device."""
import csv
import sys
from pathlib import Path

import cv2 as cv
import numpy as np

from replay import TEST, gradient, samples



def main(clips, out):
    with (out/'test.out').open('rb') as stream, (out/'scores.csv').open('w', newline='') as f:
        writer = csv.writer(f, lineterminator='\n')
        writer.writerow(['clip', 'index', 'height', 'method', 'mae', 'edge_mae', 'psnr'])
        for source, i, original in ((s, i, im) for s in TEST for i, im in samples(clips/(s+".mp4"), 6)):
            ref = cv.resize(original, (1704, 960), interpolation=cv.INTER_AREA)
            low = cv.resize(ref, (426, 240), interpolation=cv.INTER_AREA)
            raw = stream.read(1704*960*3)
            device = np.frombuffer(raw, np.uint8).reshape(960, 1704, 3)[:, :, ::-1]
            cubic = cv.resize(low, (1704, 960), interpolation=cv.INTER_CUBIC)
            sharp = cv.addWeighted(cubic, 1.5, cv.GaussianBlur(cubic, (5, 5), 1), -.5, 0)
            for h, w in [(960, 1704), (1080, 1920)]:
                target = ref if h == 960 else original
                mask = gradient(target) >= 24
                if h == 1080:
                    cubic = cv.resize(low, (w, h), interpolation=cv.INTER_CUBIC)
                    sharp = cv.addWeighted(cubic, 1.5, cv.GaussianBlur(cubic, (5, 5), 1), -.5, 0)
                for name, estimate in [('cubic', cubic), ('sharp', sharp), ('htp', device)]:
                    image = cv.resize(estimate, (w, h), interpolation=cv.INTER_CUBIC)
                    err = cv.absdiff(target, image)
                    writer.writerow([source, i, h, name, err.mean(), err[mask].mean(), cv.PSNR(target, image)])
        if stream.read(1):
            raise ValueError('Unexpected extra frames')


if __name__ == '__main__':
    main(*map(Path, sys.argv[1:]))
