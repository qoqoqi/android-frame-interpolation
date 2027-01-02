"""python build_dsp.py <zig> <out_dir>: libfgnpu_skel.so, the program for the DSP: one for every Hexagon from V73 on (Snapdragon 8 Gen 2). live/build.py builds the rest of the NPU engine.

Hexagon runs programs of older generations, so V73 is enough. skel.c goes in three times, for 1920x1080 with 8 and with 4 MB of VTCM and for 1280x960; dsp/one.c picks.
The Android NDK cannot build for Hexagon; zig 0.17.1 (one folder to unpack, MIT) brings a clang and a linker that can. No Qualcomm SDK."""
import subprocess, sys
from pathlib import Path
here = Path(__file__).resolve().parent


PARTS = ('fg_1080', 1080, 6), ('fg_1080_small', 1080, 4), ('fg_960', 960, 6)


def dsp(zig, out):
    def one(source, o, *more):
        subprocess.run([str(zig), 'cc', '-target', 'hexagon-freestanding-none', '-mcpu=hexagonv73+hvxv73+hvx_length128b', '-O2', '-fPIC', '-G0', '-ffreestanding', '-fno-builtin',
                        '-fno-stack-protector', '-nostdlib', '-fvisibility=hidden', '-fno-strict-aliasing', '-mhvx-qfloat', '-w', *more, '-c', str(here / 'dsp' / source), '-o', str(o)], check=True)
        return o
    parts = [one('one.c', out / 'npu_one.o')] + [one('skel.c', out / f'npu_{name}.o', f'-DENTRY={name}', f'-DPANEL={panel}', f'-DROOM={room}') for name, panel, room in PARTS]
    subprocess.run([str(zig), 'ld.lld', '-shared', '-soname', 'libfgnpu_skel.so', '--hash-style=sysv', '-z', 'max-page-size=4096', '-z', 'norelro', '--no-rosegment',
                    '-z', 'separate-loadable-segments', '-s', *map(str, parts), '-o', str(out / 'libfgnpu_skel.so')], check=True)
    for o in parts: o.unlink()


if __name__ == '__main__':
    dsp(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve())
