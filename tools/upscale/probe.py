"""Run the 18 synthetic mirror comparisons on a landscape Duo. Requires an awake, unlocked screen."""
import argparse
from pathlib import Path
import re
import subprocess
import tempfile
import uuid

ROOT = Path(__file__).resolve().parents[2]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('serial')
    parser.add_argument('sdk', type=Path)
    parser.add_argument('--sleep-after', action='store_true')
    args = parser.parse_args()

    def adb(*cmd):
        return subprocess.check_output(['adb', '-s', args.serial, *cmd], encoding='utf8', errors='replace')

    displays = adb('shell', 'dumpsys', 'window', 'displays')
    if not re.search(r'init=1080x1920 .*cur=1920x1080\b', displays):
        raise SystemExit('Expected the Duo main display in landscape 1920x1080')
    if 'mWakefulness=Awake' not in adb('shell', 'dumpsys', 'power'):
        raise SystemExit('Wake and unlock the Duo first')
    jar = args.sdk / 'platforms/android-35/android.jar'
    d8 = args.sdk / 'build-tools/35.0.0/d8'
    remote = '/data/local/tmp/sr_' + uuid.uuid4().hex + '.dex'
    with tempfile.TemporaryDirectory() as folder:
        subprocess.run(['javac', '-encoding', 'UTF-8', '-source', '17', '-target', '17',
                        '-cp', jar, '-d', folder, 'live/Live.java', 'live/java/ServerJars.java',
                        'tools/upscale/InputProbe.java'], cwd=ROOT, check=True)
        subprocess.run([d8 if d8.exists() else d8.with_suffix('.bat'), '--lib', jar,
                        '--min-api', '31', '--output', folder, *Path(folder).rglob('*.class')], check=True)
        adb('push', str(Path(folder)/'classes.dex'), remote)
        try:
            for repeat in range(1, 4):
                for h in (540, 720):
                    for mode, capture in [('native', h), ('enlarged', h), ('native', 1080)]:
                        output = adb('shell', f'CLASSPATH={remote} app_process / InputProbe {h} {mode} {capture}')
                        if 'mirror: SurfaceFlinger, apps only' not in output:
                            raise RuntimeError(output)
                        result, = [line[7:] for line in output.splitlines() if line.startswith('RESULT ')]
                        print(repeat, result, flush=True)
        finally:
            try:
                adb('shell', 'rm', '-f', remote)
            finally:
                if args.sleep_after:
                    adb('shell', 'input', 'keyevent', '223')


if __name__ == '__main__':
    main()
