"""Collect per-frame device measurements and report percentiles with the standard library."""
import csv
from pathlib import Path
from statistics import mean, median
from math import ceil
import sys

ROOT = Path(__file__).parent


def parse(path):
    lines = path.read_text().splitlines()
    if not lines[-1].startswith('MIRROR '):
        raise ValueError('Incomplete capture')
    _, screen, mirror, n, peak = lines[-1].split()
    expected = {'426x240': 120, '1706x960': 24}[mirror]
    if screen != '1920x1080' or int(n) != expected or int(peak) < 10:
        raise ValueError(lines[-1])
    costs, quality = {}, {}
    for row in csv.reader(lines):
        if row and row[0].isdigit():
            costs[int(row[0])] = row[1:]
        elif row and row[0] in ('paired', 'proxy'):
            quality[int(row[1])] = row[0], row[2], row[3]
    for i in range(expected):
        score = quality[i] if expected == 24 or i%4 == 3 else ('', '', '')
        yield (path.stem, mirror, i, *costs[i], *score)


def collect(paths, dest):
    with dest.open('w', newline='') as stream:
        writer = csv.writer(stream, lineterminator='\n')
        writer.writerow('run mirror frame prepare_ms execute_ms restore_ms total_ms task cubic htp'.split())
        for path in paths:
            writer.writerows(parse(path))


def report(path):
    with path.open() as f:
        rows = list(csv.DictReader(f))
    for name, subset in [('all live', [r for r in rows if r['mirror'] == '426x240']),
                         ('paired', [r for r in rows if r['task'] == 'paired'])]:
        if not subset:
            continue
        print(name, len(subset))
        for k in ('prepare_ms', 'execute_ms', 'restore_ms', 'total_ms'):
            values = sorted(float(r[k]) for r in subset)
            print(k, 'median %.3f p95 %.3f max %.3f' %
                  (median(values), values[ceil(.95*len(values))-1], max(values)))
    for name in ('proxy', 'paired'):
        subset = [r for r in rows if r['task'] == name]
        if subset:
            a, b = [mean(float(r[k]) for r in subset) for k in ('cubic', 'htp')]
            print(name, len(subset), a, b, 100*(1-b/a) if a else None,
                  'worse', sum(float(r['htp']) > float(r['cubic']) for r in subset))


if __name__ == '__main__':
    if len(sys.argv) > 1:
        dest = Path(sys.argv[1])
        if len(sys.argv) > 2:
            collect(list(map(Path, sys.argv[2:])), dest)
        report(dest)
    else:
        report(ROOT/'sr4_live.csv')
