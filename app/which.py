"""The beta of the app: an app of its own beside the ordinary one, with numbers of its own (app/beta.txt: version code and name).

What differs is in src/Which.java; here is the part of it that is not Java."""
import re
from pathlib import Path
here = Path(__file__).resolve().parent
CODE = 'local.fg.control'


def swap(text, *pairs):
    for old, new in pairs:
        if old not in text:
            raise SystemExit(f'app/which.py: "{old}" is not there any more')
        text = text.replace(old, new)
    return text


def number():
    code, name = (here / 'beta.txt').read_text('utf-8').split()
    return code, name


def manifest(beta):
    s = (here / 'AndroidManifest.xml').read_text('utf-8')
    if not beta:
        return s
    code, name = number()
    s = re.sub(r'versionCode="\d+" android:versionName="[^"]+"', f'versionCode="{code}" android:versionName="{name}"', s, count=1)
    return swap(s, (f'package="{CODE}"', f'package="{CODE}.beta"'), ('android:name=".', f'android:name="{CODE}.'), (f'authorities="{CODE}.link"', f'authorities="{CODE}.beta.link"'))


def java(beta):
    s = (here / 'src/Which.java').read_text('utf-8')
    return swap(s, ('boolean BETA = false;', 'boolean BETA = true;')) if beta else s


def resources(folder, beta):
    """In a copy of res/: another name and another colour, so that the two can be told apart."""
    if beta:
        for f, old, new in ('values/strings.xml', 'Frame Interpolation<', 'Frame Interpolation Beta<'), ('values-ko/strings.xml', '프레임 보간<', '프레임 보간 베타<'), ('drawable/icon.xml', '#FF4DD0C4', '#FFFFB74D'):
            p = folder / f
            p.write_text(swap(p.read_text('utf-8'), (old, new)), 'utf-8')


if __name__ == '__main__':  # tools/test.sh
    import shutil, tempfile
    assert manifest(False) == (here / 'AndroidManifest.xml').read_text('utf-8')
    m = manifest(True)
    assert f'package="{CODE}.beta"' in m and 'android:name=".' not in m and f'"{CODE}.link"' not in m and re.search(r'versionName="\d+(\.\d+){1,2}"', m), m
    with tempfile.TemporaryDirectory() as t:
        shutil.copytree(here / 'res', Path(t) / 'res')
        resources(Path(t) / 'res', True)
    assert java(True) != java(False) and int(number()[0]) > 0
    log = (here.parent / 'CHANGELOG-BETA.md').read_text('utf-8')
    assert re.search(r'^## (\S+) ', log, re.M)[1] == number()[1], 'app/beta.txt and CHANGELOG-BETA.md'
    print('beta', *number(), 'ok')
