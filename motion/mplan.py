"""Execution plan for the mobile (image based) interpolator. Data only; replayed by ../engine/engine.hpp in
the app and by android/fg_img_host.cpp for measurements.

Images: (format, w, h). Image 0 = A, 1 = B, 2 = output.
"""
import math
from dataclasses import dataclass, field

KERNELS = ['look', 'half', 'pack3', 'search4', 'search4p', 'search4o', 'median', 'cut', 'pick1', 'pick', 'fixed', 'mix', 'mid', 'keep', 'near', 'range']
# searchN, packN, pickN: N fixed at compile time (FIXED_N), p = reads packed luma, o = that and looks at the winner once more (OVER)
RGBA8, R16F, RGBA16F = 0, 1, 2


@dataclass
class Dispatch:
    kernel: str
    w: int
    h: int
    tex: list
    out: int
    i: list
    f: list = field(default_factory=list)
    barrier: bool = True


@dataclass
class Mark:
    name: str


@dataclass
class Plan:
    W: int
    H: int
    images: list
    ops: list


# the coarse search, finest level first: samples are STRIDE pixels apart
LEVELS, S, STRIDE = 4, 4, (3.0, 3.0, 4.0, 4.0)


def analysis(W, H, dense=False):
    """The picture is matched at 1/3 of its size, so 640x360 for 1080p. Larger screens get about the same, not more.
    `dense`: pictures of up to about 720p get as much, too. At 1080p a larger one did not help."""
    return 4 if W * H > 3000000 else 2 if dense and W * H <= 1100000 else 3


def fine(W, H, lam=0.002, lam_parent=0.006, lam_hist=0.005, far=0.012, cap=2.0, adapt=(15.0, 0.25), scene=(0.045, 0.2), dense=False):
    """The one plan (docs/QUALITY_SEARCH.md): the search ends at half the analysis size, then cells of 4x4 pixels at analysis size
    pick among the vectors around them; fixed text and HUD are a layer of their own; the drawing only reads what `mix` decided.

    `far`: the coarsest level, a few cells only, looks again four times as far where nothing near fits (as if with this
    lam_parent). A camera that starts to turn is followed much farther then. Near first: looking far at once jumps to the next tile
    of a pattern. Something alike is found between two different scenes, too, so the ratio alone does not tell a cut.

    Made pixels far darker or brighter than all near by in both pictures are pulled back (range.comp, near.comp),
    and vectors that differ from all around them are not remembered for the next pair (keep.comp)."""
    n = analysis(W, H, dense)
    aw, ah = int(round(W / n)), int(round(H / n))
    sizes = [(int(round(W * (1 / (2 * n)))), int(round(H * (1 / (2 * n)))))]
    for _ in range(LEVELS - 1):
        sizes.append((max(8, sizes[-1][0] // 2), max(8, sizes[-1][1] // 2)))
    grid = [tuple(math.ceil(v / S) for v in s) for s in sizes]
    gw, gh = grid[0]
    imgs, ops = [], []

    def image(fmt, w, h):
        imgs.append((fmt, w, h))
        return len(imgs) - 1

    def run(*a, **k):
        ops.append(Dispatch(*a, **k))

    A, B, OUT = (image(RGBA8, W, H) for _ in range(3))
    luma = [[image(R16F, *s) for s in sizes] for _ in range(2)]
    hist = image(RGBA16F, gw, gh)
    # the coarse search: a field per step
    steps = [(l, p) for l in reversed(range(LEVELS)) for p in ('search', *(['far'] if l == LEVELS - 1 else []), *(['median', 'refine'] if l == 0 else []))]
    field = [image(RGBA16F, *grid[l]) for l, _ in steps]
    cut = image(RGBA16F, gw, gh)
    look = [image(RGBA8, aw, ah) for _ in range(2)]
    for k in range(2):
        run('look', aw, ah, [(A, B)[k]], look[k], [aw, ah, W, H], [0.8 * n / 3, 2.0 * n], barrier=k == 1)
    for l in range(LEVELS):
        for k in range(2):
            run('half', *sizes[l], [luma[k][l - 1] if l else look[k]], luma[k][l], [*sizes[l]], barrier=k == 1)
    ops.append(Mark('pyramid'))
    # the search reads packed brightness, but for the coarsest level, which is a few cells only
    packed = [list(luma[0]), list(luma[1])]
    for l in reversed(range(LEVELS - 1)):
        for k in range(2):
            packed[k][l] = image(RGBA8, *sizes[l])
            run('pack3', *sizes[l], [luma[k][l]], packed[k][l], [*sizes[l]], barrier=k == 1 and l == 0)
    V = None
    for (l, phase), o in zip(steps, field):
        w, h = grid[l]
        if phase == 'median':
            run('median', w, h, [V], o, [w, h])
        else:
            refine, wide, has = phase == 'refine', phase == 'far', V is not None
            same = refine or wide or not has  # starts from a field of this level
            use = phase == 'search'  # the vectors of the pair before
            ratio = 1.0 if refine or wide else 0.5
            a, b = packed[0][l], packed[1][l]
            run('search4' if l == LEVELS - 1 else 'search4o' if l == 0 and phase == 'search' else 'search4p', w, h, [a, b, V if has else a, hist if use else a], o,
                [w, h, *sizes[l], *(grid[l] if same else grid[l + 1]), int(has), int(not refine), 4, 0 if same else 4, 2 + wide, int(use)],
                [S, ratio, 1 / ratio, STRIDE[l], -1.0, 1.0, 0.0 if refine else lam, 0.0 if refine else far if wide else lam_parent, 0.5 if refine else 4.0 if wide else 1.0, 0.5 ** l,
                 *(2 ** l / (S * g) for g in grid[0]), cap, lam_hist, *((0.0, 0.0) if refine else adapt)])
        V = o
    ops.append(Mark('motion'))
    run('cut', 8, 8 * gh, [V, *look], cut, [20, 12, gw, gh, 8], [*scene])  # one 8x8 workgroup per row of the motion grid
    ops.append(Mark('occlusion'))
    w, h = math.ceil(aw / 4), math.ceil(ah / 4)
    fields = [image(RGBA16F, w, h) for _ in range(5)]
    calm = image(RGBA16F, w, h)
    still, how = image(RGBA16F, w, h), image(RGBA8, w, h)
    v = fields[-1]  # still holds the field of the pair before when pick1 reads it
    seen = image(RGBA16F, w, h)
    run('range', w, h, look, seen, [w, h, aw, ah], barrier=False)
    run('pick1', w, h, [*look, V, v], fields[0], [w, h, aw, ah, gw, gh], [4, 8, 2.0, 0.001, 0.5, 0.008])
    for k, jump in enumerate((8, 4, 2, 1)):
        if jump == 1:  # single cells that differ from all around them tear flat places and thin lines
            run('median', w, h, [fields[k]], calm, [w, h])
        run('pick', w, h, [*look, calm if jump == 1 else fields[k], seen], fields[k + 1], [w, h, aw, ah, w, h, jump, int(k == 0)], [4, 4, 1.0, 0.002, 0.03, 0.008, 0.02])
    run('fixed', w, h, [*look, v], still, [w, h, aw, ah, 2], [4, 0.03, 0.25, 0.45, 0.4, 1.0, 2.5, 0.3])
    run('mix', w, h, [v, still, cut], how, [w, h], [4, 0.4, 0.4, 1e-3, 6.0])
    near = image(RGBA16F, w, h)
    run('near', w, h, [seen, v], near, [w, h])
    run('mid', W, H, [A, B, near, how], OUT, [W, H], [aw / (4 * w), ah / (4 * h), 1 / aw, 1 / ah, 0.5, 0.05, 6.0])
    ops.append(Mark('synthesis'))
    run('keep', gw, gh, [V], hist, [gw, gh], [2.0, 0.0, S])
    ops.append(Mark('history'))
    return Plan(W, H, imgs, ops)
