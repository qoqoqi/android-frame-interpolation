"""합성 HUD 데이터 생성기.

움직이는 배경(패닝/줌/이동 오브젝트) 위에 화면 고정 HUD 요소를 얹은
프레임 쌍(이전/현재 luma)과 정답 마스크를 생성한다.
입력 채널: [luma_a, luma_b, |a-b|]  (앱 분석 해상도 luma 쌍에서 얻을 수 있는 정보만)
해상도: 256x144 (분석 640x360의 0.4배)
"""
import numpy as np
from PIL import Image, ImageDraw, ImageFont

W, H = 256, 144
CW, CH = 340, 200  # 배경 캔버스 (패닝 여유)


def _font(size):
    for p in ("/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
              "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"):
        try:
            return ImageFont.truetype(p, size)
        except OSError:
            pass
    return ImageFont.load_default()


def make_background(rng):
    """절차적 배경 캔버스(RGB). 지형/건물/텍스처를 흉내 낸다."""
    top = rng.integers(40, 200, 3)
    bot = rng.integers(20, 160, 3)
    grad = np.linspace(0, 1, CH)[:, None, None]
    img = (top[None, None, :] * (1 - grad) + bot[None, None, :] * grad)
    img = np.repeat(img, CW, axis=1).astype(np.uint8)
    im = Image.fromarray(img)
    d = ImageDraw.Draw(im, "RGBA")
    # 먼 산/건물 실루엣
    for _ in range(rng.integers(4, 10)):
        x = rng.integers(-20, CW)
        w = rng.integers(30, 110)
        h = rng.integers(30, 120)
        c = tuple(int(v) for v in rng.integers(20, 190, 3)) + (rng.integers(120, 255),)
        if rng.random() < 0.5:
            d.rectangle([x, CH - h, x + w, CH], fill=c)
        else:
            d.polygon([(x, CH), (x + w // 2, CH - h), (x + w, CH)], fill=c)
    # 텍스처 얼룩
    for _ in range(rng.integers(60, 200)):
        x, y = rng.integers(0, CW), rng.integers(0, CH)
        r = rng.integers(2, 16)
        c = tuple(int(v) for v in rng.integers(0, 255, 3)) + (rng.integers(40, 160),)
        if rng.random() < 0.5:
            d.ellipse([x - r, y - r, x + r, y + r], fill=c)
        else:
            d.rectangle([x, y, x + r * 2, y + r], fill=c)
    # 창문/점 패턴
    for _ in range(rng.integers(0, 120)):
        x, y = rng.integers(0, CW - 4), rng.integers(0, CH - 4)
        v = int(rng.integers(120, 255))
        d.rectangle([x, y, x + 3, y + 3], fill=(v, v, int(v * 0.7), 200))
    arr = np.asarray(im).astype(np.int16)
    arr += rng.normal(0, 6, arr.shape).astype(np.int16)
    return Image.fromarray(np.clip(arr, 0, 255).astype(np.uint8))


def draw_moving(d, rng, t):
    """프레임마다 움직이는 오브젝트(적/차량 흉내). t=0,1"""
    for (x0, y0, vx, vy, r, c) in rng:
        x, y = x0 + vx * t, y0 + vy * t
        d.ellipse([x - r, y - r, x + r, y + r], fill=c)
        d.rectangle([x - r, y, x + r, y + r // 2], fill=c)


def hud_layer(rng, variant=0):
    """HUD 오버레이(RGBA)와 마스크, 카테고리 태그를 만든다.
    variant=1이면 숫자/체력바 값만 살짝 바뀐 버전(같은 레이아웃)."""
    hud = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    mask = Image.new("L", (W, H), 0)
    d = ImageDraw.Draw(hud)
    m = ImageDraw.Draw(mask)
    tags = set()
    R = np.random.default_rng(rng.integers(0, 2**31))  # 레이아웃 고정용

    def rect(box, fill, outline=None, width=1, tag=None):
        d.rectangle(box, fill=fill, outline=outline, width=width)
        m.rectangle(box, fill=255)
        if tag:
            tags.add(tag)

    def text(xy, s, size, fill, shadow=False, tag=None):
        f = _font(size)
        if shadow:
            d.text((xy[0] + 1, xy[1] + 1), s, font=f, fill=(0, 0, 0, 220))
            m.text((xy[0] + 1, xy[1] + 1), s, font=f, fill=255)
        d.text(xy, s, font=f, fill=fill)
        m.text(xy, s, font=f, fill=255)
        if tag:
            tags.add(tag)

    # 체력바 (좌상단)
    if R.random() < 0.85:
        x, y, w, h = 8, 8, int(R.integers(60, 110)), 7
        rect([x, y, x + w, y + h], (30, 30, 30, 200), (220, 220, 220, 255))
        frac = float(R.uniform(0.25, 1.0)) - (0.06 if variant else 0)
        col = (60, 220, 80, 255) if frac > 0.35 else (230, 60, 50, 255)
        rect([x + 1, y + 1, x + 1 + int((w - 2) * max(frac, 0.05)), y + h - 1], col, tag="bar")
        if R.random() < 0.6:  # 스태미나바
            rect([x, y + h + 3, x + int(w * 0.8), y + h + 7], (30, 30, 30, 180), (200, 200, 200, 255))
            rect([x + 1, y + h + 4, x + int(w * 0.8 * R.uniform(0.3, 1)), y + h + 6],
                 (240, 200, 60, 255), tag="bar")
    # 크로스헤어 (중앙)
    if R.random() < 0.7:
        cx, cy = W // 2, H // 2
        L, g = int(R.integers(6, 12)), int(R.integers(2, 5))
        col = (255, 255, 255, 255) if R.random() < 0.6 else (80, 255, 120, 255)
        for box in ([cx - L, cy, cx - g, cy + 1], [cx + g, cy, cx + L, cy + 1],
                    [cx, cy - L, cx + 1, cy - g], [cx, cy + g, cx + 1, cy + L]):
            rect(box, col, tag="crosshair")
        rect([cx, cy, cx + 1, cy + 1], col, tag="crosshair")
    # 미니맵 (우상단)
    if R.random() < 0.6:
        s = int(R.integers(34, 52))
        x, y = W - s - 8, 8
        alpha = int(R.integers(90, 170))
        rect([x, y, x + s, y + s], (20, 40, 30, alpha), (230, 230, 230, 255), 2, tag="minimap")
        if alpha < 150:
            tags.add("translucent")
        for _ in range(int(R.integers(3, 9))):
            px, py = x + R.integers(4, s - 4), y + R.integers(4, s - 4)
            rect([px, py, px + 2, py + 2], (255, 80, 80, 255), tag="minimap")
        rect([x + s // 2 - 2, y + s // 2 - 2, x + s // 2 + 2, y + s // 2 + 2],
             (255, 255, 255, 255), tag="minimap")
    # 반투명 패널 (좌하단/우하단)
    if R.random() < 0.55:
        w, h = int(R.integers(56, 100)), int(R.integers(24, 44))
        x = 8 if R.random() < 0.5 else W - w - 8
        y = H - h - 8
        alpha = int(R.integers(70, 150))
        rect([x, y, x + w, y + h], (10, 10, 20, alpha), (180, 180, 200, 160), tag="translucent")
        for i in range(int(R.integers(2, 5))):
            yy = y + 5 + i * 9
            if yy + 5 < y + h:
                rect([x + 5, yy, x + 5 + int(R.integers(20, w - 12)), yy + 4],
                     (230, 230, 230, 230), tag="translucent")
    # 자막 (하단 중앙)
    if R.random() < 0.75:
        words = ["We need to move now", "Look out behind you", "The gate is open",
                 "Hold on, almost there", "What was that sound", "Stay close to me",
                 "I found the key", "Run, do not stop"]
        s = words[int(R.integers(0, len(words)))]
        size = int(R.integers(11, 15))
        f = _font(size)
        tw = d.textlength(s, font=f)
        x, y = (W - tw) / 2, H - int(R.integers(20, 30))
        kind = R.random()
        if kind < 0.4:
            text((x, y), s, size, (255, 255, 255, 255), shadow=True, tag="shadow_subtitle")
        elif kind < 0.65:
            col = [(255, 230, 80, 255), (120, 255, 160, 255), (255, 160, 220, 255)][int(R.integers(0, 3))]
            text((x, y), s, size, col, shadow=True, tag="color_subtitle")
        elif kind < 0.85:
            pad = 4
            rect([x - pad, y - 2, x + tw + pad, y + size + 3], (0, 0, 0, 140), tag="translucent")
            text((x, y), s, size, (255, 255, 255, 255), tag="subtitle")
        else:
            text((x, y), s, size, (255, 255, 255, 255), tag="subtitle")
    # 탄약/숫자 (우하단)
    if R.random() < 0.65:
        ammo = int(R.integers(3, 99)) - (1 if variant else 0)
        text((W - 52, H - 26), f"{ammo} / 120", int(R.integers(12, 17)),
             (255, 255, 255, 255), shadow=True, tag="numbers")
    # 아이콘 열 (좌측)
    if R.random() < 0.5:
        for i in range(int(R.integers(2, 5))):
            x, y = 8, 34 + i * 18
            col = tuple(int(v) for v in R.integers(80, 255, 3)) + (255,)
            d.ellipse([x, y, x + 12, y + 12], fill=col, outline=(255, 255, 255, 255))
            m.ellipse([x, y, x + 12, y + 12], fill=255)
            tags.add("icons")
    # 나침반 띠 (상단 중앙)
    if R.random() < 0.4:
        x, w = W // 2 - 50, 100
        rect([x, 4, x + w, 13], (0, 0, 0, 110), tag="translucent")
        for i, ch in enumerate("NWNESESW"):
            if i % 2 == 0:
                text((x + 6 + i * 12, 4), ch, 9, (255, 255, 255, 255), tag="compass")
    return hud, np.asarray(mask) > 0, tags


def make_sample(rng):
    bg = make_background(rng)
    # 패닝/줌: 캔버스에서 두 크롭 위치
    dx = int(rng.integers(-14, 15))
    dy = int(rng.integers(-6, 7))
    x0 = (CW - W) // 2 - dx // 2
    y0 = (CH - H) // 2 - dy // 2
    zoom = rng.random() < 0.25
    movers = []
    for _ in range(int(rng.integers(1, 6))):
        movers.append((rng.integers(20, W - 20), rng.integers(30, H - 20),
                       rng.integers(-26, 27), rng.integers(-8, 9),
                       int(rng.integers(4, 14)),
                       tuple(int(v) for v in rng.integers(30, 240, 3)) + (255,)))
    seed = int(rng.integers(0, 2**31))
    frames = []
    mask = tags = None
    for t in (0, 1):
        if zoom:
            s = 1.0 + 0.05 * t
            cw, ch = int(W / s), int(H / s)
            cx, cy = x0 + W // 2, y0 + H // 2
            fr = bg.crop((cx - cw // 2, cy - ch // 2, cx + cw // 2, cy + ch // 2)).resize((W, H))
        else:
            fr = bg.crop((x0 + dx * t, y0 + dy * t, x0 + dx * t + W, y0 + dy * t + H))
        fr = fr.convert("RGBA")
        draw_moving(ImageDraw.Draw(fr, "RGBA"), movers, t)
        hud, m, tg = hud_layer(np.random.default_rng(seed), variant=t if rng.random() < 0.3 else 0)
        fr.alpha_composite(hud)
        frames.append(np.asarray(fr.convert("L")).astype(np.float32) / 255.0)
        mask, tags = m, tg
    a, b = frames
    x = np.stack([a, b, np.abs(a - b)]).astype(np.float32)
    return x, mask.astype(np.float32), tags


def make_dataset(n, seed):
    rng = np.random.default_rng(seed)
    xs = np.empty((n, 3, H, W), np.float16)
    ys = np.empty((n, H, W), np.uint8)
    tags = []
    for i in range(n):
        x, y, tg = make_sample(rng)
        xs[i] = x.astype(np.float16)
        ys[i] = y.astype(np.uint8)
        tags.append(tg)
    return xs, ys, tags


if __name__ == "__main__":
    import sys, time
    t0 = time.time()
    n_tr, n_te = 3000, 500
    xtr, ytr, _ = make_dataset(n_tr, 1)
    xte, yte, tags = make_dataset(n_te, 999)
    np.savez_compressed("data.npz", xtr=xtr, ytr=ytr, xte=xte, yte=yte)
    import pickle
    with open("tags.pkl", "wb") as f:
        pickle.dump(tags, f)
    print(f"train {xtr.shape} test {xte.shape} mask_frac {ytr.mean():.3f} "
          f"{time.time()-t0:.0f}s")
