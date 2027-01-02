"""python pack.py <sdk_dir> <work_dir of build.py> <keystore> <password_file> <name> <frame-interpolation.dll> glslang=<glslang>|dll=<file of tools/dropin/build.py> [ko=...] [en=...] [try=FG_X|한국어|English|한국어 설명|English words ...]

Makes the engine out of what build.py built (docs/ENGINE_PACK.md; one of your own: docs/CUSTOM_ENGINE.md): one DLL, with the
shaders for emulators in front and the engine for the app, signed, behind them. glslang= makes the front part as well, dll= takes
one that is there. It fits the app with the same key, and any other app of this edition whose user allows custom engines.
`name` is shown in the app and written in its diagnostics."""
import base64, os, re, sys, subprocess, shutil, zipfile
from pathlib import Path
here = Path(__file__).resolve().parent
sys.path.insert(0, str(here.parent / 'live'))
import choices
sdk, work, key, secret = (Path(a).resolve() for a in sys.argv[1:5])
name, out = sys.argv[5], Path(sys.argv[6]).resolve()
more = [a.split('=', 1) for a in sys.argv[7:]]
tries = [v.split('|', 1) for k, v in more if k == 'try']
shell, glslang = (next((Path(v).resolve() for k, v in more if k == w), None) for w in ('dll', 'glslang'))
more = [m for m in more if m[0] not in ('dll', 'glslang')]
assert out.suffix == '.dll' and (shell is None) != (glslang is None), 'a .dll, with either glslang= or dll='
cls, tmp = work / 'classes', work / 'pack'
run = lambda *c: subprocess.run([str(x) for x in c], check=True)
shutil.rmtree(tmp, ignore_errors=True)
tmp.mkdir()
api = re.search(r'int API = (\d+);', (here / 'src/Pack.java').read_text('utf-8'))[1]
assert all(k in ('ko', 'en', 'try') and '\n' not in v for k, v in more), more
shutil.copyfile(work / 'engine-classes/classes.dex', tmp / 'classes.dex')
(tmp / 'engine.txt').write_text(''.join(f'{k} {v}\n' for k, v in [('api', api), ('name', name), *((k, v) for k, v in more if k != 'try')])
                              + choices.text(work / 'live') + ''.join(f'switch {k}|lab|0|{words}\n' for k, words in tries), 'utf-8', newline='\n')
run('javac', '-encoding', 'UTF-8', '-cp', cls, '-d', tmp, here / 'tool/SignPack.java')
signer = ['java', '-cp', os.pathsep.join(map(str, (tmp, cls))), 'local.fg.control.SignPack', key, secret]
(tmp / 'maker.txt').write_bytes(subprocess.run([str(x) for x in signer], check=True, stdout=subprocess.PIPE).stdout.strip())  # whose it is: an app with another key can ask its user
with zipfile.ZipFile(tmp / 'engine.zip', 'w') as z:
    for f in [tmp / 'classes.dex', tmp / 'engine.txt', tmp / 'maker.txt'] + sorted(f for f in (work / 'live').iterdir() if f.suffix in ('.spv', '.so', '.txt')):
        i = zipfile.ZipInfo(f.name, (1980, 1, 1, 0, 0, 0))
        i.compress_type, i.external_attr = zipfile.ZIP_DEFLATED, 0o644 << 16
        z.writestr(i, f.read_bytes())
run(*signer, tmp / 'engine.zip', tmp / 'engine.signed')
engine = (tmp / 'engine.signed').read_bytes()
if glslang:
    shell = tmp / 'shaders.dll'
    run(sys.executable, here.parent / 'tools/dropin/build.py', glslang, shell, *([] if os.name == 'nt' else ['--no-dxbc']))  # that compiler comes with Windows
base = shell.read_bytes()
assert base[:2] == b'MZ' and base[-4:] != b'FGED', 'not a fresh file of tools/dropin/build.py'
engine = base + engine + len(engine).to_bytes(4, 'big') + b'FGED'  # Pack.inside() takes it apart
out.write_bytes(engine)
print(out.name, len(engine), 'bytes')
