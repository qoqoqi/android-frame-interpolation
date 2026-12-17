"""python run.py <adb.exe> <serial> <build_dir> [seconds=60] [lead=3 | auto] [interp|bypass]

The game may be started before or after this. It copies the build to the device, interpolates the main screen for the given time,
prints one STAT line per 5 s and removes the files again. Ctrl+C on the PC may leave it running until the time is up."""
import sys, subprocess
adb, serial, build = sys.argv[1:4]
seconds, lead, mode = (sys.argv[4:] + ['60', '3', 'interp'][len(sys.argv) - 4:])[:3]
D = '/data/local/tmp/fg_live'
run = lambda *c, **k: subprocess.run([adb, '-s', serial, *c], check=True, **k)
run('shell', f'mkdir -p {D}')
run('push', f'{build}/.', f'{D}/', stdout=subprocess.DEVNULL)
try:
    subprocess.run([adb, '-s', serial, 'shell', f'CLASSPATH={D}/live.dex timeout {float(seconds) + 10:.0f} app_process / Live {D} {float(seconds)} {lead if lead == "auto" else int(lead)} {mode}'])
finally:
    run('shell', f'rm -r {D}')
