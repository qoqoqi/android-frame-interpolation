"""Execution plan for the mobile (image based) interpolator. Data only; replayed by ../engine/engine.hpp in
the app and by android/fg_img_host.cpp for measurements.

Images: (format, w, h). Image 0 = A, 1 = B, 2 = output.
"""
import math
from dataclasses import dataclass, field

KERNELS = ['luma', 'half', 'search', 'search4', 'search5', 'search6', 'search8', 'median', 'occl', 'synth', 'keep', 'pack', 'search4p', 'cut', 'hud_stroke', 'hud_reduce', 'hud_grow', 'hud_synth', 'hud_text', 'look', 'pack3', 'pick1', 'pick', 'fixed', 'mix', 'mid']
# searchN = search.comp with the sample count fixed at compile time, p = reads packed luma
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


# the first version (3.6 ms on the Duo, more double images)
FAST = dict(S=8, lam_parent=0.01, steps=1, history=False, static=0.0, cap=1e4, detail=0.0, soft=0.0, lam_hist=0.02, adapt=None, cut=None)

# motion searched at 2/3 of the usual size, the picture itself still made at full size
LIGHT = dict(light=True)

# Less work for about the same picture (docs/GPU_SAVER.md): no medians between the pyramid levels, which makes room for no local
# steps on the finest one, and two reads instead of four for the brightness. Its costs are lower, so cuts need lower limits.
SAVE = dict(save=True)


def analysis(W, H, light=False):
    """Size of the motion search: 1/3 of the picture, so 640x360 for 1080p. Larger screens get about the same, not more."""
    n = 4 if W * H > 3000000 else 3
    return 2 / (3 * n) if light else 1 / n


def build(W, H, scale=None, light=False, levels=4, S=(8, 4, 4, 4), N=4, stride=4.0, lam=0.004, lam_parent=0.006, neighbours=4, steps=2,
          refine=2, median=True, occl=False, fb_level=1, fb_S=8, fb_thr=1.0, fb_soft=1.0, occl_k=0.06,
          fixed=True, fallback=True, gate0=0.45, gate1=0.4, gate_floor=1e-3, history=True, static=0.0, static_floor=0.1, cap=2.0, lam_hist=0.01, adapt=(15.0, 0.25), cut=(0.05, 0.2), detail=0.0, packed=True, soft=2.0, around=0.75, fb_b=1.0, hud=False, save=False, far=0.006):
    """S and stride may be lists: one entry per pyramid level, finest first."""
    scale = scale or analysis(W, H, light)
    save = save and not light
    if save: cut = (0.045, 0.2)
    # `far`: the coarsest level, a few cells only, looks again four times as far where nothing near fits (as if with this
    # lam_parent). A camera that starts to turn is followed much farther then. Near first: looking far at once jumps to the next tile
    # of a pattern. Something alike is found between two different scenes, too, so the ratio alone does not tell a cut.
    far = far if history else 0
    two = [1] if save and W * H <= 3000000 else []  # only checked at 1/3 of the picture
    imgs, ops = [], []
    Sl = list(S) if isinstance(S, (list, tuple)) else [S] * levels
    st = list(stride) if isinstance(stride, (list, tuple)) else [stride] * levels

    def image(fmt, w, h):
        imgs.append((fmt, w, h))
        return len(imgs) - 1

    A, B, OUT = (image(RGBA8, W, H) for _ in range(3))
    sizes = [(int(round(W * scale)), int(round(H * scale)))]
    for _ in range(levels - 1):
        sizes.append((max(8, sizes[-1][0] // 2), max(8, sizes[-1][1] // 2)))
    L = [[image(R16F, *s) for s in sizes] for _ in range(2)]
    for k, src in enumerate((A, B)):
        ops.append(Dispatch('luma', *sizes[0], [src], L[k][0], [*sizes[0], W, H, *two], barrier=k == 1))
    for l in range(1, levels):
        for k in range(2):
            ops.append(Dispatch('half', *sizes[l], [L[k][l - 1]], L[k][l], [*sizes[l]], barrier=k == 1))
    luma = [L[0][0], L[1][0]]
    if packed:
        assert N == 4 and fixed and set(st) == {4.0}
        P = [[image(RGBA8, *s) for s in sizes] for _ in range(2)]
        for l in range(levels):
            for k in range(2):
                ops.append(Dispatch('pack', *sizes[l], [L[k][l]], P[k][l], [*sizes[l]], barrier=k == 1 and l == levels - 1))
        L = P
    ops.append(Mark('pyramid'))

    def grid(l, s):
        return tuple(math.ceil(v / s) for v in sizes[l])

    hist = image(RGBA16F, *grid(0, Sl[0])) if history else None

    def estimate(jobs, last, sl, sub, hist=None):
        """jobs: list of (a, b, sa, sb) run side by side; returns their fields at level `last`."""
        cur = [None] * len(jobs)
        for l in range(levels - 1, last - 1, -1):
            s = sl[l]
            gw, gh = grid(l, s)
            for phase in (['search'] + (['far'] if far and l == levels - 1 else []) + (['median'] if median and not (save and l > last) else []) + (['refine'] if l == last and sub else [])):
                for n, (a, b, sa, sb) in enumerate(jobs):
                    o = image(RGBA16F, gw, gh)
                    done = n == len(jobs) - 1
                    if phase == 'median':
                        ops.append(Dispatch('median', gw, gh, [cur[n]], o, [gw, gh], barrier=done))
                    else:
                        fine, wide = phase == 'refine', phase == 'far'
                        has = cur[n] is not None
                        same = fine or wide or not has  # starts from a field of this level
                        sb_ = s if same else sl[l + 1]
                        bw, bh = (gw, gh) if same else grid(l + 1, sb_)
                        use = hist is not None and not fine and not wide
                        ratio = 1.0 if fine or wide else 0.5
                        ops.append(Dispatch('search4p' if packed else f'search{N}' if fixed else 'search', gw, gh, [L[a][l], L[b][l], cur[n] if has else L[a][l], hist if use else L[a][l]], o,
                                            [gw, gh, *sizes[l], bw, bh, int(has), int(not fine),
                                             N, 0 if same else neighbours, sub if fine else 0 if save and l == 0 else steps + wide, int(use)],
                                            [s, ratio * s / sb_, 1 / ratio, st[l], sa, sb, 0.0 if fine else lam,
                                             0.0 if fine else far if wide else lam_parent, 0.5 if fine else 4.0 if wide else 1.0, 0.5 ** l,
                                             *(2 ** l / (sl[0] * g) for g in grid(0, sl[0])), cap, lam_hist, *(adapt if adapt and not fine else (0.0, 0.0))], barrier=done))
                    cur[n] = o
        return cur

    V, = estimate([(0, 1, -1.0, 1.0)], 0, Sl, refine, hist)
    ops.append(Mark('motion'))
    OC, ouv = V, (1.0, 1.0)
    if occl:
        K, J = estimate([(0, 1, 0.0, 1.0), (1, 0, 0.0, 1.0)], fb_level, [fb_S] * levels, 0)
        gw, gh = grid(fb_level, fb_S)
        OC = image(RGBA16F, gw, gh)
        ops.append(Dispatch('occl', gw, gh, [K, J], OC, [gw, gh], [fb_S, fb_thr, fb_soft]))
        ouv = (sizes[fb_level][0] / (fb_S * gw), sizes[fb_level][1] / (fb_S * gh))
    elif cut:
        cw, ch = grid(0, Sl[0])
        OC = image(RGBA16F, cw, ch)
        ops.append(Dispatch('cut', 8, 8 * ch, [V, *luma], OC, [20, 12, cw, ch, Sl[0]], [*cut]))
    ops.append(Mark('occlusion'))
    (aw, ah), (gw, gh) = sizes[0], grid(0, Sl[0])
    hud = hud and not light
    if hud:
        if occl or not cut or not fallback or static:
            raise ValueError("HUD protection needs the default cut and fallback path")
        dw, dh = (aw + 3) // 4, (ah + 3) // 4
        stroke = image(RGBA8, aw, ah)
        reduced = image(RGBA8, dw, dh)
        mask = image(RGBA16F, dw, dh)
        text = image(RGBA16F, gw, gh)
        ops.append(Dispatch('hud_stroke', aw, ah, [*luma, OC, V], stroke, [aw, ah], [aw / (Sl[0] * gw), ah / (Sl[0] * gh)]))
        ops.append(Dispatch('hud_reduce', dw, dh, [stroke], reduced, [dw, dh]))
        ops.append(Dispatch('hud_text', gw, gh, [reduced, V], text, [gw, gh], [Sl[0] / (4 * dw), Sl[0] / (4 * dh)]))
        ops.append(Dispatch('hud_grow', dw, dh, [reduced, OC, text], mask, [dw, dh],
                            [4 * dw / (Sl[0] * gw), 4 * dh / (Sl[0] * gh)]))
        # The HUD path uses the otherwise unused occlusion scale for its 4x4 grid.
        ouv = aw / (4 * dw), ah / (4 * dh)
        OC = mask
    ops.append(Dispatch('hud_synth' if hud else 'synth', W, H, [A, B, V, OC], OUT, [W, H, int(occl), int(fallback), int(bool(cut) and not occl), int(light)],
                        [aw / (Sl[0] * gw), ah / (Sl[0] * gh), 1 / aw, 1 / ah, *ouv, occl_k, gate0, gate1, gate_floor, static, static_floor, detail, soft, around, fb_b]))
    ops.append(Mark('synthesis'))
    if history:
        ops.append(Dispatch('keep', gw, gh, [V], hist, [gw, gh], [0.0, 0.0, Sl[0]]))
        ops.append(Mark('history'))
    return Plan(W, H, imgs, ops)


def fine(W, H):
    """The finer plan (docs/QUALITY_SEARCH.md): the search ends at half the analysis size, then cells of 4x4 pixels at analysis size
    pick among the vectors around them; fixed text and HUD are a layer of their own; the drawing only reads what `mix` decided."""
    n = 4 if W * H > 3000000 else 3
    aw, ah = int(round(W / n)), int(round(H / n))
    p = build(W, H, scale=1 / (2 * n), S=(4, 4, 4, 4), stride=[3.0, 3.0, 4.0, 4.0], packed=False, save=True, lam=0.002, lam_hist=0.005, far=0.012)
    ops = p.ops

    def image(fmt, w, h):
        p.images.append((fmt, w, h))
        return len(p.images) - 1

    kind = lambda k: [o for o in ops if isinstance(o, Dispatch) and o.kernel == k]
    search = kind('search4')
    search[-2].i[10] = 2  # local steps on the last level too: there is no finer one
    look = [image(RGBA8, aw, ah) for _ in range(2)]
    for o, y in zip(kind('luma'), look):
        o.kernel, o.tex, o.i = 'half', [y], [o.w, o.h]
    ops[:0] = [Dispatch('look', aw, ah, [k], look[k], [aw, ah, W, H], [0.8 * n / 3, 2.0 * n], barrier=k == 1) for k in range(2)]
    # the search reads packed brightness, but for the coarsest level, which is a few cells only
    packed = {}
    for o in search[2:]:
        for y in o.tex[:2]:
            packed.setdefault(y, None)
    at = ops.index(search[0])
    for k, y in enumerate(packed):
        _, w, h = p.images[y]
        packed[y] = image(RGBA8, w, h)
        ops.insert(at + k, Dispatch('pack3', w, h, [y], packed[y], [w, h], barrier=k == len(packed) - 1))
    for o in search[2:]:
        o.kernel, o.tex = 'search4p', [packed.get(t, t) for t in o.tex]
    cut, = kind('cut')
    # Its costs come from the colour picture. Two dark scenes, or two alike bright ones, cost little in absolute terms, so the
    # absolute limit is low and the ratio to standing still decides; 0.3 still held on whole-screen pans of 128 px a game frame
    # (docs/QUALITY_SEARCH.md). The original method keeps its limits: there the same pair cut fast pans.
    cut.tex, cut.i[4], cut.f = [cut.tex[0], *look], 8, [0.005, 0.3]
    synth, = kind('synth')
    V = synth.tex[2]
    gw, gh = p.images[V][1:]
    w, h = math.ceil(aw / 4), math.ceil(ah / 4)
    fields = [image(RGBA16F, w, h) for _ in range(5)]
    calm = image(RGBA16F, w, h)
    still, how = image(RGBA16F, w, h), image(RGBA8, w, h)
    v = fields[-1]  # still holds the field of the pair before when pick1 reads it
    new = [Dispatch('pick1', w, h, [*look, V, v], fields[0], [w, h, aw, ah, gw, gh], [4, 8, 2.0, 0.001])]
    for k, jump in enumerate((8, 4, 2, 1)):
        if jump == 1:  # single cells that differ from all around them tear flat places and thin lines
            new.append(Dispatch('median', w, h, [fields[k]], calm, [w, h]))
        new.append(Dispatch('pick', w, h, [*look, calm if jump == 1 else fields[k]], fields[k + 1], [w, h, aw, ah, w, h, jump], [4, 4, 1.0, 0.002, 0.03]))
    new += [Dispatch('fixed', w, h, [*look, v], still, [w, h, aw, ah, 2], [4, 0.03, 0.25, 0.45, 0.4, 1.0, 2.5, 0.3]),
            Dispatch('mix', w, h, [v, still, cut.out], how, [w, h], [4, 0.4, 0.4, 1e-3])]
    at = ops.index(synth)
    ops[at:at + 1] = [*new, Dispatch('mid', W, H, [0, 1, v, how], 2, [W, H], [aw / (4 * w), ah / (4 * h), 1 / aw, 1 / ah, 0.5])]
    return p
