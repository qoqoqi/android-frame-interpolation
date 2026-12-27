"""A test build (--beta, never given out) and the one for AYN and Retroid (--ayn): apps of their own beside the ordinary one, with
numbers of their own (app/beta.txt, app/ayn.txt: version code and name).

What differs is in src/Which.java; here is the part of it that is not Java."""
import re
from pathlib import Path
here = Path(__file__).resolve().parent
CODE = 'local.fg.control'
KINDS = {'beta': ('Beta', '베타', '#FFFFB74D'), 'ayn': ('AYN', 'AYN', '#FF9575CD')}


def swap(text, *pairs):
    for old, new in pairs:
        if old not in text:
            raise SystemExit(f'app/which.py: "{old}" is not there any more')
        text = text.replace(old, new)
    return text


def number(kind):
    code, name = (here / f'{kind}.txt').read_text('utf-8').split()
    return code, name


def manifest(kind=''):
    s = (here / 'AndroidManifest.xml').read_text('utf-8')
    if not kind:
        return s
    code, name = number(kind)
    s = re.sub(r'versionCode="\d+" android:versionName="[^"]+"', f'versionCode="{code}" android:versionName="{name}"', s, count=1)
    return swap(s, (f'package="{CODE}"', f'package="{CODE}.{kind}"'), ('android:name=".', f'android:name="{CODE}.'), (f'authorities="{CODE}.link"', f'authorities="{CODE}.{kind}.link"'))


def java(kind=''):
    s = (here / 'src/Which.java').read_text('utf-8')
    return swap(s, ('String KIND = "";', f'String KIND = "{kind}";')) if kind else s


def resources(folder, kind=''):
    """In a copy of res/: another name and another colour, so that they can be told apart."""
    if kind:
        english, korean, colour = KINDS[kind]
        for f, old, new in ('values/strings.xml', 'Frame Interpolation<', f'Frame Interpolation {english}<'), ('values-ko/strings.xml', '프레임 보간<', f'프레임 보간 {korean}<'), ('drawable/icon.xml', '#FF4DD0C4', colour):
            p = folder / f
            p.write_text(swap(p.read_text('utf-8'), (old, new)), 'utf-8')


if __name__ == '__main__':  # tools/test.sh
    import shutil, tempfile
    assert manifest() == (here / 'AndroidManifest.xml').read_text('utf-8')
    for kind in KINDS:
        m = manifest(kind)
        assert f'package="{CODE}.{kind}"' in m and 'android:name=".' not in m and f'"{CODE}.link"' not in m and re.search(r'versionName="\d+(\.\d+){1,2}"', m), m
        with tempfile.TemporaryDirectory() as t:
            shutil.copytree(here / 'res', Path(t) / 'res')
            resources(Path(t) / 'res', kind)
        assert java(kind) != java() and int(number(kind)[0]) > 0
        if kind != 'beta':
            log = (here.parent / f'CHANGELOG-{kind.upper()}.md').read_text('utf-8')
            assert re.search(r'^## (\d\S*) ', log, re.M)[1] == number(kind)[1], f'app/{kind}.txt and CHANGELOG-{kind.upper()}.md'
        print(kind, *number(kind), 'ok')
