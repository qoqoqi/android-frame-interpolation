"""python updates_test.py <classes with News and NewsTest>: the list app/updates.py writes is the one the app reads."""
import io, subprocess, sys, tempfile, zipfile
from pathlib import Path
import importlib.util
spec = importlib.util.spec_from_file_location('updates', Path(__file__).resolve().parent / 'updates.py')
u = importlib.util.module_from_spec(spec)
spec.loader.exec_module(u)


def packed(**say):
    b = io.BytesIO()
    with zipfile.ZipFile(b, 'w') as z:
        z.writestr('engine.txt', ''.join(f'{k.rstrip("_")} {v}\n' for k, v in say.items()))
    return b.getvalue()


def dll(**say):
    e = b'FGE1' + (3).to_bytes(2, 'big') + b'sig' + packed(**say)
    return b'MZ' + bytes(100) + e + len(e).to_bytes(4, 'big') + b'FGED'


def no(call, *a):
    try:
        call(*a)
    except AssertionError:
        return
    raise SystemExit(f'taken: {a}')


with tempfile.TemporaryDirectory() as t:
    t = Path(t)
    at = t / 'updates.txt'

    def engine(n, how, edition='general', api=2, **more):
        f = t / f'{edition}{n}.dll'
        f.write_bytes(dll(api=api, name=f'e{n}', for_=edition, number=n, **({'ko': '새 것', 'en': 'New | thing'.replace(' |', '')} | more)))
        u.main(at, 'engine', f, how)

    def app(name, n, edition='general'):
        f = t / name
        with zipfile.ZipFile(f, 'w') as z:
            z.writestr('assets/engine.txt', f'# x\nnumber {n}\nfor {edition}\n')
        u.main(at, 'app', f)

    app('frame-interpolation-0.24.apk', 1)
    engine(2, 'final')
    engine(3, 'trial')
    no(engine, 3, 'final')
    no(engine, 2, 'final')
    no(lambda: engine(4, 'final', ko='a|b'))
    no(lambda: engine(4, 'final', ko=''))
    no(engine, 4, 'maybe')
    engine(2, 'final', 'ayn')
    app('frame-interpolation-0.2-ayn.apk', 2, 'ayn')
    no(app, 'frame-interpolation-0.3-ayn.apk', 2)
    no(app, 'frame-interpolation-0.25.apk', 1)
    no(app, 'frame-interpolation-0.23.apk', 3)
    no(app, 'fgcontrol.apk', 3)
    java = lambda want: subprocess.run(['java', '-cp', sys.argv[1], 'local.fg.control.NewsTest', at, want], check=True)
    java('2,0.24,2,3')
    app('frame-interpolation-0.25.apk', 2)
    no(u.main, at, 'final', 'general', '2')
    u.main(at, 'final', 'general', '3')
    java('2,0.25,3,3')
    assert sorted(u.places(at.read_text('utf-8').splitlines())) == ['app-0.2-ayn/frame-interpolation-0.2-ayn.apk', 'engine-2/frame-interpolation.dll', 'engine-3/frame-interpolation.dll', 'engine-ayn-2/frame-interpolation.dll', 'v0.25/frame-interpolation-0.25.apk']
print('app/updates.py ok')
