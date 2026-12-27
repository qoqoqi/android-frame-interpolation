"""python tools/feedback/devices_test.py: how the answers of the feedback form are sorted, and what may reach the README."""
import base64, csv, gzip, subprocess, sys, tempfile, unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import devices as d


def report(model='AYN Odin3', app='0.21', out=119, seconds='3분 5초', stamp='12-24 10:00:00', chip='QTI SM8750'):
    return (f'프레임 보간 {app}\n기기: {model} ({chip})\nAndroid 15, build\n연결: 됨\n지난 보간: {seconds}, 1분 전에 끝남, 평균 60 → {out}fps (가장 낮을 때 90)\n'
            f'\n기록(오래된 것부터):\n[연결 시도]\n   0.0초 앱을 엶 ({stamp})\n')


def answer(diag, result='잘 됨', public='예', device='x', pack=True):
    packed = 'FG1.' + base64.urlsafe_b64encode(gzip.compress(diag.encode())).decode().rstrip('=') if pack else diag
    return {d.RESULT: result, d.WHAT: '', d.GAME: '', d.LONG: '1시간 정도', d.MORE: '', d.DEVICE: device, d.DIAG: packed, d.PUBLIC: public, '답을 받을 연락처 (선택)': 'me@example.com'}


def judge(*rows):
    return d.judge([d.Answer(r) for r in rows])[0]


class Test(unittest.TestCase):
    good = answer(report()), answer(report(stamp='12-25 11:00:00'), pack=False)

    def test_beta(self):
        b = d.Answer(answer(report(app='베타 0.1')))
        self.assertEqual((b.app, b.beta, b.proven), ('0.1', True, False))
        self.assertEqual(judge(*self.good, answer(report(app='베타 0.1'), result='문제 있음')), judge(*self.good))  # not a word against the ordinary app

    def test_reads(self):
        a = d.Answer(self.good[0])
        self.assertEqual((a.device, a.chip, a.android, a.app, a.seconds, a.fps, a.proven), ('AYN Odin3', 'QTI SM8750', '15', '0.21', 185, (60, 119), True))
        self.assertFalse(d.Answer(answer(report().replace('연결: 됨', '연결: 됨\n시험 엔진: e1 (0011223344556677)'))).proven)  # says nothing about the version itself
        r = d.Answer(answer(report().replace('때 90)', '때 90), 쉰 시간 150초')))  # mostly at rest: too short to count
        self.assertEqual((r.seconds, r.proven), (35, False))
        s = d.Answer(answer('프레임 보간 0.20\n기기: A B (C)\nAndroid 13, x\nSTAT rest=0 in_fps=60.1 in_gaps=[ 2:9 ] same=0 out_fps=119.8 out_gaps=[ ]\n'))
        self.assertTrue(s.proven and s.seconds is None)
        self.assertFalse(d.Answer(answer('프레임 보간 0.20\n기기: A B (C)\nAndroid 13, x\nSTAT rest=1 in_fps=60 x out_fps=120 \n')).proven)

    def test_words(self):
        self.assertEqual(judge(*self.good), '사용자 확인')
        self.assertEqual(judge(self.good[0]), '제보 1건')
        self.assertEqual(judge(self.good[0], self.good[0]), '제보 1건')  # sent twice from one installation
        self.assertEqual(judge(answer(report(out=78)), answer(report(out=78, stamp='12-25 11:00:00'))), '숫자 없음')  # 1.3 times is not twice
        self.assertEqual(judge(answer(report(seconds='0분 20초'))), '숫자 없음')
        self.assertEqual(judge(answer('')), '숫자 없음')

    def test_problems(self):
        bad = lambda app, stamp: answer(report(app=app, stamp=stamp), '되지만 문제가 있음')
        self.assertEqual(judge(*self.good, bad('0.21', '12-26 09:00:00')), '엇갈림')
        self.assertEqual(judge(*self.good, bad('0.20', '12-20 09:00:00')), '사용자 확인')  # mended since
        self.assertEqual(judge(bad('0.21', '12-26 09:00:00'), bad('0.21', '12-27 09:00:00')), '문제 있음')

    def test_engine(self):
        e = lambda n, stamp='12-24 10:00:00', **k: answer(report(app='0.24', stamp=stamp).replace('연결: 됨', f'연결: 됨\n엔진 번호: {n}, 앱에 든 것'), **k)
        a = d.Answer(e(2))
        self.assertEqual(a.engine, 2)
        self.assertIn('앱 0.24 엔진 2 ·', a.text())
        self.assertEqual(d.Answer(answer('', device='A B, Android 15, 앱 0.24, 엔진 3')).engine, 3)  # the diagnostics were taken out
        self.assertEqual(d.Answer(self.good[0]).engine, 0)
        works = e(2), e(2, '12-25 11:00:00')
        self.assertEqual(judge(*works, e(1, '12-20 09:00:00', result='문제 있음')), '사용자 확인')  # mended by an engine alone
        self.assertEqual(judge(*works, e(2, '12-26 09:00:00', result='문제 있음')), '엇갈림')

    def test_hostile(self):
        a = d.Answer(answer(report(model='[x](http://evil) | <b>', chip='a|b')))
        self.assertFalse(set('[]<>|:') & set(d.line([a]).replace(' | ', '').strip('| ')))
        self.assertLessEqual(len(d.unpack('FG1.' + base64.urlsafe_b64encode(gzip.compress(b'a' * 5_000_000)).decode())), d.BIGGEST)
        for s in ('FG1.', 'FG1.%%%', 'FG1.aaaa', 'FG1.' + 'a' * 5):
            self.assertEqual(d.unpack(s), '')

    def test_readme(self):
        real = d.README.read_text('utf-8')
        once = d.add(real, {'AYN Odin3': '| AYN Odin3 | c | 15 | 0.21 | 2 |'})
        self.assertIn('| AYN Odin3 | c | 15 | 0.21 | 2 |', once)
        twice = d.add(once, {'ayn odin3': '| AYN Odin3 | c | 15 | 0.22 | 3 |'})
        self.assertEqual((twice.count('AYN Odin3 |'), once.split(d.BEGIN)[0], once.split(d.END)[1]), (once.count('AYN Odin3 |'), real.split(d.BEGIN)[0], real.split(d.END)[1]))

    def run_tool(self, rows, *more):
        with tempfile.TemporaryDirectory() as t:
            f, readme = Path(t) / 'a.csv', Path(t) / 'README.md'
            readme.write_text(f'위\n{d.BEGIN}\n{d.END}\n아래\n', 'utf-8')
            with f.open('w', encoding='utf-8', newline='') as o:
                w = csv.DictWriter(o, list(rows[0]))
                w.writeheader(), w.writerows(rows)
            r = subprocess.run([sys.executable, d.__file__, f, '--readme', readme, *more], capture_output=True, encoding='utf-8')
            return r, readme.read_text('utf-8')

    def test_tool(self):
        r, readme = self.run_tool(self.good)
        self.assertEqual((r.returncode, readme.count('Odin3')), (0, 0), r.stderr)  # nothing without --add
        self.assertNotIn('example.com', r.stdout)
        r, readme = self.run_tool(self.good, '--add', 'AYN Odin3')
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn('| AYN Odin3 | QTI SM8750 | 15 | 0.21 | 2 |', readme)
        for rows in (self.good[:1], (self.good[0], dict(self.good[1], **{d.PUBLIC: '아니요'}))):
            r, readme = self.run_tool(rows, '--add', 'AYN Odin3')
            self.assertEqual((r.returncode, readme.count('Odin3')), (1, 0))


if __name__ == '__main__':
    unittest.main()
