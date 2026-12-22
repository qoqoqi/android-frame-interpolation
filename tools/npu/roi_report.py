"""Validate coverage and report RGB error reductions. Standard library only."""
from collections import Counter
import csv
from pathlib import Path
import sys


def load(path):
    with open(path, newline='') as stream:
        rows = list(csv.DictReader(stream))
    keys = [(r['source'], r['middle']) for r in rows]
    counts = Counter((r['source'], int(r['window'])) for r in rows)
    if (len(set(keys)) != 192 or len(rows) != 192 or len(set(k[0] for k in keys)) != 8
            or any(counts[s, w] != 4 for s, _ in keys for w in range(6))):
        raise ValueError('Expected 8 clips x 6 windows x 4 unique middle frames')
    for r in rows:
        for name in ('center', 'change', 'edge', 'error', 'oracle'):
            previous = 0
            for pct in (10, 20, 40):
                gain = int(r[f'{name}_{pct}_gain'])
                if not previous <= gain <= int(r[f'oracle_{pct}_gain']) <= int(r['six_gain']) <= int(r['engine']):
                    raise ValueError((r['source'], r['middle'], name, pct))
                previous = gain
    return rows


def report(rows, label, pct):
    def total(key):
        return sum(int(r[key]) for r in rows)

    def reduction(key):
        return 100 * total(key) / total('engine')

    names = ('center', 'change', 'edge')
    columns = [f'error_{pct}_mass', 'six_gain', f'oracle_{pct}_gain']
    columns += [f'{name}_{pct}_{method}' for method in ('gain', 'dense') for name in names]
    columns.append('dense_gain')
    print(f'{label:8} {pct:2}%', ' '.join(f'{reduction(k):6.2f}' for k in columns))


if __name__ == '__main__':
    data = load(sys.argv[1] if len(sys.argv) > 1 else Path(__file__).resolve().parents[2]/'docs/roi.csv')
    print('clip      ROI   mass    six   best center change   edge    cN6   chN6    eN6 allN6')
    for source in sorted({r['source'] for r in data}):
        report([r for r in data if r['source'] == source], source, 20)
    for budget in (10, 20, 40):
        report(data, 'ALL', budget)
    for key in ('center_20_dense', 'change_20_dense', 'edge_20_dense', 'dense_gain'):
        print(key, 'worse frames:', sum(int(r[key]) < 0 for r in data))
