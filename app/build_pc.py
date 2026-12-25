"""python build_pc.py <fgcontrol.apk> <platform-tools dir> <out_dir> [--beta]

Builds the setup tool for Windows with the compiler that comes with Windows, and puts everything a user needs into
<out_dir>: the tool with the app inside, adb and the manual."""
import base64, re, shutil, struct, subprocess, sys, tempfile, zlib
from pathlib import Path
here = Path(__file__).resolve().parent
apk, tools, out = (Path(a).resolve() for a in sys.argv[1:4])
csc = Path(r'C:\Windows\Microsoft.NET\Framework64\v4.0.30319\csc.exe')
sys.path.insert(0, str(here))
import which
beta = '--beta' in sys.argv[4:]
EXE = '프레임보간 베타 설치도구.exe' if beta else '프레임보간 설치도구.exe'


def icon(n=48):
    """The app's icon (res/drawable/icon.xml) as an .ico file."""
    rows = b''
    for y in range(n):
        rows += b'\0'
        for x in range(n):
            inside = 15 <= y < 33
            c = (77, 208, 196) if inside and 19.5 <= x + .5 < 28.5 else (255, 255, 255) if inside and (8 <= x < 17 or 31 <= x < 40) else (16, 48, 46)
            rows += bytes((*c, 255))
    chunk = lambda t, d: struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d))
    png = b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', n, n, 8, 6, 0, 0, 0)) + chunk(b'IDAT', zlib.compress(rows)) + chunk(b'IEND', b'')
    return struct.pack('<HHHBBBBHHII', 0, 1, 1, n, n, 0, 0, 1, 32, len(png), 22) + png


if not csc.exists():
    sys.exit(f'설치 도구 컴파일러를 찾을 수 없습니다: {csc}\nWindows 10/11에 들어 있는 .NET Framework 4.x가 필요합니다. '
             '꺼져 있으면 Windows 기능 켜기/끄기에서 .NET Framework 4.8을 켜고 다시 실행하세요.')
out.mkdir(parents=True, exist_ok=True)
for name in (EXE, '사용설명서.html', 'LICENSE', 'THIRD_PARTY.md'):  # leftovers from an older release must not ride along
    (out / name).unlink(missing_ok=True)
shutil.rmtree(out / 'adb', ignore_errors=True)
with tempfile.TemporaryDirectory() as t:
    t = Path(t)
    manifest = which.manifest(beta)
    (t / 'version').write_text(re.search(r'versionCode="(\d+)"', manifest)[1])
    # the tool compares its own version with the latest release, so it has to be the app's
    name = (re.search(r'versionName="([\d.]+)"', manifest)[1].split('.') + ['0'] * 3)[:4]
    (t / 'Version.cs').write_text(f'[assembly: System.Reflection.AssemblyVersion("{".".join(name)}")]\nstatic class Which {{ public const bool Beta = {str(beta).lower()}; }}\n')
    (t / 'icon.ico').write_bytes(icon())
    (t / 'app.manifest').write_text('''<assembly xmlns="urn:schemas-microsoft-com:asm.v1" manifestVersion="1.0">
<trustInfo xmlns="urn:schemas-microsoft-com:asm.v3"><security><requestedPrivileges><requestedExecutionLevel level="asInvoker"/></requestedPrivileges></security></trustInfo>
<application xmlns="urn:schemas-microsoft-com:asm.v3"><windowsSettings><dpiAware xmlns="http://schemas.microsoft.com/SMI/2005/WindowsSettings">true</dpiAware></windowsSettings></application>
</assembly>''')
    subprocess.run([str(x) for x in (csc, '/nologo', '/utf8output', '/codepage:65001', '/target:winexe', '/optimize', '/warn:4', f'/out:{t / "setup.exe"}', f'/win32icon:{t / "icon.ico"}',
                    f'/win32manifest:{t / "app.manifest"}', f'/resource:{apk},apk', f'/resource:{t / "version"},version', here / 'pc/Setup.cs', t / 'Version.cs')], check=True)
    shutil.copy(t / 'setup.exe', out / EXE)
(out / 'adb').mkdir()
for f in ('adb.exe', 'AdbWinApi.dll', 'AdbWinUsbApi.dll', 'NOTICE.txt'):
    shutil.copy(tools / f, out / 'adb' / f)
if (here / 'guide/사용설명서.html').exists():
    # one file: the pictures go inside
    def inline(m):
        img = here / 'guide' / m[1]
        if not img.exists():
            sys.exit(f'사용설명서 그림이 없습니다: {img}')
        return 'src="data:image/png;base64,' + base64.b64encode(img.read_bytes()).decode() + '"'
    page = re.sub(r'src="([^"]+\.png)"', inline, (here / 'guide/사용설명서.html').read_text('utf-8'))
    (out / '사용설명서.html').write_text(page, 'utf-8')
for name in ('LICENSE', 'THIRD_PARTY.md'):  # GPL-3.0 and the notices for what is bundled (libc++, adb)
    shutil.copy(here.parent / name, out / name)
print(*sorted(str(f.relative_to(out)) for f in out.rglob('*') if f.is_file()), sep='\n')
