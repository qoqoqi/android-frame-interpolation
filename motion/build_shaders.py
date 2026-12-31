"""python build_shaders.py <glslang> <out_dir> [spirv-val]"""
import sys, subprocess, tempfile
from pathlib import Path
sys.path.insert(0, str(Path(__file__).parent))
from mplan import KERNELS
src, out = Path(__file__).parent / 'shaders', Path(sys.argv[2])
out.mkdir(parents=True, exist_ok=True)
with tempfile.TemporaryDirectory() as td:
    for k in KERNELS + ['mid_frag', 'mid_sharp', 'mid_sharp_frag']:  # the synthesis also as a fragment shader, and sharper
        f = Path(td) / f'{k}.comp'
        base = k.rstrip('po') if k[-2:-1].isdigit() else k
        define = '\n#define PACKED' if base != k else ''
        if base + 'o' == k: define += '\n#define OVER'
        stage = 'frag' if k.endswith('_frag') else 'comp'
        if stage == 'frag': base, define = base[:-5], '\n#define FRAG'
        if base.endswith('_sharp'): base, define = base[:-6], define + '\n#define SHARP'
        name, base = base, base.rstrip('0123456789')
        if base != name: define += f'\n#define FIXED_N {name[len(base):]}'
        f.write_text((src / 'common.glsl').read_text().replace('#version 450', '#version 450' + define, 1) + '\n#line 1 1\n' + (src / f'{base}.comp').read_text())
        subprocess.run([sys.argv[1], '-V', '--target-env', 'vulkan1.1', '-S', stage, '-Os', '-o', str(out / f'{k}.spv'), str(f)], check=True)
        if len(sys.argv) > 3:
            subprocess.run([sys.argv[3], '--target-env', 'vulkan1.1', str(out / f'{k}.spv')], check=True)
print('compiled', len(KERNELS) + 3, 'shaders')
