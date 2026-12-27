"""Summarise the checked-in scores and check coverage without GPU dependencies."""
import csv
from pathlib import Path
from statistics import mean
import sys

root = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).parent
with (root/'sources.csv').open() as f:
    sources = list(csv.DictReader(f))
with (root/'quality.csv').open() as f:
    rows = list(csv.DictReader(f))
test = {s['source'] for s in sources if s['split'] == 'test'}
methods = ('linear', 'cubic', 'sharp', 'cnn')
if len({s['sha256'] for s in sources}) != 8 or len(test) != 4 or len(rows) != 768:
    raise ValueError('Expected 8 distinct clips and 768 measurements')
for s in test:
    frames = {r['frame'] for r in rows if r['source'] == s}
    for h in ('540', '720'):
        for method in methods:
            group = [r for r in rows if (r['source'], r['height'], r['method']) == (s, h, method)]
            if len(group) != 24 or len(frames) != 24 or {r['frame'] for r in group} != frames:
                raise ValueError((s, h, method))
for h in ('540', '720'):
    for method in methods:
        group = [r for r in rows if r['height'] == h and r['method'] == method]
        print(h, method, *(round(mean(float(r[k]) for r in group), 4) for k in ('mae', 'psnr', 'edge_mae')))
    for s in sorted(test):
        print(h, s, *(round(mean(float(r['mae']) for r in rows if
                             (r['source'], r['height'], r['method']) == (s, h, method)), 4)
                      for method in methods))
