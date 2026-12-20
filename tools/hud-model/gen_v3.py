"""v3 데이터: HUD 외형 다양화 + 월드 텍스트 하드 네거티브.

신규 HUD: 곡선 게이지(원호), 3D 마커(다이아몬드/핀), 원형 미니맵,
기울어진 패널, 원형 아이콘, 다양한 폰트/크기 텍스트.
하드 네거티브(마스크 아님): 간판/포스터/네온사인/건물 글자.
- moving: 배경 캔버스에 그려 패닝/줌과 함께 움직임
- static: 화면 고정 위치에 그리되 마스크 아님 (가장 어려움; 외형/위치로만 구분)
카테고리(테스트용): curved_gauge, marker3d, round_minimap, tilted_panel,
varied_fonts, world_neon, world_poster, world_static, world_moving, mixed_v3
"""
import json
import numpy as np
from PIL import Image, ImageDraw, ImageFont
import gen_data as G

W, H, CW, CH = G.W, G.H, G.CW, G.CH
CATS = ["curved_gauge", "marker3d", "round_minimap", "tilted_panel",
        "varied_fonts", "world_neon", "world_poster", "world_static",
        "world_moving", "mixed_v3"]

FONT_PATHS = [
    "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
    "/usr/share/fonts/truetype/dejavu/DejaVuSerif.ttf",
    "/usr/share/fonts/truetype/dejavu/DejaVuSerif-Bold.ttf",
    "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
    "/usr/share/fonts/truetype/dejavu/DejaVuSansMono-Bold.ttf",
    "/usr/share/fonts/truetype/noto/NotoSans-Condensed.ttf",
    "/usr/share/fonts/truetype/noto/NotoSans-CondensedBold.ttf",
    "/usr/share/fonts/truetype/noto/NotoSans-Black.ttf",
    "/usr/share/fonts/truetype/noto/NotoSans-Italic.ttf",
]
_font_cache = {}


def font(rng, size=None):
    p = FONT_PATHS[int(rng.integers(0, len(FONT_PATHS)))]
    s = int(size or rng.integers(8, 22))
    if (p, s) not in _font_cache:
        try:
            _font_cache[(p, s)] = ImageFont.truetype(p, s)
        except OSError:
            _font_cache[(p, s)] = G._font(s)
    return _font_cache[(p, s)]


def col(rng, lo=60, hi=255, a=255):
    return tuple(int(v) for v in rng.integers(lo, hi, 3)) + (a,)


WORDS = ["QUEST", "LEVEL UP", "HP", "MP", "SCORE", "COMBO x12", "WAVE 3",
         "DANGER", "CHECKPOINT", "ITEM GET", "BOSS", "TIME 01:23", "+500",
         "MISSION", "READY", "GO!", "x2", "LV.27", "GOLD 1,240"]
SIGNS = ["SHOP", "EXIT", "BAR", "HOTEL", "CAFE", "OPEN", "SALE", "24H",
         "NOODLE", "ARCADE", "CLINIC", "GARAGE", "MARKET", "INN", "GYM",
         "BOOKS", "PIZZA", "TAXI", "BANK", "POST"]


class Canvas:
    """HUD 레이어 + 마스크 동시 그리기 도우미."""

    def __init__(self):
        self.hud = Image.new("RGBA", (W, H), (0, 0, 0, 0))
        self.mask = Image.new("L", (W, H), 0)
        self.d = ImageDraw.Draw(self.hud)
        self.m = ImageDraw.Draw(self.mask)

    def both(self, fn, *a, fill=None, outline=None, width=1, **k):
        for draw, f, o in ((self.d, fill, outline),
                           (self.m, 255, 255 if outline else None)):
            try:
                fn(draw, *a, fill=f, outline=o, width=width, **k)
            except TypeError:  # arc/line 등 outline 없는 도형
                fn(draw, *a, fill=f, width=width, **k)

    def text(self, xy, s, f, fill, shadow=True):
        if shadow:
            self.d.text((xy[0] + 1, xy[1] + 1), s, font=f, fill=(0, 0, 0, 220))
            self.m.text((xy[0] + 1, xy[1] + 1), s, font=f, fill=255)
        self.d.text(xy, s, font=f, fill=fill)
        self.m.text(xy, s, font=f, fill=255)


def draw_curved_gauge(c, rng):
    # 원호 게이지 (좌하단/우하단/좌상단)
    r = int(rng.integers(18, 34))
    cx = int(rng.choice([r + 8, W - r - 8]))
    cy = int(rng.choice([H - r - 6, r + 8]))
    box = [cx - r, cy - r, cx + r, cy + r]
    start = float(rng.uniform(90, 180))
    sweep = float(rng.uniform(180, 300))
    frac = float(rng.uniform(0.15, 1.0))
    wdt = int(rng.integers(4, 9))
    c.both(lambda d, *a, **k: d.arc(*a, **k), box, start, start + sweep,
           fill=(30, 30, 30, 200), width=wdt)
    c.both(lambda d, *a, **k: d.arc(*a, **k), box, start, start + sweep * frac,
           fill=col(rng, 80), width=wdt)
    # 눈금
    for i in range(7):
        ang = np.deg2rad(start + sweep * i / 6)
        x1, y1 = cx + (r - wdt) * np.cos(ang), cy + (r - wdt) * np.sin(ang)
        x2, y2 = cx + (r + 3) * np.cos(ang), cy + (r + 3) * np.sin(ang)
        c.both(lambda d, *a, **k: d.line(*a, **k), [x1, y1, x2, y2],
               fill=(240, 240, 240, 255), width=1)
    c.text((cx - 12, cy - 6), f"{int(frac*100)}", font(rng, int(rng.integers(10, 16))),
           (255, 255, 255, 255))


def draw_marker3d(c, rng):
    # 다이아몬드/핀 마커 + 거리 텍스트 (화면 임의 위치, 가장자리 클램프 흉내)
    for _ in range(int(rng.integers(1, 4))):
        x = int(rng.integers(16, W - 16)); y = int(rng.integers(14, H - 30))
        s = int(rng.integers(5, 10))
        fill = col(rng, 120)
        if rng.random() < 0.5:  # 다이아몬드
            pts = [(x, y - s), (x + s, y), (x, y + s), (x - s, y)]
        else:  # 핀
            pts = [(x - s, y - s), (x + s, y - s), (x, y + s + 4)]
        c.both(lambda d, *a, **k: d.polygon(*a, **k), pts, fill=fill,
               outline=(255, 255, 255, 255))
        if rng.random() < 0.8:
            c.text((x - 10, y + s + 3), f"{int(rng.integers(5, 300))}m",
                   font(rng, int(rng.integers(8, 12))), (255, 255, 255, 255))


def draw_round_minimap(c, rng):
    r = int(rng.integers(20, 32))
    cx = int(rng.choice([r + 8, W - r - 8])); cy = r + 8
    alpha = int(rng.integers(90, 200))
    c.both(lambda d, *a, **k: d.ellipse(*a, **k), [cx - r, cy - r, cx + r, cy + r],
           fill=(20, 40, 30, alpha), outline=(235, 235, 235, 255), width=2)
    # 내부 지형선/점 (마스크 포함: 미니맵 전체가 HUD)
    for _ in range(int(rng.integers(3, 8))):
        px = cx + int(rng.integers(-r + 5, r - 5)); py = cy + int(rng.integers(-r + 5, r - 5))
        if (px - cx) ** 2 + (py - cy) ** 2 < (r - 4) ** 2:
            c.both(lambda d, *a, **k: d.ellipse(*a, **k), [px, py, px + 3, py + 3],
                   fill=col(rng, 100))
    # 플레이어 화살표
    c.both(lambda d, *a, **k: d.polygon(*a, **k),
           [(cx, cy - 6), (cx + 4, cy + 5), (cx - 4, cy + 5)], fill=(255, 255, 255, 255))
    c.text((cx - 4, cy - r - 2), "N", font(rng, 9), (255, 255, 255, 255))


def draw_tilted_panel(c, rng):
    # 기울어진(평행사변형) 패널 + 내부 바/텍스트
    w = int(rng.integers(60, 110)); h = int(rng.integers(22, 42))
    x = int(rng.choice([8, W - w - 16])); y = int(rng.choice([10, H - h - 10]))
    skew = int(rng.integers(6, 18)) * int(rng.choice([-1, 1]))
    pts = [(x + skew, y), (x + w + skew, y), (x + w, y + h), (x, y + h)]
    alpha = int(rng.integers(90, 210))
    c.both(lambda d, *a, **k: d.polygon(*a, **k), pts, fill=(12, 14, 24, alpha),
           outline=(200, 210, 230, 220))
    for i in range(int(rng.integers(1, 4))):
        yy = y + 5 + i * 10
        if yy + 5 < y + h:
            off = int(skew * (1 - (yy - y) / h))
            bw = int(rng.integers(24, max(w - 16, 25)))
            c.both(lambda d, *a, **k: d.polygon(*a, **k),
                   [(x + off + 6, yy), (x + off + 6 + bw, yy),
                    (x + off + 2 + bw, yy + 5), (x + off + 2, yy + 5)],
                   fill=col(rng, 90))
    if rng.random() < 0.7:
        c.text((x + skew + 6, y + 3), WORDS[int(rng.integers(0, len(WORDS)))],
               font(rng, int(rng.integers(9, 14))), (255, 255, 255, 255))


def draw_round_icons(c, rng):
    # 원형 아이콘 + 쿨다운 원호 + 단축키 문자
    n = int(rng.integers(2, 6))
    horiz = rng.random() < 0.6
    x0 = W // 2 - n * 15 if horiz else 10
    y0 = H - 34 if horiz else 36
    for i in range(n):
        x = x0 + i * 30 if horiz else x0
        y = y0 if horiz else y0 + i * 30
        r = int(rng.integers(10, 14))
        c.both(lambda d, *a, **k: d.ellipse(*a, **k), [x, y, x + 2 * r, y + 2 * r],
               fill=col(rng, 70, a=int(rng.integers(150, 256))),
               outline=(255, 255, 255, 255), width=2)
        if rng.random() < 0.6:  # 쿨다운 스윕
            c.both(lambda d, *a, **k: d.pieslice(*a, **k), [x, y, x + 2 * r, y + 2 * r],
                   -90, -90 + float(rng.uniform(60, 320)), fill=(0, 0, 0, 130))
        c.text((x + r - 3, y + 2 * r - 9), str(i + 1), font(rng, 9),
               (255, 255, 255, 255))


def draw_varied_fonts(c, rng):
    for _ in range(int(rng.integers(2, 5))):
        s = WORDS[int(rng.integers(0, len(WORDS)))]
        f = font(rng)  # 크기 8~21, 폰트 무작위
        tw = c.d.textlength(s, font=f)
        x = float(rng.uniform(4, max(W - tw - 4, 5)))
        y = float(rng.choice([rng.uniform(4, 30), rng.uniform(H - 34, H - 18),
                              rng.uniform(40, H - 50)]))
        fill = col(rng, 150) if rng.random() < 0.5 else (255, 255, 255, 255)
        if rng.random() < 0.4:  # 배경 박스
            c.both(lambda d, *a, **k: d.rectangle(*a, **k),
                   [x - 4, y - 2, x + tw + 4, y + f.size + 3],
                   fill=(0, 0, 0, int(rng.integers(80, 170))))
        c.text((x, y), s, f, fill, shadow=rng.random() < 0.7)


HUD_DRAWERS = {
    "curved_gauge": draw_curved_gauge, "marker3d": draw_marker3d,
    "round_minimap": draw_round_minimap, "tilted_panel": draw_tilted_panel,
    "round_icons": draw_round_icons, "varied_fonts": draw_varied_fonts,
}


def draw_world_sign(d, rng, x, y, kind):
    """배경 텍스트 요소. 마스크에 넣지 않는다. d는 대상 이미지 Draw."""
    word = SIGNS[int(rng.integers(0, len(SIGNS)))]
    if kind == "neon":
        f = font(rng, int(rng.integers(12, 22)))
        tw = d.textlength(word, font=f)
        glow = col(rng, 150)
        for dx, dy in [(1, 0), (-1, 0), (0, 1), (0, -1), (1, 1), (-1, -1)]:
            d.text((x + dx, y + dy), word, font=f, fill=glow[:3] + (120,))
        d.text((x, y), word, font=f, fill=(255, 255, 255, 255))
        if rng.random() < 0.6:
            d.rectangle([x - 4, y - 3, x + tw + 4, y + f.size + 4],
                        outline=glow, width=2)
    elif kind == "poster":
        w = int(rng.integers(34, 64)); h = int(rng.integers(44, 76))
        d.rectangle([x, y, x + w, y + h], fill=col(rng, 90, 240),
                    outline=(240, 240, 240, 255), width=2)
        f = font(rng, int(rng.integers(10, 16)))
        d.text((x + 4, y + 4), word, font=f, fill=(20, 20, 20, 255))
        for i in range(int(rng.integers(2, 5))):
            yy = y + 22 + i * 9
            if yy + 4 < y + h:
                d.rectangle([x + 4, yy, x + 4 + int(rng.integers(14, w - 8)), yy + 4],
                            fill=(40, 40, 40, 200))
        d.ellipse([x + w // 2 - 9, y + h - 24, x + w // 2 + 9, y + h - 6],
                  fill=col(rng, 80))
    else:  # sign: 간판 박스 + 글자 + 보조 바 (기존 world_signs 강화판)
        w = int(rng.integers(44, 100)); h = int(rng.integers(18, 40))
        d.rectangle([x, y, x + w, y + h], fill=(18, 18, 28, 230),
                    outline=(240, 240, 240, 255), width=2)
        f = font(rng, int(rng.integers(10, 18)))
        d.text((x + 5, y + 3), word, font=f, fill=col(rng, 170))
        if rng.random() < 0.7:
            d.rectangle([x + 5, y + h - 9, x + w - 10, y + h - 5],
                        fill=(230, 230, 230, 200))
        if rng.random() < 0.4:  # 원형 로고 흉내
            d.ellipse([x + w - 20, y + 3, x + w - 4, y + 19], fill=col(rng, 100),
                      outline=(255, 255, 255, 255))


def make_v3(rng, cat="mixed_v3"):
    bg = G.make_background(rng)
    seed = int(rng.integers(0, 2**31))
    static = cat == "world_static" or (cat == "mixed_v3" and rng.random() < 0.15)
    if static:
        dx = dy = 0
        movers = []
    else:
        dx = int(rng.integers(-16, 17)); dy = int(rng.integers(-7, 8))
        if dx == 0 and dy == 0:
            dx = 6
        movers = [(rng.integers(20, W - 20), rng.integers(30, H - 20),
                   rng.integers(-26, 27), rng.integers(-8, 9),
                   int(rng.integers(4, 14)),
                   tuple(int(v) for v in rng.integers(30, 240, 3)) + (255,))
                  for _ in range(int(rng.integers(0, 5)))]
    zoom = (not static) and rng.random() < 0.25
    x0 = (CW - W) // 2 - dx // 2
    y0 = (CH - H) // 2 - dy // 2

    # 월드 텍스트: moving은 캔버스에, static은 화면 좌표에 (프레임마다 같은 위치)
    world_kind = {"world_neon": "neon", "world_poster": "poster"}.get(cat, "sign")
    n_world = int(rng.integers(3, 8)) if cat.startswith("world") else \
        (int(rng.integers(1, 5)) if rng.random() < 0.75 else 0)
    static_signs = []
    if cat == "world_static" or (cat == "mixed_v3" and rng.random() < 0.35):
        # 화면 고정 월드 텍스트: 위치는 HUD처럼 고정이나 마스크 아님
        for _ in range(int(rng.integers(1, 4))):
            static_signs.append((int(rng.integers(6, W - 110)),
                                 int(rng.integers(6, H - 50)),
                                 ["neon", "poster", "sign"][int(rng.integers(0, 3))],
                                 int(rng.integers(0, 2**31))))
    else:
        d = ImageDraw.Draw(bg, "RGBA")
        for _ in range(n_world):
            kind = world_kind if cat.startswith("world") else \
                ["neon", "poster", "sign"][int(rng.integers(0, 3))]
            draw_world_sign(d, rng, int(rng.integers(4, CW - 110)),
                            int(rng.integers(4, CH - 80)), kind)

    frames, masks = [], []
    for t in (0, 1):
        if zoom:
            s = 1.0 + 0.05 * t
            cw, ch = int(W / s), int(H / s)
            cx, cy = x0 + W // 2, y0 + H // 2
            fr = bg.crop((cx - cw // 2, cy - ch // 2, cx + cw // 2, cy + ch // 2)).resize((W, H))
        else:
            fr = bg.crop((x0 + dx * t, y0 + dy * t, x0 + dx * t + W, y0 + dy * t + H))
        fr = fr.convert("RGBA")
        G.draw_moving(ImageDraw.Draw(fr, "RGBA"), movers, t)
        # 화면 고정 월드 텍스트 (마스크 제외)
        for (sx, sy, kind, sseed) in static_signs:
            draw_world_sign(ImageDraw.Draw(fr, "RGBA"),
                            np.random.default_rng(sseed), sx, sy, kind)
        # HUD: 기존 + 신규
        hud, mask, _ = G.hud_layer(np.random.default_rng(seed),
                                   variant=t if rng.random() < 0.3 else 0)
        c = Canvas()
        R = np.random.default_rng(seed + 999)
        if cat in HUD_DRAWERS:
            HUD_DRAWERS[cat](c, R)
            if rng.random() < 0.5:
                HUD_DRAWERS[cat](c, R)
        elif cat == "mixed_v3":
            for name, fn in HUD_DRAWERS.items():
                if R.random() < 0.45:
                    fn(c, R)
        else:  # world_* 카테고리도 신규 HUD 일부 포함
            for name, fn in HUD_DRAWERS.items():
                if R.random() < 0.25:
                    fn(c, R)
        hud.alpha_composite(c.hud)
        mask = mask | (np.asarray(c.mask) > 0)
        fr.alpha_composite(hud)
        frames.append(np.asarray(fr.convert("L")).astype(np.float32) / 255.0)
        masks.append(mask)
    a, b = frames
    x = np.stack([a, b, np.abs(a - b)]).astype(np.float32)
    # 배경 움직임 크기(threat 시뮬레이션용): 패닝량 + 줌 여부
    motion = float(np.hypot(dx, dy)) + (6.0 if zoom else 0.0)
    return x, (masks[0] | masks[1]).astype(np.float32), motion


def make_v3_dataset(n_per_cat, seed, cats=CATS):
    rng = np.random.default_rng(seed)
    xs, ys, cs, ms = [], [], [], []
    for cat in cats:
        for _ in range(n_per_cat):
            x, y, mo = make_v3(rng, cat)
            xs.append(x.astype(np.float16)); ys.append(y.astype(np.uint8))
            cs.append(cat); ms.append(mo)
    return np.stack(xs), np.stack(ys), cs, np.array(ms, np.float32)


if __name__ == "__main__":
    import time
    t0 = time.time()
    # 학습용: mixed_v3 위주 + 카테고리별 보강
    xtr, ytr, ctr, _ = make_v3_dataset(220, 555)
    xm, ym, _, _ = make_v3_dataset(900, 556, cats=["mixed_v3"])
    xtr = np.concatenate([xtr, xm]); ytr = np.concatenate([ytr, ym])
    np.savez_compressed("data_v3_train.npz", x=xtr, y=ytr)
    json.dump(ctr + ["mixed_v3"] * 900, open("cats_v3_train.json", "w"))
    print("v3 train", xtr.shape, "mask_frac", float(ytr.mean()), f"{time.time()-t0:.0f}s", flush=True)
    for name, seed in [("data_v3_test.npz", 20261221), ("data_v3_test2.npz", 777001)]:
        xte, yte, cte, mte = make_v3_dataset(100, seed)
        np.savez_compressed(name, x=xte, y=yte, motion=mte)
        json.dump(cte, open(name.replace("data_", "cats_").replace(".npz", ".json"), "w"))
        print(name, xte.shape, "mask_frac", float(yte.mean()), f"{time.time()-t0:.0f}s", flush=True)
