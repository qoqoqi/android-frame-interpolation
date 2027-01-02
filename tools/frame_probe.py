"""Android frame pacing probe. Python 3.10+, no third-party packages."""
import argparse
import csv
from datetime import datetime
from html import escape
import hashlib
import json
import math
import os
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def build(directory):
    sdk = Path(os.environ.get('ANDROID_HOME') or os.environ.get('ANDROID_SDK_ROOT') or
               Path.home() / 'AppData/Local/Android/Sdk')
    jar = sdk / 'platforms/android-35/android.jar'
    d8 = sdk / 'build-tools/35.0.0/lib/d8.jar'
    if not jar.exists() or not d8.exists():
        raise SystemExit('Set ANDROID_HOME with platforms/android-35 and build-tools/35.0.0')
    sources = [ROOT / 'tools/FrameProbe.java', ROOT / 'live/Live.java',
               ROOT / 'live/java/ServerJars.java', ROOT / 'live/java/Npu.java']
    if (ROOT / 'live/Spot.java').exists():  # AYN/Retroid edition
        sources.append(ROOT / 'live/Spot.java')
    subprocess.run(['javac', '-encoding', 'UTF-8', '--release', '11', '-cp', jar, '-d', directory,
                    *sources], check=True)
    # Compile against Live, but use the classes from the selected engine at runtime.
    subprocess.run(['java', '-cp', d8, 'com.android.tools.r8.D8', '--release', '--min-api', '31',
                    '--lib', jar, '--output', directory, directory / 'FrameProbe.class'], check=True)
    return directory / 'classes.dex'


EDITIONS = {
    'general': ('local.fg.control', '/data/local/tmp/fg_control'),
    'ayn': ('local.fg.control.ayn', '/data/local/tmp/fg_control_ayn'),
    'beta': ('local.fg.control.beta', '/data/local/tmp/fg_control_beta'),
}


def select_engine(shell, edition, engine):
    installed = []
    for name, (package, directory) in EDITIONS.items():
        if edition != 'auto' and name != edition:
            continue
        apk = shell(f'pm path {package} || true').splitlines()
        if any(re.fullmatch(r'package:/[a-zA-Z0-9_./=+~-]+', line) for line in apk):
            installed.append((package, directory))
    if not installed:
        raise SystemExit('Install and start Frame Interpolation 0.24 or later (or the AYN edition).')
    if len(installed) != 1:
        raise SystemExit('More than one edition is installed. Specify --edition general, ayn or beta.')
    package, directory = installed[0]
    broker = 'fg' + package.removeprefix('local.fg.control').replace('.', '_') + '_broker'
    if not shell(f'pidof {broker} || true'):
        raise SystemExit('Connect the selected app before measuring; old engine files can remain after its broker stops.')
    # The broker puts a selected replacement in trial/. Never combine a
    # replacement engine's classes with the bundled native library or shaders.
    if engine == 'trial' or (engine == 'auto' and shell(f'test -d {directory}/trial && echo yes || true') == 'yes'):
        directory += '/trial'
    if shell(f'test -r {directory}/engine.zip && test -r {directory}/liblive.so && echo yes || true') != 'yes':
        raise SystemExit('Engine files unavailable. Connect the app first (engine-pack builds only), and select an installed engine.')
    return package, directory


def capture(args):
    adb = [args.adb] + (['-s', args.serial] if args.serial else [])

    def run(*cmd, timeout=20):
        return subprocess.run(adb + list(cmd), capture_output=True, text=True, encoding='utf8',
                              errors='replace', timeout=timeout, check=True).stdout.strip()

    def shell(cmd):
        return run('shell', cmd)

    def thermal():
        raw = shell('dumpsys thermalservice | grep "Thermal Status"; dumpsys battery')
        fields = re.findall(r'^ *(Thermal Status|temperature|level): *(-?\d+)', raw, re.M)
        return ' '.join(f'{k}={v}' for k, v in fields) or 'unavailable'

    if shell('pidof fg_live fg_beta_live fg_ayn_live fg_probe || true'):
        raise SystemExit('Turn off interpolation in the app before running the probe.')
    if args.scene != 'check' and 'mWakefulness=Awake' not in shell('dumpsys power | grep mWakefulness='):
        raise SystemExit('Wake and unlock the device before running the probe.')
    package, directory = select_engine(shell, args.edition, args.engine)
    remote = shell('mktemp -d /data/local/tmp/fg_probe.XXXXXXXX')
    if not re.fullmatch(r'/data/local/tmp/fg_probe\.[a-zA-Z0-9]{8}', remote):
        raise SystemExit('Unexpected temporary path')
    try:
        with tempfile.TemporaryDirectory() as tmp:
            run('push', str(build(Path(tmp))), remote + '/probe.dex')
        shell(f'cp {directory}/*.spv {directory}/liblive.so {directory}/engine.zip {remote}/ && '
              f'chmod 444 {remote}/probe.dex {remote}/engine.zip')
        checksum = 'sha256sum engine.zip liblive.so *.spv'
        staged = shell(f'cd {remote} && {checksum}')
        if staged != shell(f'cd {directory} && {checksum}'):
            raise SystemExit('Engine changed during setup. Reconnect and repeat measurement.')
        digest = hashlib.sha256(staged.encode('ascii')).hexdigest()
        flags = '' if args.scene == 'game' else 'FG_NOREST=1'
        if args.low_latency:
            flags += ' FG_LOW_LATENCY=1'
        # Like the broker, isolate the Android 14+ system-display-library trial.
        # Its loader can terminate the process on OEMs whose extra jars are absent.
        if args.scene == 'game' and int(shell('getprop ro.build.version.sdk')) >= 34:
            answer = shell(f'CLASSPATH={remote}/engine.zip timeout 10 app_process / --nice-name=fg_probe '
                           'local.fg.control.ServerJars 2>&1 && echo FG_SERVERS_OK || true')
            if 'system display library loads' not in answer or 'FG_SERVERS_OK' not in answer.splitlines():
                flags += ' FG_NO_SERVERS=1'
        if shell('pidof fg_live fg_beta_live fg_ayn_live fg_probe || true'):
            raise SystemExit('Turn off interpolation in all editions before running the probe.')
        cmd = (f'CLASSPATH={remote}/probe.dex:{remote}/engine.zip FG_FPS=1 {flags} '
               f'timeout {args.seconds + 10} app_process / --nice-name=fg_probe FrameProbe '
               f'{remote} {args.scene} {args.seconds} {args.mode}')
        model = shell('getprop ro.product.model')
        version = shell(f'dumpsys package {package} | grep versionName || true').splitlines()
        version = version[0].strip() if version else 'versionName=unknown'
        meta = f'PROBE {model} {package} {version} engine={directory} engine-files-sha256={digest} {args.scene} {args.mode} {args.seconds}'
        print(meta, flush=True)
        before = thermal()
        result = run('shell', cmd, timeout=args.seconds + 20)
        return f'{meta}\n{result}\nSTART {before}\nEND {thermal()}'
    finally:
        shell(f'rm -f {remote}/* && rmdir {remote}')


def percentile(values, p):
    if values:
        return round(sorted(values)[math.ceil(len(values) * p / 100) - 1], 3)


def analyse(trace, warmup):
    frames, windows, notes = [], [], set()
    invalid = 0
    origin = None
    for line in trace.splitlines():
        if line.startswith('STAT '):
            windows.append(dict(re.findall(r'(\w+)=(-?[\d.]+)', line)))
        if line.startswith(('REST ', 'refresh now ')):
            notes.add('휴식 또는 주사율 변경 포함')
        match = re.fullmatch(r'([RM]) (\d+) (\d+) (\d+)(?: [\d.]+)?', line)
        if not match:
            continue
        stamp, shown, due = map(int, match.groups()[1:])
        # A truncated last line can still match the regex (e.g. a 14-digit
        # capture with only "1385" left of the due time). Do not use its budget.
        if due < stamp - 1_000_000_000:
            notes.add('잘린 예약 시각 제외')
            continue
        if origin is None:
            origin = stamp
        if shown < stamp or (frames and shown <= frames[-1][2]):
            invalid += 1
            continue
        if stamp - origin >= warmup * 1e9:
            frames.append((match[1], stamp, shown, due))
    if len(frames) < 2:
        raise ValueError('표시 기록 부족. 화면 켜짐, 앱 버전, 워밍업 시간을 확인하세요.')
    if invalid:
        notes.add('표시 시각 오류 또는 화면 꺼짐. 재측정 필요')
    request = re.search(r'^PROBE .* (interp|bypass) (\d+)$', trace, re.M)
    span = (frames[-1][2] - frames[0][2]) / 1e9
    if request and span < int(request[2]) - warmup - 1.5:
        notes.add('표시 표본 구간이 짧음. 화면 상태 확인 후 재측정')
    if not windows:
        notes.add('완료된 5초 통계 없음')
    if any(w.get('rest') == '1' for w in windows):
        notes.add('보간 대기 포함')
    gaps = [(b[2] - a[2]) / 1e6 for a, b in zip(frames, frames[1:])]
    real = [(t - s) / 1e6 for k, s, t, _ in frames if k == 'R']
    mid = [(t - s) / 1e6 for k, s, t, _ in frames if k == 'M']
    if not mid and (not request or request[1] != 'bypass'):
        notes.add('보간 표시 없음')
    # A midpoint belongs to the next real frame with the same capture stamp.
    pairs = [(a, b, c)
              for a, b, c in zip(frames, frames[1:], frames[2:])
              if a[0] == c[0] == 'R' and b[0] == 'M' and b[1] == c[1]]
    errors = [abs(2 * b[2] - a[2] - c[2]) / 2e6 for a, b, c in pairs]
    planned = [abs(2 * b[3] - a[3] - c[3]) / 2e6 for a, b, c in pairs]
    summary = {
        '측정 구간 (초)': round(span, 2), '출력 FPS': round(len(gaps) / span, 2),
        '원본 표시 수': len(real), '보간 표시 수': len(mid),
        '간격 P50 (ms)': percentile(gaps, 50), '간격 P95 (ms)': percentile(gaps, 95),
        '간격 P99 (ms)': percentile(gaps, 99), '최장 간격 (ms)': round(max(gaps), 3),
        '원본 지연 P95 (ms)': percentile(real, 95), '보간 지연 P95 (ms)': percentile(mid, 95),
        '중앙 배치 표본': len(errors), '중앙 오차 P95 (ms)': percentile(errors, 95),
        '예약 중앙 오차 P95 (ms)': percentile(planned, 95),
        '무효 표시 기록': invalid,
    }
    # Averages hide alternating one- and three-refresh gaps at 120 Hz.
    display = re.search(r'^DISPLAY \d+ \d+ ([0-9]+(?:\.[0-9]+)?)$', trace, re.M)
    if display and re.search(r'^PROBE .* (?:30|jitter30) interp \d+$', trace, re.M):
        hz = float(display[1])
        if min(abs(hz - 60), abs(hz - 120)) <= 1 and 'refresh now ' not in trace:
            ticks = round(hz / 60)
            misses = sum(round(gap * hz / 1000) != ticks for gap in gaps)
            summary['60fps 간격 이탈 수'] = misses
            summary['60fps 간격 이탈률 (%)'] = round(100 * misses / len(gaps), 2)
    if (display and abs(float(display[1]) - 120) <= 1 and 'refresh now ' not in trace
            and re.search(r'^PROBE .* (?:60|stall60) interp \d+$', trace, re.M)):
        # Nominal 120 Hz. Round half ticks down to keep the strict >12.5 ms boundary.
        # One three-tick gap and two two-tick gaps both leave two refreshes unfilled.
        extra = [max(0, math.ceil(g * 120 / 1000 - 0.5) - 1) for g in gaps]
        long = sum(n > 0 for n in extra)
        summary['12.5ms 초과 간격 수'] = long
        summary['12.5ms 초과 비율 (%)'] = round(100 * long / len(gaps), 3)
        summary['3주사 이상 간격 수'] = sum(n >= 2 for n in extra)
        summary['초과 주사 수'] = sum(extra)
        summary['원본 연속 표시'] = sum(a[0] == b[0] == 'R' for a, b in zip(frames, frames[1:]))
        summary['보간 연속 표시'] = sum(a[0] == b[0] == 'M' for a, b in zip(frames, frames[1:]))
        budgets = [(due - stamp) / 1e6 for k, stamp, _, due in frames if k == 'M']
        summary['보간 예약 여유 P50 (ms)'] = percentile(budgets, 50)
        summary['보간 예약 여유 P95 (ms)'] = percentile(budgets, 95)
    return summary, frames, windows, sorted(notes)


def report(trace, warmup, out):
    summary, frames, windows, notes = analyse(trace, warmup)
    meta = [s for s in trace.splitlines() if s.startswith(('PROBE ', 'DISPLAY ', 'GPU: ', 'START ', 'END '))]
    valid = not any('재측정' in n for n in notes)
    data = dict(device=meta, warmup=warmup, summary=summary, windows=windows, warnings=notes, valid=valid)
    (out / 'summary.json').write_text(json.dumps(data, ensure_ascii=False, indent=2), encoding='utf8')
    samples = []
    with (out / 'frames.csv').open('w', newline='', encoding='utf8') as f:
        writer = csv.writer(f)
        writer.writerow(['kind', 'capture_ns', 'shown_ns', 'due_ns', 'gap_ms', 'latency_ms', 'shown_minus_due_ms'])
        last = None
        for kind, stamp, shown, due in frames:
            gap = (shown - last) / 1e6 if last is not None else None
            writer.writerow([kind, stamp, shown, due, gap, (shown - stamp) / 1e6, (shown - due) / 1e6])
            if gap is not None:
                samples.append(gap)
            last = shown
    stride = max(1, math.ceil(len(samples) / 960))
    peaks = [max(samples[i:i+stride]) for i in range(0, len(samples), stride)]
    bars = ''.join(f'<rect x="{i}" y="{100-min(100,v*2):.2f}" width="1" height="{min(100,v*2):.2f}" '
                   f'fill="#188578"><title>{v:.2f} ms</title></rect>' for i, v in enumerate(peaks))
    cards = ''.join(f'<div>{k}<b>{v if v is not None else "—"}</b></div>' for k, v in summary.items())
    keys = 'in_fps out_fps lead rest gpu_p95 late worse lost dropped skipped wasted low_latency fifo_frames fifo_gaps fifo_misses'.split()
    rows = ''.join('<tr>' + ''.join(f'<td>{w.get(k, "—")}</td>' for k in keys) + '</tr>' for w in windows)
    html = f"""<!doctype html><meta charset="utf-8"><title>프레임 보간 실기 측정</title>
<style>body{{font:16px/1.6 system-ui;color:#183746;max-width:1100px;margin:4% auto;padding:1rem}}
section{{display:grid;grid-template-columns:repeat(auto-fit,minmax(200px,1fr));gap:10px}}
div{{background:#eef6f6;padding:12px;border-radius:8px}}b{{display:block;font-size:26px}}
table{{width:100%;text-align:right;border-collapse:collapse}}td,th{{border-bottom:1px solid #ddd;padding:5px}}
strong{{color:#ae4813}}svg{{background:#f6f9fa;width:100%;height:180px}}</style>
<h1>프레임 보간 실기 측정</h1>{'<br>'.join(map(escape, meta))}
<p><strong>{' · '.join(notes)}</strong></p>
<h2>표시 기록 · 첫 {warmup}초 제외</h2><section>{cards}</section>
<p>지연은 캡처부터 표시까지입니다. 중앙 오차는 보간 프레임이 양옆 원본 표시 시각의 중간점에서 벗어난 시간입니다.</p>
<h2>출력 간격</h2><svg viewBox="0 0 {len(peaks)} 100" preserveAspectRatio="none">{bars}</svg>
<p>가로축은 표시 순서, 막대 하나는 {stride}개 간격의 최댓값입니다. 세로축 범위는 0~50ms입니다.</p>
<h2>엔진 통계 · 워밍업 포함, 완료된 5초 구간</h2>
<table><tr>{''.join('<th>'+k+'</th>' for k in keys)}</tr>{rows}</table>
<p>gpu_p95 단위는 ms, late는 예정 시각보다 한 주기를 초과해 늦은 비율(%), lost는 표시 누락 수입니다. FIFO에서 fifo_gaps는 1.5주사 이상 간격 수, fifo_misses는 제때 제출된 연속 프레임에서 발생한 간격 수입니다.</p>"""
    (out / 'report.html').write_text(html, encoding='utf8')
    print(summary, notes, out / 'report.html')
    return valid


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--adb', default='adb')
    parser.add_argument('-s', '--serial')
    parser.add_argument('--edition', choices=['auto', *EDITIONS], default='auto')
    parser.add_argument('--engine', choices=['auto', 'bundled', 'trial'], default='auto')
    parser.add_argument('--scene', choices=['check', '30', 'jitter30', '40', '60', 'stall60', '65', '70', 'sweep', 'game'], default='30')
    parser.add_argument('--mode', choices=['interp', 'bypass'], default='interp')
    parser.add_argument('--low-latency', action='store_true', help='enable the optional 60-to-120 low-latency path')
    parser.add_argument('--seconds', type=int, default=20)
    parser.add_argument('--warmup', type=int, default=2)
    parser.add_argument('--trace', type=Path, help='analyse a saved trace without ADB or the SDK')
    parser.add_argument('--out', type=Path)
    args = parser.parse_args()
    if not 6 <= args.seconds <= 600 or args.warmup < 0 or (not args.trace and args.warmup >= args.seconds):
        parser.error('6 <= seconds <= 600, 0 <= warmup < seconds')
    try:
        trace = args.trace.read_text(encoding='utf8') if args.trace else capture(args)
        if not args.trace and args.scene == 'check':
            print(trace)
            return
        out = args.out or Path('out') / datetime.now().strftime('probe-%Y%m%d-%H%M%S-%f')
        out.mkdir(parents=True, exist_ok=False)
        if not args.trace:
            (out / 'run.trace').write_text(trace, encoding='utf8')
        if not report(trace, args.warmup, out):
            parser.exit(2, 'Incomplete presentation feedback. Check report.html and repeat.\n')
    except subprocess.CalledProcessError as e:
        parser.exit(1, f'{e.cmd[0]} failed ({e.returncode}): {e.stderr or e.stdout or ""}\n')
    except (OSError, ValueError, subprocess.TimeoutExpired) as e:
        parser.exit(1, f'{e}\n')


if __name__ == '__main__':
    main()
