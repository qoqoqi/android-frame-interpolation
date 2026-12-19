"""Measure plan variants on a connected device.

usage: python device.py <adb> <serial> <bin_dir> <cases_dir> <out.json> [--profile] [--interval-ms N] [--cases a,b] name=json_kwargs ...
bin_dir holds fg_img_host and spv/. Works in /data/local/tmp/fg_own3 and removes it at the end.
"""
import sys, json, subprocess, tempfile, argparse
from pathlib import Path
import numpy as np
from PIL import Image
sys.path.insert(0, str(Path(__file__).parent))
import mplan as M

D = '/data/local/tmp/fg_own3'


def name32(s):
    return np.frombuffer(s.encode('ascii')[:31].ljust(32, b'\0'), np.int32)


def encode(p):
    kernels = M.KERNELS + (['hud_mask'] if any(isinstance(o, M.Dispatch) and o.kernel == 'hud_mask' for o in p.ops) else [])
    ops = np.zeros((len(p.ops), 44), np.int32)
    for r, o in zip(ops, p.ops):
        if isinstance(o, M.Mark):
            r[0], r[12:20] = 1, name32(o.name)
            continue
        r[:4] = 0, kernels.index(o.kernel), (o.w + 7) // 8, (o.h + 7) // 8
        r[4:4 + len(o.tex)] = o.tex
        r[8:11] = o.out, int(o.barrier), len(o.tex)
        r[12:12 + len(o.i)] = o.i
        r[28:28 + len(o.f)] = np.array(o.f, np.float32).view(np.int32)
    head = [int.from_bytes(b'FGI1', 'little'), 1, p.W, p.H, len(kernels), len(p.images), len(p.ops)]
    return b''.join([np.array(head, np.int32).tobytes(), *(name32(k).tobytes() for k in kernels),
                     np.array(p.images, np.int32).tobytes(), ops.tobytes()])


if __name__ == '__main__':
    ap = argparse.ArgumentParser()
    for n in ('adb', 'serial', 'bin', 'cases_dir', 'out'):
        ap.add_argument(n)
    ap.add_argument('--profile', action='store_true')
    ap.add_argument('--interval-ms', type=int, default=0)
    ap.add_argument('--repeat', type=int, default=60)
    ap.add_argument('--cases', default='bf1-1,gta5-1')
    ap.add_argument('variants', nargs='+')
    a = ap.parse_args()

    def adb(*c, check=True):
        r = subprocess.run([a.adb, '-s', a.serial, *c], capture_output=True, text=True, encoding='utf-8', errors='replace', timeout=600)
        if check and r.returncode:
            raise SystemExit(f'adb {c[:2]} failed: {r.stdout[-400:]} {r.stderr[-400:]}')
        return r.stdout

    rows = []
    try:
        adb('shell', f'rm -rf {D}; mkdir -p {D}')
        adb('push', str(Path(a.bin) / 'fg_img_host'), f'{D}/host')
        adb('push', str(Path(a.bin) / 'spv'), f'{D}/spv')
        adb('shell', f'chmod 755 {D}/host')
        variants = [v.split('=', 1) for v in a.variants]
        cases = {c: {n: np.asarray(Image.open(Path(a.cases_dir) / c / f'{n}.png').convert('RGBA')) for n in ('A', 'GT', 'B')} for c in a.cases.split(',')}
        h, w = next(iter(cases.values()))['A'].shape[:2]
        with tempfile.TemporaryDirectory() as td:
            for n, kw in variants:
                (Path(td) / n).write_bytes(encode(M.build(w, h, **json.loads(kw))))
                adb('push', str(Path(td) / n), f'{D}/{n}')
            for c, im in cases.items():
                adb('shell', f'mkdir {D}/{c}')
                for n in 'AB':
                    (Path(td) / f'{n}.rgba').write_bytes(im[n].tobytes())
                    adb('push', str(Path(td) / f'{n}.rgba'), f'{D}/{c}/{n}.rgba')
                opt = ('--profile ' if a.profile else '') + (f'--interval-ms {a.interval_ms} ' if a.interval_ms else '')
                t = adb('shell', f'cd {D} && ./host --spv spv --repeat {a.repeat} {opt}{c} ' + ' '.join(n for n, _ in variants))
                for line in t.splitlines():
                    r = json.loads(line)
                    adb('pull', f"{D}/{c}/out_{r['plan']}.rgba", str(Path(td) / 'o'))
                    o = np.fromfile(Path(td) / 'o', np.uint8).reshape(h, w, 4)
                    r['psnr'] = float(10 * np.log10(255**2 / np.mean((o[..., :3].astype(float) - im['GT'][..., :3]) ** 2)))
                    r['kwargs'] = json.loads(dict(variants)[r['plan']])
                    r['clock_battery'] = ' '.join(adb('shell', 'cat /sys/class/kgsl/kgsl-3d0/gpuclk; dumpsys battery | grep -E "^ *(level|temperature)"', check=False).split())
                    rows.append(r)
                    print(f"{c:9}{r['plan']:16} gpu={r['gpu_ms']['median']:.2f} p95={r['gpu_ms']['p95']:.2f} wall={r['wall_ms']['median']:.2f} psnr={r['psnr']:.2f} "
                          f"mem={r['image_mib']:.0f}MiB | " + ' '.join(f'{k}={v:.2f}' for k, v in r['stages']) + f" | {r['clock_battery']}", flush=True)
    finally:
        Path(a.out).write_text(json.dumps(rows, indent=1))
        adb('shell', f'rm -rf {D}', check=False)
