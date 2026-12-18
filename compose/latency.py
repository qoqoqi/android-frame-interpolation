"""python3 latency.py [gpu_ms=4] [mirror_ms=3]: how much later the picture appears with each way of taking the game's frames,
for 2x interpolation (30 -> 60 at 60 Hz, 60 -> 120 at 120 Hz). A model, not a measurement: replace the inputs with what
STAT reports on a device (gpu_ms, and got_ms for the mirror). Explained in ../docs/COMPOSITOR_PATH.md.

Time is counted from SurfaceFlinger's latch: a buffer ready before latch k is shown with refresh k (plus the display's
own pipeline, the same for every path and left out). The game's frame is ready at a random moment within a refresh.
Without interpolation frame N+1 is shown at the first latch after it is ready. With it, the frame between N and N+1
needs N+1, so it can be shown only at the first latch after the frame is in our hands plus GPU time plus submitting,
and N+1 itself one refresh after that.
"""
import math, sys

SUBMIT = 1.0  # ms from the end of our GPU work to SurfaceFlinger having it
BINDER = 0.3  # ms from SurfaceFlinger receiving the buffer to it being in the interpolation process

def added(path, r, gpu, mirror, steps=2000):
    total = 0.0
    for i in range(steps):
        q = (i + .5) / steps * r          # the game's frame is ready
        k = math.ceil(q / r)              # the latch that would show it
        have = {'layer': q,               # vkQueuePresentKHR in the game's process: for comparison only, not built
                'tap': q + BINDER,        # SurfaceFlinger receives the transaction (this branch)
                'latch': k * r,           # SurfaceFlinger latches it
                'mirror': k * r + mirror, # the mirror is composed at the latch, then drawn on the GPU (today's path)
                }[path]
        j = math.ceil((have + gpu + SUBMIT) / r)
        if path in ('latch', 'mirror'):
            j = max(j, k + 1)             # the latch that took it is already under way
        total += (j + 1) * r - k * r      # N+1 one refresh after the frame between
    return total / steps

if __name__ == '__main__':
    gpu = float(sys.argv[1]) if len(sys.argv) > 1 else 4.0
    mirror = float(sys.argv[2]) if len(sys.argv) > 2 else 3.0
    paths = ('layer', 'tap', 'latch', 'mirror')
    print(f'added delay in ms, best case (lead 1), GPU {gpu} ms, mirror {mirror} ms')
    print('%-16s' % '' + ''.join('%9s' % p for p in paths))
    for name, hz in ('30 -> 60, 60 Hz', 60), ('60 -> 120, 120 Hz', 120):
        r = 1000 / hz
        a = [added(p, r, gpu, mirror) for p in paths]
        assert a[0] <= a[1] <= a[2] <= a[3] + 1e-9, a
        print('%-16s' % name + ''.join('%9.1f' % x for x in a))
