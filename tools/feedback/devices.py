"""python tools/feedback/devices.py answers.csv [--add "MAKER MODEL" ...]

Sorts the answers of the feedback form (its sheet, downloaded as CSV) by device and says which ones have earned a line in the
README. Nothing is written unless --add names a device, and then only its name, chip, versions and the number of reports.

A device is confirmed by users when two different installations say it works, both diagnostics show the interpolation at work
(for a minute at least, close to twice the frames) and nobody reports a problem on the same version or a later one. Only
answers that allow it count for the README. The answers come from strangers: look at them before adding anything."""
import argparse, base64, binascii, csv, re, sys, zlib
from collections import defaultdict
from pathlib import Path

README = Path(__file__).resolve().parents[2] / 'README.md'
BEGIN, END = '<!-- 사용자 확인 시작: tools/feedback/devices.py -->', '<!-- 사용자 확인 끝 -->'
RESULT, WHAT, GAME, LONG, MORE, DEVICE, DIAG, PUBLIC = ('어땠나요?', '어떤 문제인가요?', '게임이나 앱 이름', '얼마나 써 봤나요?', '자세히 알려 주세요', '기기와 앱 버전', '진단 기록',
                                                        '기기 이름과 결과를 호환 기기 목록에 공개해도 될까요?')
TWICE, MINUTE, BIGGEST = 1.8, 60, 200_000


def unpack(s):
    """The diagnostics as text: as the app packs them (app/src/Feedback.java), or pasted as they are."""
    s = s.strip()
    if not s.startswith('FG1.'):
        return s
    try:
        b = re.sub(r'\s', '', s[4:])
        z = zlib.decompressobj(31)
        return z.decompress(base64.urlsafe_b64decode(b + '=' * (-len(b) % 4)), BIGGEST).decode('utf-8', 'replace')  # never more, whatever was sent
    except (binascii.Error, ValueError, zlib.error):
        return ''


def plain(s, longest=60):
    """Nothing in a name may become a link, a table cell or HTML in the README."""
    return re.sub(r'\s+', ' ', re.sub(r'[^\w .,()+/-]', ' ', s)).strip()[:longest]


def find(pattern, s):
    m = re.search(pattern, s, re.M)
    return m.groups() if m else None


def version(s):
    return tuple(int(n) for n in re.findall(r'\d+', s))


def age(a):
    """The app, and the engine in it: a fix may come with either."""
    return version(a.app), a.engine


class Answer:
    def __init__(self, row):
        self.row, d = row, unpack(row[DIAG])
        self.good, self.public = row[RESULT] == '잘 됨', row[PUBLIC] == '예'
        app, device, android = find(r'^프레임 보간 (?:베타 )?(\d[\d.]*)', d), find(r'^기기: (.+?) \((.*)\)$', d), find(r'^Android ([\w.]+)', d)
        self.known = bool(app and device and android)
        self.app, self.device, self.chip, self.android = (app[0], plain(device[0]), plain(device[1]), android[0]) if self.known else ('', plain(row[DEVICE]) or '모름', '', '')
        self.engine = int((find(r'^엔진 번호: (\d{1,6})', d) or find(r'엔진 (\d{1,6})', row[DEVICE]) or [0])[0])  # 0: before 0.24, which had none
        self.beta = bool(find(r'^프레임 보간 (베타|AYN) ', d))  # an app of its own with its own numbers: says nothing about the ordinary one
        self.seconds = self.fps = None
        if m := find(r'^(?:지금|지난) 보간: (\d+)분 (\d+)초.*평균 (\d+) → (\d+)fps(?:.*쉰 시간 (\d+)초)?', d):  # app/src/Session.java
            self.seconds, self.fps = int(m[0]) * 60 + int(m[1]) - int(m[4] or 0), (float(m[2]), float(m[3]))
        elif m := find(r'^STAT rest=0 .*?\bin_fps=([\d.]+) .*?\bout_fps=([\d.]+)', d):  # five seconds of it, copied while it was at work
            self.fps = float(m[0]), float(m[1])
        self.proven = bool(not self.beta and not find(r'^(시험 엔진|직접 만든 엔진): ', d) and self.fps and self.fps[0] >= 15 and self.fps[1] >= TWICE * self.fps[0] and (self.seconds is None or self.seconds >= MINUTE))
        self.marks = {l.strip() for l in d.splitlines() if re.search(r'\(\d\d-\d\d \d\d:\d\d:\d\d\)$', l)} or {d}  # the dated lines of its log: two reports that share one are from one installation

    def text(self):
        r = self.row
        numbers = '숫자 없음' if not self.fps else f'{self.fps[0]:.0f} → {self.fps[1]:.0f}fps' + (f', {self.seconds // 60}분 {self.seconds % 60}초' if self.seconds is not None else ', 5초')
        said = ' / '.join(re.sub(r'\s+', ' ', x)[:300] for x in (r[WHAT], r[GAME], r[LONG], r[MORE]) if x)
        return f'  - {r[RESULT]} · 앱 {"베타 " * self.beta}{self.app or "?"}{f" 엔진 {self.engine}" if self.engine else ""} · Android {self.android or "?"} · {numbers} · 공개 {"가능" if self.public else "안 함"}' + (f'\n    {said}' if said else '')


def installations(answers):
    groups = []
    for a in answers:
        same = [g for g in groups if g & a.marks]
        groups = [g for g in groups if not g & a.marks] + [a.marks.union(*same)]
    return len(groups)


def judge(answers):
    """The word for a device, and the answers that speak for it."""
    works = [a for a in answers if a.good and a.proven and a.known]
    bad = [a for a in answers if not a.good and not a.beta]
    if works and any(not b.app or age(b) >= min(age(a) for a in works) for b in bad):
        return '엇갈림', works
    if works:
        return ('사용자 확인' if installations(works) >= 2 else '제보 1건'), works
    return ('문제 있음' if installations(bad) >= 2 else '문제 제보 1건') if bad else '숫자 없음', works


def line(works):
    newest = max(works, key=age)
    return f'| {newest.device} | {newest.chip or "모름"} | {", ".join(sorted({a.android for a in works}, key=version))} | {newest.app} | {installations(works)} |'


def add(readme, new):
    """`readme` with the lines in `new` ({device: line}) in the table between the marks; a device already there gets its new line."""
    head, rest = readme.split(BEGIN)
    body, tail = rest.split(END)
    rows = {l.split('|')[1].strip().casefold(): l for l in body.splitlines() if l.startswith('| ') and not l.startswith('| 기기 |')}
    rows.update({k.casefold(): v for k, v in new.items()})
    return head + BEGIN + '\n| 기기 | 칩 | Android | 확인한 버전 | 제보 |\n|---|---|---|---|---|\n' + ''.join(rows[k] + '\n' for k in sorted(rows)) + END + tail


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('answers', type=Path)
    p.add_argument('--add', nargs='+', default=[], metavar='DEVICE')
    p.add_argument('--readme', type=Path, default=README)
    a = p.parse_args()
    with a.answers.open(encoding='utf-8-sig', newline='') as f:
        rows = csv.DictReader(f)
        if missing := {RESULT, WHAT, GAME, LONG, MORE, DEVICE, DIAG, PUBLIC} - set(rows.fieldnames or ()):
            sys.exit(f'설문지의 답이 아닙니다. 없는 칸: {", ".join(sorted(missing))}')
        devices = defaultdict(list)
        for r in rows:
            x = Answer({k: v or '' for k, v in r.items() if k})
            devices[x.device.casefold()].append(x)
    for k, xs in sorted(devices.items(), key=lambda i: -len(i[1])):
        print(f'{xs[-1].device}{f" ({xs[-1].chip})" if xs[-1].chip else ""}: {judge(xs)[0]}, 답 {len(xs)}개')
        print('\n'.join(x.text() for x in xs) + '\n')
    new = {}
    for name in a.add:
        word, works = judge(devices.get(plain(name).casefold(), []))
        works = [x for x in works if x.public]
        if word != '사용자 확인' or installations(works) < 2:
            sys.exit(f'{name}: 넣지 않았습니다. 공개해도 되는 서로 다른 기기의 "잘 됨" 제보가 2건 이상이고 문제 제보가 없어야 합니다(지금: {word}, 공개 가능 {installations(works)}건).')
        new[works[0].device] = line(works)
    if new:
        a.readme.write_text(add(a.readme.read_text('utf-8'), new), 'utf-8', newline='\n')
        print('README에 넣음: ' + ', '.join(new))


if __name__ == '__main__':
    if hasattr(sys.stdout, 'reconfigure'):
        sys.stdout.reconfigure(encoding='utf-8')
    main()
