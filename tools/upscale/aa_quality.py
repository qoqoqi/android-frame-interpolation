"""Compare matched SKULL 2x and 2x+AA against independently captured 4x."""
import csv
from pathlib import Path
from statistics import mean
import sys

import cv2 as cv
import numpy as np

from scene_quality import frames, thumbnail, match, compare


def run(folder, action):
    two = frames(folder/'scene480.rgb', 480, 852)
    four = frames(folder/'scene960.rgb', 960, 1706)
    if action == 'match':
        bank = np.stack([thumbnail(x) for x in two])
        with (folder/'aa_pairs.csv').open('w', newline='') as f, (folder/'in.rgb').open('wb') as raw:
            writer = csv.writer(f, lineterminator='\n')
            writer.writerow(['ref', 'two', 'distance'])
            for k, ref in enumerate(four):
                i, dist = match(bank, ref)
                writer.writerow([k, i, dist])
                raw.write(two[i].tobytes())
        return
    if action not in ('score','direct'):
        raise ValueError(action)
    aa = frames(folder/'out.rgb', 480, 852)
    direct = action == 'direct'
    if direct:
        game = frames(folder/'direct.rgb', 480, 852)
        staged = frames(folder/'staged.rgb', 480, 852)
        if len(game) != len(four) or not np.array_equal(game, staged):
            raise ValueError('direct/staged mismatch')
    with (folder/'aa_pairs.csv').open() as f:
        pairs = list(csv.DictReader(f))
    if len(aa) != len(four) or len(aa) != len(pairs):
        raise ValueError('frame count mismatch')
    filename = 'direct_quality.csv' if direct else 'aa_quality.csv'
    with (folder/filename).open('w', newline='') as f:
        writer = csv.writer(f, lineterminator='\n')
        writer.writerow(['ref', 'two', 'distance', 'method', 'mae', 'edge_mae', 'psnr', 'delta'])
        for k, row in enumerate(pairs):
            i = int(row['two'])
            if k != int(row['ref']):
                raise ValueError('frame order mismatch')
            ref = cv.resize(four[k], (1704,960), interpolation=cv.INTER_AREA)[480:900,512:1192]
            mask = cv.morphologyEx(cv.cvtColor(ref, cv.COLOR_RGB2GRAY), cv.MORPH_GRADIENT,
                                   np.ones((3,3), np.uint8)) >= 24
            outputs = [('2x',two[i]), ('aa',aa[k])]
            if direct:
                outputs.append(('game', game[k]))
            for name, img in outputs:
                crop = cv.resize(img, (1704,960), interpolation=cv.INTER_CUBIC)[480:900,512:1192]
                writer.writerow([*row.values(), name, *compare(crop, ref, mask),
                                 cv.absdiff(img, two[i])[240:450,256:596].mean()])


def report(folder, direct=False):
    filename = 'direct_quality.csv' if direct else 'aa_quality.csv'
    with (folder/filename).open() as f:
        rows = list(csv.DictReader(f))
    for limit in (2, 3, float('inf')):
        for name in ('2x', 'aa', 'game'):
            group = [r for r in rows if r['method'] == name and float(r['distance']) <= limit]
            if group:
                print(limit, name, len(group), *(round(mean(float(r[k]) for r in group), 5)
                      for k in ('mae','edge_mae','psnr','delta')))


if __name__ == '__main__':
    folder = Path(sys.argv[1])
    if sys.argv[2] not in ('report', 'direct-report'):
        run(folder, sys.argv[2])
    if sys.argv[2] != 'match':
        report(folder, sys.argv[2].startswith('direct'))
