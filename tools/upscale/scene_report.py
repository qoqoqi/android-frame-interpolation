"""Summarize sample.sh logs. Arguments: input directory and accepted run tags."""
import csv
import re
import sys
from pathlib import Path
from statistics import mean, median, quantiles


def summarize(folder, tag, power):
    raw = (folder / (tag + '.txt')).read_text()
    samples = [list(map(float, p.split())) for p in re.findall(r'^P (.*)', raw, re.M)]
    if len(samples) != 48:
        raise ValueError(tag + ': incomplete power log')
    watts = []
    for t, ua, uv, ba, bv in samples:
        watts.append(ua * uv / 1e12)
        power.writerow([tag, round(t-samples[0][0], 3), int(ua), int(uv), int(ba), int(bv)])
    ts = sorted({int(t) for t in re.findall(r'^T (\d+)', raw, re.M) if 0 < int(t) < 10**18})
    if ts:
        ts = [t for t in ts if t >= ts[-1] - 11_000_000_000]
    logs = re.findall(r'\[\s*([\d.]+)\].*Host GPU, the last 300 VBlanks in ([\d.]+) s: '
                      r'at work (\d+)% of the time, ([\d.]+) ms a VBlank, without the copies; '
                      r'main window: (\d+) frames of (\d+x\d+).*scale (\d+)x,', raw)
    scale = {'a':'1', 'b':'2', 'c':'4', 'n':'1', 'd':'1', 'e':'2', 'f':'2', 'g':'2', 'h':'2'}[tag[0]]
    if len(logs) < 4 or float(logs[0][0]) >= float(logs[-2][0]) or any(
            r[6] != scale or abs(float(r[1])-5) > .2 for r in logs[-2:]):
        raise ValueError(tag + ': verify foreground, resolution and VBlank windows')
    duration = float(logs[-1][0])-float(logs[-3][0])
    if not 9.6 < duration < 10.4 or len(ts) < 2 or ts[-1]-ts[0] < 10e9:
        raise ValueError(tag + ': insufficient coverage')
    gpu = []
    if tag[0] in 'ndefgh':
        trace = (folder / (tag + '.csv')).read_text()
        trace = re.sub(r'SCENE \d+ \d+ \d+\n', '', trace)
        gpu = [list(map(float, line.split(',')[1:])) for line in trace.splitlines()
               if line.startswith('gpu,')]
        # Use steady state after startup and the launcher transition.
        gpu = [r for r in gpu if 5000 <= r[1]-gpu[0][1] <= 18000]
    extra = []
    if tag[0] in 'efgh':
        timings = {int(r[0]): [float(r[2]), float(r[4])] for r in csv.reader(trace.splitlines())
                   if len(r) == 5 and r[0].isdigit()}
        for values in zip(*(timings[int(t[0])] for t in gpu)):
            extra.extend([median(values), quantiles(values, n=100, method='inclusive')[94]])
    return [tag, logs[-1][5], mean(watts), mean(float(r[2]) for r in logs[-2:]),
            mean(float(r[3]) for r in logs[-2:]), 600/duration,
            sum(int(r[4]) for r in logs[-2:])/duration,
            len(ts), (ts[-1]-ts[0])/1e9, (len(ts)-1)*1e9/(ts[-1]-ts[0]),
            mean(r[2]+r[3] for r in gpu) if gpu else '',
            (gpu[-1][0]-gpu[0][0])*1000/(gpu[-1][1]-gpu[0][1]) if gpu else ''] + extra


def main(folder, tags):
    aa = any(t[0] in 'efgh' for t in tags)
    direct = any(t[0] in 'gh' for t in tags)
    prefix = 'direct' if direct else 'aa' if aa else 'scene'
    with (folder/f'{prefix}_runs.csv').open('w', newline='') as runs, \
            (folder/f'{prefix}_power.csv').open('w', newline='') as samples:
        out, power = [csv.writer(f, lineterminator='\n') for f in (runs, samples)]
        power.writerow('tag seconds usb_uA usb_uV battery_uA battery_uV'.split())
        extra = ['htp_p50_ms', 'htp_p95_ms', 'pipeline_p50_ms', 'pipeline_p95_ms'] if aa else []
        out.writerow('tag surface usb_W host_pct host_ms vblank_hz submitted_fps presents span_s '
                     'present_fps sr_vk_ms sr_fps'.replace('sr_', 'aa_' if aa else 'sr_').split() + extra)
        for tag in tags:
            row = summarize(folder, tag, power)
            if aa and tag[0] not in "efgh":
                row.extend([""]*len(extra))
            out.writerow([round(v, 4) if isinstance(v, float) else v for v in row])
    if aa:
        from aa_quality import report
        report(folder, direct)
        return
    with (folder/'scene_quality.csv').open() as f:
        rows = list(csv.DictReader(f))
    for limit in (2, 3, float('inf')):
        for method in ('1x', '2x', 'sr'):
            group = [r for r in rows if r['method'] == method and
                     max(float(r[k]) for k in ('one_distance', 'two_distance')) <= limit]
            if group:
                print(limit, method, len(group), *(round(mean(float(r[k]) for r in group), 3)
                      for k in ('mae', 'edge_mae', 'psnr')))


if __name__ == '__main__':
    main(Path(sys.argv[1]), sys.argv[2:])
