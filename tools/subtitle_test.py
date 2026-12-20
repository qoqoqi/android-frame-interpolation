"""Compare Vulkan output with known subtitle midpoints on a moving background."""
import argparse
from itertools import product
import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile

import numpy as np
from PIL import Image, ImageDraw, ImageFont

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'motion'))
import device
import mplan

W, H = 1920, 1080
MODES = ('normal', 'light')
CASES = (('replace', 'dialog', 'short', 'punctuation'), ('static', 'scroll', 'move', 'fade'),
         ('line', 'pan', 'appear', 'vanish'),
         # Screen-fixed HUD the caption detector cannot see: a translucent
         # panel, shadowed grey text (no bright ink, no dark outline), and
         # a health bar. The block HUD mask should protect these.
         ('translucent', 'shadow', 'hudbar', 'still'))
# Scenes whose ink error must improve with the mask on; every other scene
# must stay within one level of the mask-off output.
# 'static'/'still' are the same static subtitle: the HUD mask is meant to
# change them, so they belong to the improvement set, not the delta set.
IMPROVE = CASES[0] + CASES[3] + ('static',)


def scene(shift, font_path, seed, cases):
    rng = np.random.default_rng(seed)
    p = rng.integers(35, 175, (H // 4, W // 4), dtype=np.uint8)
    bg = Image.fromarray(p).resize((W, H), Image.Resampling.BILINEAR).convert('RGB')
    draw = ImageDraw.Draw(bg)
    for x in range(0, W, 96):
        draw.line((x, 0, x-240, H), (54, 100, 130), 5)
    font = ImageFont.load_default(size=36)
    kr = ImageFont.truetype(str(font_path), 38) if font_path else font
    a, b = ('어서 여기를 벗어나자', '문이 열렸어. 뛰어!') if font_path else ('CLOSE THE DOOR', 'GET OUT OF HERE')
    boxes = {}
    frames = []
    for t in (-1, 0, 1):
        clean = Image.fromarray(np.roll(np.asarray(bg), -shift*t, axis=1))
        im = clean.copy()
        d = ImageDraw.Draw(im, 'RGBA')
        for i, name in enumerate(cases):
            x, y = W//2 + seed % 9, 766 + i * 88 + seed % 5
            boxes[name] = x-250, y-38, x+250, y+38
            if name == 'pan':
                # A changing side HUD must not trigger the centred dialogue guard.
                boxes['side'] = 80, y-38, 580, y+38
                d.text((330, y), 'GATE OPEN' if t == 1 else 'STAY CLOSE', 'white', font=font,
                       anchor='mm', stroke_width=2, stroke_fill='black')
                continue
            if (name == 'appear' and t < 1) or (name == 'vanish' and t == 1):
                continue
            if name == 'translucent':
                d.rounded_rectangle((x-240, y-34, x+240, y+34), 12, fill=(16, 20, 28, 140))
                d.text((x, y), 'STAY CLOSE', (255, 255, 255, 210), font=font, anchor='mm')
                continue
            if name == 'shadow':
                d.text((x+3, y+3), 'STAY CLOSE', (60, 60, 60, 200), font=font, anchor='mm')
                d.text((x, y), 'STAY CLOSE', (170, 170, 170, 255), font=font, anchor='mm')
                continue
            if name == 'hudbar':
                d.rectangle((x-240, y-14, x+240, y+14), outline=(230, 230, 230, 255), width=3)
                d.rectangle((x-234, y-8, x+60, y+8), fill=(200, 60, 50, 255))
                continue
            if name == 'line':
                for j in range(-4, 5):
                    u = x+j*36-shift*t
                    d.line((u, y-22, u, y+22), 'white', 2)
                continue
            text = 'STAY CLOSE'
            if name == 'replace' and t == 1:
                text = 'GATE OPEN'
            if name == 'dialog':
                text = b if t == 1 else a
            if name == 'short':
                text = 'WAIT' if t == 1 else 'OPEN THE GATE'
            if name == 'punctuation' and t == 1:
                text += '!'
            if name in ('move', 'scroll'):
                x += (shift if name == 'move' else -shift)*t
            alpha = 155 + t*100 if name == 'fade' else 255
            d.text((x, y), text, (255, 255, 255, alpha), font=kr if name == 'dialog' else font,
                   anchor='mm', stroke_width=2, stroke_fill=(0, 0, 0, alpha))
        frames.append((im, clean))
    return frames, boxes


def verify(rows):
    failures = []
    for mode in MODES:
        changes = [r for r in rows if r['mode'] == mode and r['scene'] in IMPROVE]
        before = np.mean([r['before'] for r in changes])
        after = np.mean([r['ink'] for r in changes])
        print(f'{mode} replacement/HUD MAE {before:.2f} -> {after:.2f}')
        if before <= 0 or after > 0.85 * before:
            failures.append(f'{mode} insufficient improvement')
    for r in rows:
        if r['scene'] not in IMPROVE and r['delta'] > 1:
            failures.append(f"{r['mode']} {r['scene']} {r['shift']} changed by {r['delta']}")
    if failures:
        raise AssertionError(', '.join(failures))


def run(args):
    def adb(*cmd):
        return subprocess.check_output(['adb', *map(str, cmd)], text=True, timeout=60).strip()

    args.out.mkdir(parents=True, exist_ok=True)
    rows = []
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        for mode in MODES:
            plan = mplan.build(W, H, light=mode == 'light')
            (tmp/mode).write_bytes(device.encode(plan))
            # Disable the local mask only. Keep the global cut and motion search intact.
            cut = next(op for op in plan.ops if getattr(op, 'kernel', None) == 'cut')
            cut.i[4] = 0
            (tmp/('off_' + mode)).write_bytes(device.encode(plan))
        remote = adb('shell', 'mktemp -d /data/local/tmp/sub.XXXXXXXX')
        if not re.fullmatch(r'/data/local/tmp/sub\.[a-zA-Z0-9]{8}', remote):
            raise RuntimeError(remote)
        try:
            adb('push', args.host, remote+'/host')
            adb('push', *args.spv.glob('*.spv'), *tmp.iterdir(), remote+'/')
            adb('shell', f'chmod 755 {remote}/host')
            for shift, cases in product(args.shifts, CASES):
                frames, boxes = scene(shift, args.font, args.seed, cases)
                for name, pair in zip(('A.rgba', 'B.rgba'), frames[::2]):
                    (tmp/name).write_bytes(pair[0].convert('RGBA').tobytes())
                adb('push', tmp/'A.rgba', tmp/'B.rgba', remote+'/')
                variants = [*MODES, 'off_normal', 'off_light']
                adb('shell', f'cd {remote} && ./host --spv . --warmup 0 --repeat 1 . ' + ' '.join(variants))
                images = {k: f[0] for k, f in zip(('a', 'gt', 'b'), frames)}
                for mode in variants:
                    adb('pull', remote+'/out_'+mode+'.rgba', tmp/'out')
                    images[mode] = Image.frombytes('RGBA', (W, H), (tmp/'out').read_bytes()).convert('RGB')
                for name, box in boxes.items():
                    crops = {k: v.crop(box) for k, v in images.items()}
                    if shift == args.shifts[0]:
                        for k, v in crops.items():
                            v.save(args.out/f'{name}-{k}.png')
                    truth = np.asarray(crops['gt'], dtype=np.int16)
                    fg = truth - np.asarray(frames[1][1].crop(box))
                    roi = np.max(abs(fg), axis=2) >= 32
                    for mode in MODES:
                        err = np.abs(np.asarray(crops[mode]) - truth).mean(axis=2)
                        ref = np.asarray(crops['off_' + mode], dtype=np.int16)
                        delta = np.abs(np.asarray(crops[mode]) - ref)
                        rows.append(dict(scene=name, shift=shift, mode=mode,
                                         before=float(np.abs(ref - truth)[roi].mean()) if roi.any() else None,
                                         delta=int(delta.max()),
                                         ink=float(err[roi].mean()) if roi.any() else None,
                                         other=float(err[~roi].mean())))
                print(shift, cases, flush=True)
            # The mask shares the cut image. Check the global flag independently.
            for name, level in zip(('A.rgba', 'B.rgba'), (32, 224)):
                (tmp/name).write_bytes(Image.new('RGBA', (W, H), (level, level, level, 255)).tobytes())
            adb('push', tmp/'A.rgba', tmp/'B.rgba', remote+'/')
            adb('shell', f'cd {remote} && ./host --spv . --warmup 0 --repeat 1 . normal light')
            for mode in MODES:
                adb('pull', remote+'/out_'+mode+'.rgba', tmp/'out')
                if (tmp/'out').read_bytes() != (tmp/'A.rgba').read_bytes():
                    raise AssertionError(mode + ' cut did not preserve A')
        finally:
            adb('shell', f'rm -f {remote}/* && rmdir {remote}')
    (args.out/'scores.json').write_text(json.dumps(rows, indent=2))
    verify(rows)


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('host', type=Path)
    ap.add_argument('spv', type=Path)
    ap.add_argument('out', type=Path)
    ap.add_argument('--shifts', nargs='+', type=int, default=[12, 4, 24])
    ap.add_argument('--font', type=Path)
    ap.add_argument('--seed', type=int, default=83)
    run(ap.parse_args())
