"""python start.py <adb.exe> <serial> [--auto]: start the broker of the installed app over USB.

--auto, once per device: also register the app with the device's adb daemon, so that from then on it starts the broker by
itself as soon as Wi-Fi is connected. The device asks; choose "always allow". For that the daemon listens on port 5555 of
the network until this script ends. Registration is authorized by a one-time token file written over adb shell into the
app's own external folder; the intent that wakes the app authorizes nothing, since any app on the device can send it."""
import sys, subprocess, time, secrets
adb = [sys.argv[1], '-s', sys.argv[2]]
P, LOG, DONE = 'local.fg.control', '/data/local/tmp/fg_control.log', '/data/local/tmp/fg_enrolled'
FILES = f'/sdcard/Android/data/{P}/files'
TOKEN, RESULT = f'{FILES}/enroll-token', f'{FILES}/enroll-result'
shell = lambda c: subprocess.run([*adb, 'shell', c], capture_output=True, text=True, encoding='utf-8').stdout.strip()

def restart(*mode):
    """The daemon restarts, and everything it started ends with it."""
    subprocess.run([*adb, *mode], check=True)
    time.sleep(2)
    subprocess.run([*adb, 'wait-for-device'], check=True, timeout=30)

if not shell(f'pm path {P}'):
    sys.exit('the app is not installed')
if '--auto' in sys.argv[3:]:
    shell(f'rm -f {DONE}')
    restart('tcpip', '5555')
    try:
        # the app makes its own folder when it opens; one the shell made first might not be the app's to delete in
        shell(f'rm -f {RESULT}; am start -n {P}/.MainActivity; for i in 1 2 3 4 5 6 7 8 9 10; do [ -d {FILES} ] && break; sleep 0.5; done; mkdir -p {FILES}')
        shell(f"printf '5555 {secrets.token_hex(32)}' > {TOKEN}")
        shell(f'am start -n {P}/.MainActivity --ei enroll 5555')
        print('look at the device: "always allow from this computer" (fg-control), then allow', flush=True)
        end = time.time() + 125
        why = ''
        while not shell(f'ls {DONE}') and time.time() < end:
            why = shell(f'cat {RESULT} 2>/dev/null')
            if why and why != 'started':
                print(f'the app turned the registration token down: {why}')
                break
            time.sleep(1)
        ok = bool(shell(f'ls {DONE}'))
        shell(f'rm -f {DONE} {TOKEN} {RESULT}')
    finally:
        restart('usb')
    print('registered' if ok else 'not registered')
shell(f'''p=$(pm path {P} | head -1 | cut -d: -f2)
CLASSPATH=$p setsid app_process / --nice-name=fg_broker {P}.Broker $p </dev/null >{LOG} 2>&1 &
sleep 3''')
log = shell(f'cat {LOG}')
print(log)
sys.exit('broker running' not in log)
