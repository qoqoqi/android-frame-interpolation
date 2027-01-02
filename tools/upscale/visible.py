"""Match currently displayed SurfaceViews with allocated buffers in Duo SurfaceFlinger dumps."""
import re


def active(dump, package):
    sizes = {}
    for key, size in re.findall(r'^\+ name:([0-9a-f]+) SurfaceView\[.*?w/h:(\d+x\d+)', dump, re.M):
        sizes.setdefault(key, set()).add(size)
    result = {}
    for key, name in re.findall(r'Output Layer [^(]+\(([0-9a-f]+) SurfaceView\[(.*?)\]\(BLAST\)', dump):
        if name.startswith(package + '/'):
            if len(sizes.get(key, ())) != 1:
                raise ValueError('Missing or ambiguous buffer size for ' + key)
            result[key] = next(iter(sizes[key]))
    if not result:
        raise ValueError('No visible SurfaceView for ' + package)
    return result


def measure(adb, remote, package, height):
    def snapshot():
        windows = adb('shell', 'dumpsys', 'window')
        if not any('mCurrentFocus=Window{' in line and ' ' + package + '/' in line
                   for line in windows.splitlines()):
            raise ValueError('Check game focus')
        return active(adb('shell', 'dumpsys', 'SurfaceFlinger'), package)

    before = snapshot()
    output = adb('shell', f'CLASSPATH={remote} app_process / GameMirror {height}')
    if snapshot() != before or 'mirror: SurfaceFlinger, apps only' not in output:
        raise ValueError('Layer or mirror path changed')
    line, = [line for line in output.splitlines() if line.startswith('MIRROR ')]
    _, logical, received, frames, spread = line.split()
    print(package, 'SurfaceView', before, 'logical', logical, 'received', received,
          'frames', frames, 'peak green range', spread)
    if int(frames) < 5 or int(spread) == 0:
        raise ValueError('Insufficient or flat sample. Retry in a visible game scene.')
