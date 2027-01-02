"""python updates.py <updates.txt> app <frame-interpolation-N.apk>
python updates.py <updates.txt> engine <frame-interpolation.dll> final|trial
python updates.py <updates.txt> final <edition> <number>
python updates.py <updates.txt> again <the apk in the release> <the same version with the new engine in it>
python updates.py <updates.txt> check

Keeps the list the apps look at (docs/ENGINE_PACK.md, src/News.java): the newest app of each kind and every engine. Start from the
one that is on GitHub, never from an old copy. The numbers come out of the files themselves, and it says what to upload where:
the files first, then `check`, and the list last. `check` also looks into the files of the newest app: whoever installs it has to
get the newest engine with it. It uploads nothing itself."""
import io, re, sys, urllib.error, urllib.request, zipfile
from pathlib import Path
HEAD = 'frame-interpolation updates 1'
FROM = 'https://github.com/qoqoqi/android-frame-interpolation/releases/download/'
ENGINE = re.compile(r'engine ([a-z]+) (\d+) (\d+) (final|trial) (.*)')


def words(text):
    m = {}
    for l in text.splitlines():
        k, _, v = l.partition(' ')
        if k in ('api', 'for', 'number', 'name', 'ko', 'en'):
            m[k] = v.strip()
    return m


def inside(dll):
    """What the engine at the end of the one file says about itself (Pack.inside)."""
    assert dll[:2] == b'MZ' and dll[-4:] == b'FGED', 'not a frame-interpolation.dll with an engine in it (pack.py)'
    e = dll[-8 - int.from_bytes(dll[-8:-4], 'big'):-8]
    assert e[:4] == b'FGE1', 'no engine'
    with zipfile.ZipFile(io.BytesIO(e[6 + int.from_bytes(e[4:6], 'big'):])) as z:
        return words(z.read('engine.txt').decode('utf-8'))


def tag(edition, number):
    return 'engine-' + ('' if edition == 'general' else edition + '-') + str(number)


def app_at(kind, version):
    tail = '' if kind == 'general' else '-' + kind
    return (f'v{version}' if kind == 'general' else f'app-{version}{tail}'), f'frame-interpolation-{version}{tail}.apk'


def engines(lines):
    return [(m[1], int(m[2]), int(m[3]), m[4]) for l in lines if (m := ENGINE.fullmatch(l))]


def add_app(lines, apk):
    apk = Path(apk)
    m = re.fullmatch(r'frame-interpolation-(\d+(?:\.\d+){1,3})(?:-(ayn))?\.apk', apk.name)
    assert m, 'the name the release gives it: frame-interpolation-N.apk, -ayn at the end for that edition'
    version, kind = m[1], m[2] or 'general'
    wrong = bundle_problem(lines, kind, held(apk))
    assert not wrong, wrong
    old = [l.split()[2] for l in lines if l.startswith(f'app {kind} ')]
    key = lambda v: [int(x) for x in v.split('.')]
    assert not old or key(version) > key(old[0]), f'{old[0]} is already in the list'
    t, f = app_at(kind, version)
    return [l for l in lines if not l.startswith(f'app {kind} ')] + [f'app {kind} {version}'], f'{apk} -> release {t}, named {f}' + (', marked as latest' if kind == 'general' else ', a pre-release')


def add_engine(lines, dll, how):
    assert how in ('final', 'trial')
    own = inside(Path(dll).read_bytes())
    api, number, edition = int(own['api']), int(own['number']), own['for']
    top = max((n for e, _, n, _ in engines(lines) if e == edition), default=0)
    assert number > top, f'engine {top} is in the list: raise the number in live/engine.txt and build again'
    ko, en = own.get('ko', ''), own.get('en', '')
    assert ko and en and '|' not in ko + en, 'pack.py needs ko= and en=: what is new, without a |'
    return lines + [f'engine {edition} {api} {number} {how} {ko}|{en}'], f'{dll} -> release {tag(edition, number)}, a pre-release, named frame-interpolation.dll'


def settle(lines, edition, number):
    out = [l.replace(' trial ', ' final ', 1) if (m := ENGINE.fullmatch(l)) and (m[1], m[3], m[4]) == (edition, number, 'trial') else l for l in lines]
    assert out != lines, 'no such trial engine'
    return out, 'nothing else to upload'


def newest(lines, edition):
    """The number of the engine everyone gets, for the newest kind of app; 0 before the first."""
    all_ = [(api, n) for e, api, n, how in engines(lines) if e == edition and how == 'final']
    return max(all_)[1] if all_ else 0


def held(apk):
    """The embedded descriptor has the edition and number (only a DLL also records the engine API)."""
    with zipfile.ZipFile(apk) as z:
        return words(z.read('assets/engine.txt').decode('utf-8'))


def bundle_problem(lines, edition, own):
    if own.get('for') != edition:
        return f'holds an engine for {own.get("for")}, not {edition}'
    n, want = int(own['number']), newest(lines, edition)
    if want and n != want:
        return f'holds engine {n}, not final engine {want}'
    # A first app can predate a published final engine, but not ship a known trial as its default.
    if not want and any(e == edition and number == n and how == 'trial'
                        for e, _, number, how in engines(lines)):
        return f'holds trial engine {n}'
    return None


def refill(lines, old, new):
    """The app of a release with another engine in it, and nothing else: same version, same code, same key."""
    old, new = Path(old), Path(new)
    assert old.name == new.name, 'the name stays the same'
    app = re.fullmatch(r'frame-interpolation-([\d.]+)(?:-(ayn))?\.apk', new.name)
    assert app, 'the name the release gives it: frame-interpolation-N.apk, -ayn at the end for that edition'
    version, kind = app[1], app[2] or 'general'
    assert f'app {kind} {version}' in lines, f'{version} is not the app in the list'
    rest = []
    for f in (old, new):
        with zipfile.ZipFile(f) as z:
            rest.append({n: z.read(n) for n in z.namelist() if not n.startswith(('META-INF/', 'assets/live/', 'assets/legal/')) and n != 'assets/engine.txt'})
    other = sorted(n for n in rest[0].keys() | rest[1].keys() if rest[0].get(n) != rest[1].get(n))
    assert not other, f'more than the engine differs, so it needs a version of its own: {", ".join(other)}'
    assert newest(lines, kind), 'no final engine to refill this release with'
    wrong = bundle_problem(lines, kind, held(new))
    assert not wrong, wrong
    return lines, f'{new} -> release {app_at(kind, version)[0]}, in place of the one there' + ('; the .zip (build_pc.py) and frame-interpolation.dll there, too' if kind == 'general' else '')


def stale(lines, get):
    """What a new user would get an old engine from."""
    for l in lines:
        w = l.split()
        if w[:1] != ['app']:
            continue
        t, f = app_at(w[1], w[2])
        apk = get(f'{t}/{f}')
        wrong = bundle_problem(lines, w[1], held(io.BytesIO(apk)))
        if wrong:
            yield f'{t}/{f} {wrong}'
        if w[1] != 'general':
            continue
        with zipfile.ZipFile(io.BytesIO(get(f'{t}/{f[:-4]}.zip'))) as z:
            if not any(apk in z.read(n) for n in z.namelist() if n.endswith('.exe')):
                yield f'{t}/{f[:-4]}.zip has another app in it'
        wrong = bundle_problem(lines, w[1], inside(get(f'{t}/frame-interpolation.dll')))
        if wrong:
            yield f'{t}/frame-interpolation.dll {wrong}'


def places(lines):
    for l in lines:
        w = l.split()
        if w[:1] == ['app']:
            yield '/'.join(app_at(w[1], w[2]))
    for e, _, n, _ in engines(lines):
        yield tag(e, n) + '/frame-interpolation.dll'


def main(at, what, *more):
    at = Path(at)
    ask = lambda p, how: urllib.request.urlopen(urllib.request.Request(FROM + p, method=how, headers={'User-Agent': 'frame-interpolation'}), timeout=30)
    lines = at.read_text('utf-8').splitlines() if at.exists() else [HEAD]
    assert lines[0] == HEAD, f'{at} is not the list'
    if what == 'check':
        bad = []
        for p in places(lines):
            try:
                ask(p, 'HEAD').close()
            except urllib.error.HTTPError as e:
                bad.append(f'{p}: {e.code}')
        if bad:
            sys.exit('not there: ' + ', '.join(bad))

        def get(p):
            with ask(p, 'GET') as r:
                return r.read()
        try:
            bad = list(stale(lines, get))
        except urllib.error.HTTPError as e:
            bad = [f'{e.url}: {e.code}']
        sys.exit('old engine in a release: ' + '; '.join(bad) if bad else print('every file in the list is there, and the newest app has the newest engine: upload the list'))
    lines, then = {'app': add_app, 'engine': add_engine, 'final': settle, 'again': refill}[what](lines, *more)
    at.write_text('\n'.join(lines) + '\n', 'utf-8', newline='\n')
    if what == 'final' or what == 'engine' and more[1] == 'final':
        then += '\nthe newest app, built again with this engine in it -> its release (updates.py ... again)'
    print(lines[-1] if what in ('app', 'engine') else '', then, f'then: updates.py {at} check', f'last: {at} -> release updates, a pre-release, named updates.txt', sep='\n')


if __name__ == '__main__':
    try:
        main(*sys.argv[1:])
    except (AssertionError, KeyError, TypeError) as e:
        sys.exit(f'{type(e).__name__}: {e}' if not isinstance(e, AssertionError) else str(e))
