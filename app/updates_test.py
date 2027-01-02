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
    no(app, 'frame-interpolation-0.25.apk', 3)  # trial must stay opt-in
    no(app, 'frame-interpolation-0.23.apk', 3)
    no(app, 'fgcontrol.apk', 3)
    java = lambda want: subprocess.run(['java', '-cp', sys.argv[1], 'local.fg.control.NewsTest', at, want], check=True)
    java('2,0.24,2,3')
    app('frame-interpolation-0.25.apk', 2)
    no(u.main, at, 'final', 'general', '2')
    u.main(at, 'final', 'general', '3')
    java('2,0.25,3,3')
    assert sorted(u.places(at.read_text('utf-8').splitlines())) == ['app-0.2-ayn/frame-interpolation-0.2-ayn.apk', 'engine-2/frame-interpolation.dll', 'engine-3/frame-interpolation.dll', 'engine-ayn-2/frame-interpolation.dll', 'v0.25/frame-interpolation-0.25.apk']

    # a new engine: the app in the release is filled again, with nothing else changed
    def apk(folder, n, name='frame-interpolation-0.25.apk', edition='general', **files):
        (t / folder).mkdir(exist_ok=True)
        with zipfile.ZipFile(t / folder / name, 'w') as z:
            z.writestr('assets/engine.txt', f'number {n}\nfor {edition}\n')
            z.writestr('assets/live/liblive.so', f'engine {n}')
            z.writestr('META-INF/FG.SF', f'signed {n}')
            z.writestr('classes.dex', files.get('code', 'app'))
        return t / folder / name
    old, new = apk('old', 2), apk('new', 3)
    before = at.read_bytes()
    u.main(at, 'again', old, new)
    assert at.read_bytes() == before
    no(u.main, at, 'again', old, apk('code', 3, code='another'))
    no(u.main, at, 'again', old, apk('low', 2))
    no(u.main, at, 'again', old, apk('wrong-edition', 3, edition='ayn'))
    no(u.main, at, 'again', old, apk('ahead', 4))
    no(u.main, at, 'again', apk('old', 2, 'frame-interpolation-0.24.apk'), apk('new', 3, 'frame-interpolation-0.24.apk'))

    def tool(apk_):
        b = io.BytesIO()
        with zipfile.ZipFile(b, 'w', zipfile.ZIP_DEFLATED) as z:
            z.writestr('setup.exe', b'MZ' + bytes(50) + apk_.read_bytes() + bytes(50))
        return b.getvalue()
    lines = at.read_text('utf-8').splitlines()
    online = {'v0.25/frame-interpolation-0.25.apk': new.read_bytes(), 'v0.25/frame-interpolation-0.25.zip': tool(new), 'v0.25/frame-interpolation.dll': dll(number=3, for_='general'),
              'app-0.2-ayn/frame-interpolation-0.2-ayn.apk': apk('new', 2, 'frame-interpolation-0.2-ayn.apk', 'ayn').read_bytes()}
    assert not list(u.stale(lines, online.get))
    # Exercise the public check independently of the local add/refill steps. Neither a trial
    # nor a same-number engine for the wrong edition belongs in a promoted user's download.
    engine(4, 'trial', 'ayn')
    ayn = 'app-0.2-ayn/frame-interpolation-0.2-ayn.apk'
    for edition, n in [('ayn', 4), ('general', 2)]:
        wrong = apk('bad', n, 'frame-interpolation-0.2-ayn.apk', edition).read_bytes()
        assert [x.split()[0] for x in u.stale(at.read_text('utf-8').splitlines(), (online | {ayn: wrong}).get)] == [ayn]
    assert u.bundle_problem(['engine ayn 2 4 trial x|x'], 'ayn', {'number': '4', 'for': 'ayn'})

    for p, bad in (('v0.25/frame-interpolation-0.25.zip', tool(old)), ('v0.25/frame-interpolation.dll', dll(number=2, for_='general')),
                   ('app-0.2-ayn/frame-interpolation-0.2-ayn.apk', apk('old', 1, 'frame-interpolation-0.2-ayn.apk', 'ayn').read_bytes())):
        assert [x.split()[0] for x in u.stale(lines, (online | {p: bad}).get)] == [p]
    assert len(list(u.stale(lines, (online | {'v0.25/frame-interpolation-0.25.apk': old.read_bytes()}).get))) == 2  # and the tool holds the other one
    assert u.newest(['engine general 3 5 final x|x', 'engine general 2 6 final x|x', 'engine general 3 7 trial x|x'], 'general') == 5
print('app/updates.py ok')
