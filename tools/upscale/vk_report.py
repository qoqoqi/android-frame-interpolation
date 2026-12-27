"""Collect Duo sr4 Vulkan logs or recheck the included per-frame measurements."""
import csv
from math import ceil
from pathlib import Path
from statistics import mean, median
import sys

ROOT = Path(__file__).parent
PHASES = ('prepare', 'execute', 'restore', 'total')
HEADER = ['mode', 'run', 'frame'] + [p+'_'+k for p in ('vk', 'cpu') for k in PHASES]
HEADER += ['sum_abs', 'max_abs', 'cubic_mae', 'vk_mae']


def parse(path, mode, run):
    lines = path.read_text().splitlines()
    count = 24 if mode in ('pair', 'clip') else 120
    if mode != 'clip':
        shape = '1706x960' if mode == 'pair' else '426x240'
        if not lines or not lines[-1].startswith(f'MIRROR 1920x1080 {shape} {count} '):
            raise ValueError(f'Incomplete run {path}')
    groups = {'vk': {}, 'compare': {}, 'paired': {}}
    for row in csv.reader(lines):
        if not row:
            continue
        if row[0].isdigit():
            row.insert(0, 'vk')
        if row[0] in groups:
            group = groups[row[0]]
            frame = int(row[1])
            if frame in group:
                raise ValueError(f'Duplicate {row[:2]}')
            group[frame] = row[2:]
    for key, group in groups.items():
        needed = key == 'vk' or (key == 'compare' and mode != 'only') or (key == 'paired' and mode == 'pair')
        if set(group) != (set(range(count)) if needed else set()):
            raise ValueError(f'Bad frame set for {path} {key}')
    for i in range(count):
        yield [mode, run, i, *groups['vk'][i], *groups['compare'].get(i, ['']*6),
               *groups['paired'].get(i, ['', ''])]


def report(rows):
    for mode in ('both', 'only', 'pair', 'clip'):
        group = [r for r in rows if r['mode'] == mode]
        if not group:
            continue
        print(mode, len(group))
        for prefix in (['vk'] if mode == 'only' else ['vk', 'cpu']):
            for key in PHASES:
                v = sorted(float(r[prefix+'_'+key]) for r in group)
                print(prefix, key, 'p50 %.4f p95 %.4f max %.4f' %
                      (median(v), v[ceil(len(v)*.95)-1], v[-1]))
            print(prefix, 'over 8.33 / 16.67 ms', sum(x>1000/120 for x in v), sum(x>1000/60 for x in v))
        if mode != 'only':
            print('RGB difference sum/peak', sum(int(r['sum_abs']) for r in group),
                  max(int(r['max_abs']) for r in group))
        if mode == 'pair':
            a, b = (mean(float(r[k]) for r in group) for k in ('cubic_mae', 'vk_mae'))
            print('cubic, Vulkan, reduction %', a, b, (1-b/a)*100)


if __name__ == '__main__':
    dest = ROOT/'sr4_vk.csv'
    if len(sys.argv) > 1:
        folder = Path(sys.argv[1])
        dest = folder/'sr4_vk.csv'
        with dest.open('w', newline='') as f:
            writer = csv.writer(f, lineterminator='\n')
            writer.writerow(HEADER)
            for mode in ('both', 'only', 'pair'):
                for path in sorted(folder.glob(mode+'[0-9]*.log')):
                    writer.writerows(parse(path, mode, int(path.stem[len(mode):])))
            if (folder/'clip.log').is_file():
                writer.writerows(parse(folder/'clip.log', 'clip', 1))
    with dest.open() as f:
        report(list(csv.DictReader(f)))
