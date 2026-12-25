"""python pack.py <sdk_dir> <work_dir of build.py> <keystore> <password_file> <name> <out.fge> [ko=...] [en=...] [try=FG_X|한국어|English|한국어 설명|English words ...]

Makes a trial engine out of what build.py built (docs/ENGINE_PACK.md): the engine alone, signed with the key of the app.
It fits the app with the same key. `name` is shown in the app and written in its diagnostics."""
import os, re, sys, subprocess, shutil, zipfile
from pathlib import Path
here = Path(__file__).resolve().parent
sdk, work, key, secret = (Path(a).resolve() for a in sys.argv[1:5])
name, out = sys.argv[5], Path(sys.argv[6]).resolve()
more = [a.split('=', 1) for a in sys.argv[7:]]
tries = [v.split('|', 1) for k, v in more if k == 'try']
jar, cls, tmp = sdk / 'platforms/android-35/android.jar', work / 'classes', work / 'pack'
run = lambda *c: subprocess.run([str(x) for x in c], check=True)
shutil.rmtree(tmp, ignore_errors=True)
tmp.mkdir()
api = re.search(r'int API = (\d+);', (here / 'src/Pack.java').read_text('utf-8'))[1]
app = re.search(r'versionCode="(\d+)"', (work / 'AndroidManifest.xml').read_text('utf-8'))[1]  # as built: the app and its beta count apart
assert all(k in ('ko', 'en', 'try') and '\n' not in v for k, v in more), more
own = [p for n in ('Engine', 'Options', 'Plan', 'ServerJars') for p in cls.glob(f'local/fg/control/{n}*.class')] + [*cls.glob('Live*.class')]  # what runs in the process of the interpolation, and nothing else
run('java', '-cp', sdk / 'build-tools/35.0.0/lib/d8.jar', 'com.android.tools.r8.D8', '--release', '--min-api', '31', '--lib', jar, '--output', tmp, *own)
(tmp / 'engine.txt').write_text(''.join(f'{k} {v}\n' for k, v in [('api', api), ('app', app), ('name', name), *((k, v) for k, v in more if k != 'try')])
                              + (here.parent / 'live/engine.txt').read_text('utf-8') + ''.join(f'switch {k}|lab|0|{words}\n' for k, words in tries), 'utf-8', newline='\n')
with zipfile.ZipFile(tmp / 'engine.zip', 'w') as z:
    for f in [tmp / 'classes.dex', tmp / 'engine.txt'] + sorted(f for f in (work / 'live').iterdir() if f.suffix in ('.spv', '.so')):
        i = zipfile.ZipInfo(f.name, (1980, 1, 1, 0, 0, 0))
        i.compress_type, i.external_attr = zipfile.ZIP_DEFLATED, 0o644 << 16
        z.writestr(i, f.read_bytes())
run('javac', '-encoding', 'UTF-8', '-cp', cls, '-d', tmp, here / 'tool/SignPack.java')
run('java', '-cp', os.pathsep.join(map(str, (tmp, cls))), 'local.fg.control.SignPack', key, secret, tmp / 'engine.zip', out)
