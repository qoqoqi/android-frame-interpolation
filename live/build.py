"""python build.py <sdk_dir> <ndk_dir> <glslang> <motion_spv_dir> <out_dir> [width=1920 height=1080]: everything `Live` needs, in one folder.

With FG_ZIG=<path of zig> in the environment also the engine on the NPU (../npu, docs/NPU.md). Without it the choice `npu` is not offered."""
import os, sys, subprocess, shutil, platform
from pathlib import Path
here = Path(__file__).resolve().parent
sys.path[:0] = [str(here.parent / 'motion'), str(here.parent / 'npu')]
import mplan, device
sdk, ndk, glslang, spv, out = (Path(a).resolve() for a in sys.argv[1:6])
jar = sdk / 'platforms/android-35/android.jar'
host, exe = {'Windows': ('windows-x86_64', '.exe'), 'Darwin': ('darwin-x86_64', ''), 'Linux': ('linux-x86_64', '')}[platform.system()]
run = lambda *c: subprocess.run([str(x) for x in c], check=True)
out.mkdir(parents=True, exist_ok=True)
for f in out.iterdir():  # nothing from an older build may ride along into the APK
    if f.is_file() and f.suffix in ('.spv', '.so', '.dex', '.bin'):
        f.unlink()
size = [*map(int, sys.argv[6:8])] if len(sys.argv) > 6 else [1920, 1080]
plan = mplan.fine(*size)
(out / 'plan.bin').write_bytes(device.encode(plan))
for k in {o.kernel for o in plan.ops if isinstance(o, mplan.Dispatch)} - {'look', 'mid'} | {'mid_frag', 'mid_sharp_frag'}:
    shutil.copy(spv / f'{k}.spv', out)
for f, t, *d in ('engine/window.vert', 'window'), ('engine/show.frag', 'show'), ('live/hud.frag', 'hud'), ('live/take.comp', 'take'), ('live/take.comp', 'take_plain', '-DPLAIN'):
    run(glslang, '-V', '--target-env', 'vulkan1.1', '-Os', *d, '-o', out / f'{t}.spv', here.parent / f)
run(ndk / 'toolchains/llvm/prebuilt' / host / 'bin' / f'clang++{exe}', '--target=aarch64-linux-android30', '-O2', '-fPIC', '-std=c++17', '-Wall', '-Wextra',
    '-Wno-missing-field-initializers', '-Werror', '-shared', '-static-libstdc++', '-Wl,--no-undefined', here / 'live.cpp',
    '-lnativewindow', '-lvulkan', '-landroid', '-llog', '-lmediandk', '-o', out / 'liblive.so')
if zig := os.environ.get('FG_ZIG'):
    import build_dsp
    build_dsp.dsp(Path(zig).resolve(), out)
    for f, t, panel in ('plain.vert', 'npu_plain_vert', 1080), ('plain.frag', 'npu_plain', 1080), ('look.frag', 'npu_look', 1080), ('look.frag', 'npu_look960', 960):
        run(glslang, '-V', f'-DPANEL={panel}', '--target-env', 'vulkan1.1', '-Os', '-o', out / f'{t}.spv', here.parent / 'npu' / f)
    # only ever loaded on Android 13 and later (live/java/Npu.java)
    run(ndk / 'toolchains/llvm/prebuilt' / host / 'bin' / f'clang++{exe}', '--target=aarch64-linux-android33', '-O2', '-fPIC', '-std=c++17', '-Wall', '-Wextra',
        '-Wno-missing-field-initializers', '-Werror', '-shared', '-static-libstdc++', '-s', '-Wl,--no-undefined', here.parent / 'npu/npu.cpp',
        '-lnativewindow', '-lvulkan', '-landroid', '-llog', '-lmediandk', '-o', out / 'libfgnpu.so')
cls = out.parent / (out.name + '-classes')
shutil.rmtree(cls, ignore_errors=True)
cls.mkdir()
run('javac', '-encoding', 'UTF-8', '--release', '11', '-cp', jar, '-d', cls, here / 'Live.java', here / 'Spot.java', here / 'java/ServerJars.java', here / 'java/Npu.java')
run('java', '-cp', sdk / 'build-tools/35.0.0/lib/d8.jar', 'com.android.tools.r8.D8', '--release', '--min-api', '30', '--lib', jar, '--output', cls, cls / 'Live.class', cls / 'Spot.class', cls / 'Spot$Gone.class', *sorted((cls / 'local/fg/control').glob('*.class')))
shutil.copy(cls / 'classes.dex', out / 'live.dex')
print('built', sorted(p.name for p in out.iterdir()))
