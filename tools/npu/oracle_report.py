"""Recompute candidate-selection bounds from the per-triplet RGB error totals."""
import csv
import sys
from collections import Counter
from pathlib import Path


def report(path):
    with Path(path).open(encoding='utf-8') as stream:
        rows = list(csv.DictReader(stream))
    assert rows
    for r in rows:
        e = {key: int(v) for key, v in r.items() if key not in ('source', 'sha256', 'fps')}
        assert e['engine'] >= e['grid80'] >= e['six'] >= e['grid320'] >= e['pixel']
        assert e['engine'] >= e['warp'] >= e['four'] >= e['six']
        assert e['engine'] >= e['still'] >= e['six']
        assert sum(v for key, v in e.items() if key.startswith('cells_')) == 14400

    def show(label, group, prefix=''):
        def total(key):
            return sum(int(r[prefix+key]) for r in group)
        n = total('pixels')
        base = total('engine')
        if not base:
            return
        names = ['still', 'warp', 'four', 'six', 'pixel']
        if not prefix:
            names.extend(['grid80', 'grid320'])
        gains = ' '.join(f'{name}={100*(1-total(name)/base):.2f}%' for name in names)
        print(f'{label} n={len(group)} pixels={n} MAE={base/(3*n):.4f} -> {total("six")/(3*n):.4f} {gains}')

    for source in sorted({r['source'] for r in rows}):
        show(source, [r for r in rows if r['source'] == source])
    show('All', rows)
    show('Moving edges', rows, 'moving_')
    show('Character regions', [r for r in rows if int(r['character_pixels'])], 'character_')
    active = [r for r in rows if min(int(r['a']), int(r['b'])) >= 3*int(r['pixels'])
              and min(int(r['a']), int(r['b'])) * 4 >= max(int(r['a']), int(r['b']))]
    show('Both sides change', active)
    show('Both sides change, edges', active, 'moving_')
    show('Both sides change, character regions', [r for r in active if int(r['character_pixels'])], 'character_')
    ranked = sorted(rows, key=lambda r: int(r['ab_change']))
    show('Largest input changes', ranked[-len(rows)//4:])
    show('Smallest input changes', ranked[:len(rows)//4])
    for prefix in ('moving_', 'character_'):
        print(prefix, 'frames worse under six:', sum(int(r[prefix+'six']) > int(r[prefix+'engine']) for r in rows))
    counts = Counter()
    for r in rows:
        counts.update({k: int(v) for k, v in r.items() if k.startswith('cells_')})
    print('Cell choices (%)', {k: round(100*v/sum(counts.values()), 2) for k, v in counts.items()})


if __name__ == '__main__':
    report(sys.argv[1])
