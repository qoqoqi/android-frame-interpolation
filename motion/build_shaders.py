"""python build_shaders.py <glslang> <out_dir> [spirv-val] [--temporal-hud | --motion-hud]"""
import sys, subprocess, tempfile
from pathlib import Path
sys.path.insert(0, str(Path(__file__).parent))
from mplan import KERNELS
temporal = '--temporal-hud' in sys.argv
motion = '--motion-hud' in sys.argv
if temporal and motion:
    raise SystemExit('choose one HUD variant')
if temporal or motion:
    sys.argv.remove('--motion-hud' if motion else '--temporal-hud')
kernels = KERNELS + ['synth_frag'] + (['hud_mask'] if temporal or motion else [])
src, out = Path(__file__).parent / 'shaders', Path(sys.argv[2])
out.mkdir(parents=True, exist_ok=True)
with tempfile.TemporaryDirectory() as td:
    for k in kernels:  # the synthesis also as a fragment shader
        f = Path(td) / f'{k}.comp'
        base = k.rstrip('p') if k[-2:-1].isdigit() else k
        define = '\n#define PACKED' if base != k else ''
        stage = 'frag' if k.endswith('_frag') else 'comp'
        if stage == 'frag': base, define = base[:-5], '\n#define FRAG'
        if temporal and base == 'synth': define += '\n#define HUD_TEST 3'
        if motion and base == 'synth': define += '\n#define HUD_TEST 4'
        if motion and base == 'hud_mask': base = 'hud_motion'
        name, base = base, base.rstrip('0123456789')
        if base != name: define += f'\n#define FIXED_N {name[len(base):]}'
        f.write_text((src / 'common.glsl').read_text().replace('#version 450', '#version 450' + define, 1) + '\n#line 1 1\n' + (src / f'{base}.comp').read_text())
        subprocess.run([sys.argv[1], '-V', '--target-env', 'vulkan1.1', '-S', stage, '-Os', '-o', str(out / f'{k}.spv'), str(f)], check=True)
        if len(sys.argv) > 3:
            subprocess.run([sys.argv[3], '--target-env', 'vulkan1.1', str(out / f'{k}.spv')], check=True)
print('compiled', len(kernels), 'shaders')
