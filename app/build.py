"""python build.py <sdk_dir> <ndk_dir> <glslang> <motion_spv_dir> <work_dir> <keystore> <password_file>

Builds <work_dir>/fgcontrol.apk without Gradle: the app, the broker and the runtime (../live) in one file.
Keep the key and the password file out of git. The key is created if it is missing; later updates need the same one."""
import os, sys, subprocess, shutil, zipfile, secrets, base64
from pathlib import Path
here = Path(__file__).resolve().parent
sys.path.insert(0, str(here.parent / 'motion'))
import mplan, device
SIZES = [(w, h) for a, b in ((1920, 1080), (1280, 960), (1280, 720), (1600, 720), (1920, 1200), (2340, 1080), (2400, 1080), (2412, 1084), (2560, 1600), (2688, 1216), (3200, 1440),
                             (1240, 1080), (1024, 768), (854, 480), (640, 480), (720, 720), (2208, 1768)) for w, h in ((a, b), (b, a))]  # the device's plans are compared for these
sdk, ndk, glslang, spv, work, key, secret = (Path(a).resolve() for a in sys.argv[1:8])
bt, jar = sdk / 'build-tools/35.0.0', sdk / 'platforms/android-35/android.jar'
exe = '.exe' if os.name == 'nt' else ''
run = lambda *c, **k: subprocess.run([str(x) for x in c], check=True, **k)
work.mkdir(parents=True, exist_ok=True)

run(sys.executable, '-I', here.parent / 'live/build.py', sdk, ndk, glslang, spv, work / 'live')
cls = work / 'classes'
shutil.rmtree(cls, ignore_errors=True)
cls.mkdir()
run('javac', '-encoding', 'UTF-8', '--release', '11', '-cp', jar, '-d', cls, here.parent / 'live/Live.java', *sorted((here / 'src').glob('*.java')))
test = work / 'test'
run('javac', '-encoding', 'UTF-8', '--release', '11', '-cp', f'{cls}{os.pathsep}{jar}', '-d', test, *sorted((here / 'test').glob('*.java')))
run('java', '-cp', os.pathsep.join(map(str, (cls, test, jar))), 'local.fg.control.UpdateTest')
made = run('java', '-cp', f'{cls}{os.pathsep}{test}', 'local.fg.control.PlanTest', *(f'{w}x{h}' for w, h in SIZES), capture_output=True, text=True).stdout.split()
want = [device.encode(mplan.build(w, h, **k)) for w, h in SIZES for k in ({}, mplan.LIGHT)]
assert [base64.b64decode(m) for m in made] == want, 'src/Plan.java and motion/mplan.py differ'
print(len(want), 'plans equal')
run('java', '-cp', bt / 'lib/d8.jar', 'com.android.tools.r8.D8', '--release', '--min-api', '31', '--lib', jar, '--output', work, *sorted(cls.rglob('*.class')))

# aapt2 cannot open non-ASCII paths on Windows: run it inside work_dir with relative names
shutil.copy(here / 'AndroidManifest.xml', work)
shutil.copytree(here / 'res', work / 'res', dirs_exist_ok=True)
run(bt / f'aapt2{exe}', 'compile', '--dir', 'res', '-o', 'res.zip', cwd=work)
run(bt / f'aapt2{exe}', 'link', '-o', 'u.apk', '-I', jar, '--manifest', 'AndroidManifest.xml', 'res.zip', cwd=work)
with zipfile.ZipFile(work / 'u.apk', 'a', zipfile.ZIP_DEFLATED) as z:
    z.write(work / 'classes.dex', 'classes.dex')
    for f in sorted((work / 'live').iterdir()):
        if f.suffix in ('.spv', '.so'):
            z.write(f, f'assets/live/{f.name}')
run(bt / f'zipalign{exe}', '-f', '4', work / 'u.apk', work / 'a.apk')
if not key.exists():
    key.parent.mkdir(parents=True, exist_ok=True)
    secret.write_text(secrets.token_urlsafe(24))
    run('keytool', '-genkeypair', '-keystore', key, '-storepass:file', secret, '-alias', 'fg', '-dname', 'CN=fg control', '-keyalg', 'RSA', '-keysize', '3072', '-validity', '10000')
run('java', '-jar', bt / 'lib/apksigner.jar', 'sign', '--ks', key, '--ks-pass', f'file:{secret}', '--out', work / 'fgcontrol.apk', work / 'a.apk')
print((work / 'fgcontrol.apk').stat().st_size // 1024, 'KiB')
