"""Match the rotating kart silhouette before scoring, independently of SR output."""
import csv
import sys
from pathlib import Path

import cv2 as cv
import numpy as np


def frames(path, h, w):
    return np.memmap(path, mode='r', dtype=np.uint8).reshape(-1, h, w, 3)


def thumbnail(image):
    thumb = cv.resize(image, (160, 90), interpolation=cv.INTER_AREA)
    return cv.GaussianBlur(thumb[44:85, 48:112], (5, 5), 1).astype(np.float32)


def match(bank, ref):
    delta = np.mean(np.abs(bank-thumbnail(ref)), axis=(1, 2, 3))
    i = int(delta.argmin())
    return i, float(delta[i])


def compare(image, ref, mask):
    diff = cv.absdiff(image, ref)
    return diff.mean(), diff[mask].mean(), cv.PSNR(image, ref)


def main(folder, action):
    cv.setNumThreads(4)
    one, two, four = [frames(folder/f'scene{h}.rgb', h, w) for h,w in [(240,426),(480,852),(960,1706)]]
    if action == 'match':
        banks = [np.stack([thumbnail(x) for x in images]) for images in (one, two)]
        with (folder/'matches.csv').open('w', newline='') as f, (folder/'matched.rgb').open('wb') as raw:
            writer = csv.writer(f, lineterminator='\n')
            writer.writerow(['ref','one','one_distance','two','two_distance'])
            for k, ref in enumerate(four):
                i, a = match(banks[0], ref)
                j, b = match(banks[1], ref)
                writer.writerow([k,i,a,j,b])
                raw.write(one[i].tobytes())
    elif action == 'score':
        sr = frames(folder/'restored.rgb', 960, 1704)
        if len(sr) != len(four):
            raise ValueError('Unexpected SR result count')
        with (folder/'matches.csv').open() as f, (folder/'scene_quality.csv').open('w', newline='') as out:
            rows = csv.DictReader(f)
            writer = csv.writer(out, lineterminator='\n')
            writer.writerow([*rows.fieldnames,'method','mae','edge_mae','psnr'])
            for k, r in enumerate(rows):
                if k != int(r['ref']):
                    raise ValueError('Unexpected reference order')
                def crop(im, interpolation=cv.INTER_CUBIC):
                    return cv.resize(im, (1704,960), interpolation=interpolation)[480:900,512:1192].copy()
                ref = crop(four[k], cv.INTER_AREA)
                mask = cv.morphologyEx(cv.cvtColor(ref, cv.COLOR_RGB2GRAY), cv.MORPH_GRADIENT,
                                       np.ones((3,3), np.uint8)) >= 24
                for name, img in [('1x',one[int(r['one'])]), ('2x',two[int(r['two'])]), ('sr',sr[k])]:
                    writer.writerow([*r.values(),name,*compare(crop(img),ref,mask)])
    else:
        raise ValueError('Use match or score')


if __name__ == '__main__':
    main(Path(sys.argv[1]), sys.argv[2])
