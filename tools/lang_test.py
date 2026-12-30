"""python tools/lang_test.py: every Korean sentence the app or the installer shows has its English next to it, t("한국어", "English")."""
import re
from pathlib import Path
root = Path(__file__).resolve().parent.parent
KO, LIT = re.compile('[가-힣]'), r'"((?:[^"\\]|\\.)*)"'
PAIR = re.compile(r'\b[tT]\(\s*' + LIT + r',\s*' + LIT + r'\)')
KEEP = re.compile(r'Starter\.note\(.*|^\s*(//|/?\*).*|\{\{"홈".*|", 앱 "|"\(앞부분 생략\)\\n"|AssemblyTitle.*|"맑은 고딕"|Combine\(Here, "사용설명서.html"|broker running\|시작 실패')  # the diagnostics stay Korean, see app/src/Lang.java
bad, n = [], 0
for f in [*(root / 'app/src').glob('*.java'), root / 'app/pc/Setup.cs']:
    if f.stem in ('Broker', 'Session', 'Adb', 'Feedback', 'ConnectionDiagnostics', 'DiagnosticText', 'Lang', 'RecoveryStep', 'PairFinder'):
        continue
    text = f.read_text('utf-8-sig')
    for ko, en in PAIR.findall(text):
        n += 1
        marks = lambda s: sorted(re.findall(r'%[-\d.]*[a-z%]|\{\d\}', s))
        if KO.search(en.replace('사용설명서.html', '')) or not KO.search(ko) or not en.strip() or marks(ko) != marks(en) or ko.count('\\n') != en.count('\\n'):
            bad.append(f'{f.name}: {ko} / {en}')
    if f.suffix == '.cs':
        text = re.sub(r'(?s)    string Report\(\).*?\n    }\r?\n', '', text)
    for line in PAIR.sub('', text).splitlines():
        if f.stem == 'Starter' and not re.search(r'(problem|step) = |IllegalStateException\(|setContentT', line):
            continue
        if any(KO.search(s) for s in re.findall(LIT, KEEP.sub('', line))):
            bad.append(f'{f.name}: {line.strip()}')
print('\n'.join(bad))
assert n > 200 and not bad, f'{len(bad)} without English'
print(n, 'sentences in both languages ok')
