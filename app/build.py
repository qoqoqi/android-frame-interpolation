"""python build.py <sdk_dir> <ndk_dir> <glslang> <motion_spv_dir> <work_dir> <keystore> <password_file> [--beta | --ayn]

Builds <work_dir>/fgcontrol.apk without Gradle: the app, the broker and the runtime (../live) in one file.
--beta: a test build, never given out. --ayn: the one for AYN and Retroid. Apps of their own beside the ordinary one (which.py).
Keep the key and the password file out of git. The key is created if it is missing; later updates need the same one."""
import os, re, sys, subprocess, shutil, zipfile, secrets, time
from pathlib import Path
here = Path(__file__).resolve().parent
sys.path.insert(0, str(here))
import plans, which
kind = next((k for k in which.KINDS if f'--{k}' in sys.argv[8:]), '')
sdk, ndk, glslang, spv, work, key, secret = (Path(a).resolve() for a in sys.argv[1:8])
bt, jar = sdk / 'build-tools/35.0.0', sdk / 'platforms/android-35/android.jar'
exe = '.exe' if os.name == 'nt' else ''
run = lambda *c, **k: subprocess.run([str(x) for x in c], check=True, **k)
if key.exists() != secret.exists():  # never silently overwrite the password of an existing key, or orphan a password
    sys.exit(f'서명 열쇠와 비밀번호 파일은 둘 다 있거나 둘 다 없어야 합니다: 열쇠 {key} ({"있음" if key.exists() else "없음"}), '
             f'비밀번호 {secret} ({"있음" if secret.exists() else "없음"}). 잃어버린 쪽을 백업에서 되돌리세요. '
             '새로 만들려면 둘 다 지우세요. 다만 새 열쇠로는 이미 설치된 앱을 업데이트할 수 없습니다.')
work.mkdir(parents=True, exist_ok=True)

if not key.exists():
    key.parent.mkdir(parents=True, exist_ok=True)
    secret.parent.mkdir(parents=True, exist_ok=True)
    fd = os.open(secret, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)  # the password file is readable by its owner only
    with os.fdopen(fd, 'w') as f:
        f.write(secrets.token_urlsafe(24))
    print(f'새 서명 열쇠를 만들었습니다: {key} / {secret}. 둘 다 백업하세요. 잃어버리면 설치된 앱을 업데이트할 수 없습니다.')
    run('keytool', '-genkeypair', '-keystore', key, '-storepass:file', secret, '-alias', 'fg', '-dname', 'CN=fg control', '-keyalg', 'RSA', '-keysize', '3072', '-validity', '10000')
# what a trial engine (pack.py) is checked against
run('keytool', '-exportcert', '-keystore', key, '-storepass:file', secret, '-alias', 'fg', '-file', work / 'engine.cer')

run(sys.executable, '-I', here.parent / 'live/build.py', sdk, ndk, glslang, spv, work / 'live')
sys.path.insert(0, str(here.parent / 'live'))
import choices
(work / 'engine.txt').write_text(choices.text(work / 'live'), 'utf-8', newline='\n')
# the front end for AYN and Retroid (../root); it may need only what SurfaceFlinger has already
native = next((ndk / 'toolchains/llvm/prebuilt').iterdir()) / 'bin'
root, live = here.parent / 'root', work / 'live'
run(native / f'clang++{exe}', '--target=aarch64-linux-android33', '-std=c++20', '-O2', '-Wall', '-Wextra', '-Werror', '-static-libstdc++', '-shared', '-fPIC', '-s', '-fvisibility=hidden', '-fvisibility-inlines-hidden',
    '-Wl,--exclude-libs,ALL', '-Wl,-z,defs', '-Wl,-z,max-page-size=16384', '-o', live / 'libfgtap.so', root / 'compose/tap.cpp', '-llog', '-ldl', '-lnativewindow')
run(native / f'clang{exe}', '--target=aarch64-linux-android33', '-O2', '-Wall', '-Wextra', '-Werror', '-s', '-o', live / 'libfgwrap.so', root / 'launch/sfwrap.c')
needs = set(re.findall(r'NEEDED.*\[(.*)\]', subprocess.run([str(native / f'llvm-readelf{exe}'), '-d', str(live / 'libfgtap.so')], check=True, capture_output=True, text=True).stdout))
assert needs and needs <= {f'lib{n}.so' for n in ('log', 'dl', 'nativewindow', 'c', 'm')}, needs
for n in 'tap', 'load', 'boot':
    (live / f'{n}.txt').write_bytes((root / f'launch/{n}.sh').read_bytes().replace(b'\r\n', b'\n'))
cls = work / 'classes'
shutil.rmtree(cls, ignore_errors=True)
cls.mkdir()
which_java = work / 'Which.java'
which_java.write_text(which.java(kind), 'utf-8')
# The engine and the app are compiled without each other: neither may use a class of the other (../docs/ENGINE_PACK.md). Both hold root/Root.java.
eng = work / 'engine-classes'
shutil.rmtree(eng, ignore_errors=True)
eng.mkdir()
run('javac', '-encoding', 'UTF-8', '--release', '11', '-cp', jar, '-d', eng, here.parent / 'root/Root.java', *sorted((here.parent / 'live').glob('java/*.java')), *(f for f in sorted((here.parent / 'live').glob('*.java')) if not f.name.endswith('Test.java')))
run('java', '-cp', bt / 'lib/d8.jar', 'com.android.tools.r8.D8', '--release', '--min-api', '31', '--lib', jar, '--output', eng, *sorted(eng.rglob('*.class')))
with zipfile.ZipFile(work / 'live/engine.zip', 'w') as z:  # the engine in the app has its classes in the same place as one that is put in
    i = zipfile.ZipInfo('classes.dex', (1980, 1, 1, 0, 0, 0))
    i.compress_type = zipfile.ZIP_DEFLATED
    z.writestr(i, (eng / 'classes.dex').read_bytes())
run('javac', '-encoding', 'UTF-8', '--release', '11', '-cp', jar, '-d', cls, which_java, here.parent / 'root/Root.java', *sorted(f for f in (here / 'src').glob('*.java') if f.name != 'Which.java'))
test = work / 'test'
shutil.rmtree(test, ignore_errors=True)
test.mkdir()
run('javac', '-encoding', 'UTF-8', '--release', '11', '-cp', f'{cls}{os.pathsep}{eng}{os.pathsep}{jar}', '-d', test, *sorted((here / 'test').glob('*.java')))
run('java', '-cp', os.pathsep.join(map(str, (cls, eng, test, jar))), 'local.fg.control.NewsTest')
run('java', '-cp', os.pathsep.join(map(str, (cls, eng, test, jar))), 'local.fg.control.LifecycleTest')
run('java', '-cp', os.pathsep.join(map(str, (cls, eng, test, jar))), 'local.fg.control.PairingTest')
run('java', '-cp', os.pathsep.join(map(str, (cls, eng, test, jar))), 'local.fg.control.PolicyTest')
run('java', '-cp', os.pathsep.join(map(str, (cls, eng, test, jar))), 'local.fg.control.OptionsTest', here.parent / 'live/engine.txt')
run('java', '-cp', os.pathsep.join(map(str, (cls, eng, test, jar))), 'local.fg.control.FeedbackTest')
run('java', '-cp', os.pathsep.join(map(str, (cls, eng, test, jar))), 'local.fg.control.DiagnosticTextTest')
run('java', '-cp', os.pathsep.join(map(str, (cls, eng, test, jar))), 'local.fg.control.SessionTest')
run('java', '-cp', os.pathsep.join(map(str, (cls, eng, test, jar))), 'local.fg.control.PinTest')
run('java', '-cp', os.pathsep.join(map(str, (cls, eng, test, jar))), 'local.fg.control.TapTest')
run('java', '-cp', os.pathsep.join(map(str, (cls, eng, test, jar))), 'local.fg.control.NpuTest')
run('java', '-cp', os.pathsep.join(map(str, (cls, eng, test, jar))), 'local.fg.control.VendorTest')
run('java', '-cp', os.pathsep.join(map(str, (cls, eng, test, jar))), 'local.fg.control.PackTest', here.parent / 'live/engine.txt')
plans.check(f'{eng}{os.pathsep}{test}')
run('java', '-cp', bt / 'lib/d8.jar', 'com.android.tools.r8.D8', '--release', '--min-api', '31', '--lib', jar, '--output', work, *sorted(cls.rglob('*.class')))

# aapt2 cannot open non-ASCII paths on Windows: run it inside work_dir with relative names
(work / 'AndroidManifest.xml').write_text(which.manifest(kind), 'utf-8')
shutil.rmtree(work / 'res', ignore_errors=True)  # a deleted resource must not survive into the next build
shutil.copytree(here / 'res', work / 'res')
which.resources(work / 'res', kind)
run(bt / f'aapt2{exe}', 'compile', '--dir', 'res', '-o', 'res.zip', cwd=work)
run(bt / f'aapt2{exe}', 'link', '-o', 'u.apk', '-I', jar, '--manifest', 'AndroidManifest.xml', 'res.zip', cwd=work)
# Fixed zip timestamps (SOURCE_DATE_EPOCH, else the zip epoch) so the same inputs give the same APK bytes.
# aapt2's own entries are rewritten too, keeping each entry's compression (resources.arsc stays stored).
epoch = max(315532800, int(os.environ.get('SOURCE_DATE_EPOCH', '315532800')))  # 1980-01-01, the earliest zip date
stamp = time.gmtime(epoch)[:6]
with zipfile.ZipFile(work / 'u.apk') as src, zipfile.ZipFile(work / 'p.apk', 'w') as z:
    for info in src.infolist():
        info.date_time = stamp
        z.writestr(info, src.read(info.filename))
    for f, name in [(work / 'classes.dex', 'classes.dex'), (work / 'engine.cer', 'assets/engine.cer'), (work / 'engine.txt', 'assets/engine.txt')] + [(here.parent / n, f'assets/legal/{n}') for n in ('LICENSE', 'LICENSE-EXCEPTION.md', 'THIRD_PARTY.md')] + [(f, f'assets/live/{f.name}') for f in sorted((work / 'live').iterdir()) if f.suffix in ('.spv', '.so', '.zip', '.txt')]:
        info = zipfile.ZipInfo(name, stamp)
        info.compress_type = zipfile.ZIP_DEFLATED
        info.external_attr = 0o644 << 16
        z.writestr(info, f.read_bytes())
shutil.move(work / 'p.apk', work / 'u.apk')
run(bt / f'zipalign{exe}', '-f', '4', work / 'u.apk', work / 'a.apk')
run('java', '-jar', bt / 'lib/apksigner.jar', 'sign', '--ks', key, '--ks-pass', f'file:{secret}', '--out', work / 'fgcontrol.apk', work / 'a.apk')
print((work / 'fgcontrol.apk').stat().st_size // 1024, 'KiB')
