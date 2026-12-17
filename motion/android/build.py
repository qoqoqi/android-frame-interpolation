"""python build.py <ndk_dir> <glslang.exe> <out_dir>: build fg_img_host (arm64) and the validated kernels."""
import sys, subprocess, platform
from pathlib import Path
here, ndk, out = Path(__file__).resolve().parent, Path(sys.argv[1]).resolve(), Path(sys.argv[3]).resolve()
host = {'Windows': 'windows-x86_64', 'Darwin': 'darwin-x86_64', 'Linux': 'linux-x86_64'}[platform.system()]
exe = '.exe' if platform.system() == 'Windows' else ''
out.mkdir(parents=True, exist_ok=True)
subprocess.run([str(ndk / 'toolchains/llvm/prebuilt' / host / 'bin' / f'clang++{exe}'), '--target=aarch64-linux-android30', '-std=c++17',
                '-O2', '-Wall', '-Wextra', '-Wno-missing-field-initializers', '-Werror', '-fPIE', '-pie', '-static-libstdc++',
                str(here / 'fg_img_host.cpp'), '-lvulkan', '-o', str(out / 'fg_img_host')], check=True)
subprocess.run([sys.executable, '-I', str(here.parent / 'build_shaders.py'), sys.argv[2], str(out / 'spv'),
                str(ndk / 'shader-tools' / host / f'spirv-val{exe}')], check=True)
