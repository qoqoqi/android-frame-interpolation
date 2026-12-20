"""v4 데이터: 실제 게임 배경(모바일 위주) + 모바일 HUD 합성 오버레이.

- 음성: HUD 없음이 확실한 실제 배경 쌍(패닝/줌/정지), 마스크 0.
- 양성: 실제 배경 위에 모바일 HUD(가상 조이스틱, 우하단 스킬 버튼 클러스터,
  좌상단 아바타+HP바, 우상단 미니맵/아이콘, 파티 초상, 퀘스트 텍스트 등)
  + 기존 합성 HUD(gen_data/gen_v3) 혼합.
- HUD 있는/불확실한 스크린샷은 중앙 크롭(HUD가 몰린 가장자리 제외) 후
  양성 배경으로만 사용해 라벨 오염을 줄인다.
- 전처리 규약: 프레임은 256x144로 면적 축소(BOX)해 저장하고,
  학습/평가에서 다시 면적 축소로 128x72로 줄인다 (bilinear 직접 축소 금지).
"""
import json, os
import numpy as np
from PIL import Image, ImageDraw
import gen_data as G
import gen_v3 as V3

W, H = G.W, G.H  # 256x144
BG_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "real_bg")


def load_bg(path, center_crop=False):
    """실제 스크린샷을 작업 캔버스(384x216 RGB)로. 패닝 여유 포함."""
    im = Image.open(path).convert("RGB")
    w, h = im.size
    if center_crop:  # 가장자리 HUD 제외
        im = im.crop((int(w * 0.18), int(h * 0.15), int(w * 0.82), int(h * 0.85)))
        w, h = im.size
    # 16:9 중앙 크롭 후 384x216으로 면적 축소
    target = 16 / 9
    if w / h > target:
        nw = int(h * target); x0 = (w - nw) // 2
        im = im.crop((x0, 0, x0 + nw, h))
    else:
        nh = int(w / target); y0 = (h - nh) // 2
        im = im.crop((0, y0, w, y0 + nh))
    return im.resize((384, 216), Image.BOX)


def bg_pair(canvas, rng):
    """캔버스에서 프레임 쌍(256x144 RGBA) 생성: 패닝/줌/정지."""
    mode = rng.random()
    frames = []
    if mode < 0.18:  # 정지
        dx = dy = 0; zoom = False
    elif mode < 0.38:  # 줌
        dx = dy = 0; zoom = True
    else:  # 패닝 (캔버스 384x216, 프레임 원본 320x180 -> 256x144 축소)
        dx = int(rng.integers(-20, 21)); dy = int(rng.integers(-10, 11))
        if dx == 0 and dy == 0:
            dx = 10
        zoom = False
    for t in (0, 1):
        if zoom:
            s = 1.0 + 0.06 * t
            cw, ch = int(320 / s), int(180 / s)
            cx, cy = 192, 108
            fr = canvas.crop((cx - cw // 2, cy - ch // 2, cx + cw // 2, cy + ch // 2))
        else:
            x0 = 32 + dx * t; y0 = 18 + dy * t
            x0 = min(max(x0, 0), 384 - 320); y0 = min(max(y0, 0), 216 - 180)
            fr = canvas.crop((x0, y0, x0 + 320, y0 + 180))
        fr = fr.resize((W, H), Image.BOX).convert("RGBA")
        # 미세 밝기/노이즈 변형 (압축/노출 흔들림 흉내)
        if rng.random() < 0.5:
            arr = np.asarray(fr).astype(np.int16)
            arr[..., :3] += int(rng.integers(-6, 7))
            if rng.random() < 0.5:
                arr[..., :3] += rng.normal(0, 2.5, arr.shape[:2])[..., None].astype(np.int16)
            fr = Image.fromarray(np.clip(arr, 0, 255).astype(np.uint8), "RGBA")
        frames.append(fr)
    return frames


# ---------------- 모바일 HUD 요소 ----------------

def draw_joystick(c, rng):
    cx, cy = int(rng.integers(34, 52)), H - int(rng.integers(34, 48))
    r = int(rng.integers(16, 23))
    a = int(rng.integers(50, 110))
    c.both(lambda d, *x, **k: d.ellipse(*x, **k), [cx - r, cy - r, cx + r, cy + r],
           fill=(20, 20, 26, a), outline=(255, 255, 255, 170), width=2)
    kx = cx + int(rng.integers(-r // 2, r // 2 + 1))
    ky = cy + int(rng.integers(-r // 2, r // 2 + 1))
    kr = int(rng.integers(9, 13))
    c.both(lambda d, *x, **k: d.ellipse(*x, **k), [kx - kr, ky - kr, kx + kr, ky + kr],
           fill=(235, 235, 240, int(rng.integers(120, 210))),
           outline=(255, 255, 255, 220), width=1)


def draw_skill_cluster(c, rng):
    # 우하단 큰 공격 버튼 + 주변 스킬 버튼 호 배치
    cx, cy = W - int(rng.integers(34, 46)), H - int(rng.integers(34, 46))
    r = int(rng.integers(13, 19))
    c.both(lambda d, *x, **k: d.ellipse(*x, **k), [cx - r, cy - r, cx + r, cy + r],
           fill=V3.col(rng, 80, a=int(rng.integers(140, 230))),
           outline=(255, 255, 255, 230), width=2)
    c.text((cx - 4, cy - 6), rng.choice(["ATK", "공격", "⚔", "A"]),
           V3.font(rng, 10), (255, 255, 255, 255))
    n = int(rng.integers(3, 6))
    for i in range(n):
        ang = np.deg2rad(150 + i * (110 / max(n - 1, 1)) + rng.uniform(-8, 8))
        dist = r + int(rng.integers(16, 24))
        x = int(cx + dist * np.cos(ang)); y = int(cy - dist * np.sin(ang) * 0.9)
        sr = int(rng.integers(8, 12))
        x = min(max(x, sr + 2), W - sr - 2); y = min(max(y, sr + 2), H - sr - 2)
        c.both(lambda d, *a, **k: d.ellipse(*a, **k), [x - sr, y - sr, x + sr, y + sr],
               fill=V3.col(rng, 70, a=int(rng.integers(130, 230))),
               outline=(255, 255, 255, 210), width=1)
        if rng.random() < 0.55:  # 쿨다운 스윕
            c.both(lambda d, *a, **k: d.pieslice(*a, **k),
                   [x - sr, y - sr, x + sr, y + sr], -90,
                   -90 + float(rng.uniform(50, 320)), fill=(0, 0, 0, 140))
        if rng.random() < 0.7:
            c.text((x - 3, y - 5), str(int(rng.integers(1, 30))),
                   V3.font(rng, 8), (255, 255, 255, 255))


def draw_avatar_hp(c, rng):
    x, y = 8, 8
    r = int(rng.integers(11, 15))
    c.both(lambda d, *a, **k: d.ellipse(*a, **k), [x, y, x + 2 * r, y + 2 * r],
           fill=V3.col(rng, 60), outline=(255, 220, 120, 255), width=2)
    c.text((x + r - 6, y + 2 * r - 8), f"Lv{int(rng.integers(1, 90))}",
           V3.font(rng, 8), (255, 255, 255, 255))
    bw = int(rng.integers(64, 96))
    for i, (frac, colr) in enumerate([(rng.uniform(0.25, 1), (70, 220, 90, 235)),
                                      (rng.uniform(0.1, 1), (70, 140, 255, 235))]):
        yy = y + 2 + i * 9
        c.both(lambda d, *a, **k: d.rounded_rectangle(*a, **k),
               [x + 2 * r + 4, yy, x + 2 * r + 4 + bw, yy + 7], radius=3,
               fill=(15, 15, 20, 190), outline=(255, 255, 255, 180), width=1)
        c.both(lambda d, *a, **k: d.rounded_rectangle(*a, **k),
               [x + 2 * r + 5, yy + 1, x + 2 * r + 5 + int((bw - 2) * frac), yy + 6],
               radius=2, fill=colr)
    if rng.random() < 0.8:
        c.text((x + 2 * r + 6, y + 20), f"{int(rng.integers(1000, 99999))}",
               V3.font(rng, 9), (255, 255, 255, 255))


def draw_minimap_icons(c, rng):
    # 우상단 미니맵(원형/사각) + 아이콘 열
    r = int(rng.integers(17, 26))
    cx, cy = W - r - 8, r + 8
    if rng.random() < 0.6:
        c.both(lambda d, *a, **k: d.ellipse(*a, **k), [cx - r, cy - r, cx + r, cy + r],
               fill=(18, 30, 26, int(rng.integers(110, 190))),
               outline=(240, 240, 240, 230), width=2)
    else:
        c.both(lambda d, *a, **k: d.rounded_rectangle(*a, **k),
               [cx - r, cy - r, cx + r, cy + r], radius=5,
               fill=(18, 30, 26, int(rng.integers(110, 190))),
               outline=(240, 240, 240, 230), width=2)
    for _ in range(int(rng.integers(2, 7))):
        px = cx + int(rng.integers(-r + 5, r - 5)); py = cy + int(rng.integers(-r + 5, r - 5))
        c.both(lambda d, *a, **k: d.ellipse(*a, **k), [px, py, px + 3, py + 3],
               fill=V3.col(rng, 130))
    c.both(lambda d, *a, **k: d.polygon(*a, **k),
           [(cx, cy - 5), (cx + 4, cy + 4), (cx - 4, cy + 4)], fill=(255, 255, 255, 255))
    # 아이콘 열 (미니맵 아래/옆)
    n = int(rng.integers(2, 5))
    for i in range(n):
        x = W - 22 - i * 20; y = 2 * r + 18
        if x < W // 2:
            break
        c.both(lambda d, *a, **k: d.rounded_rectangle(*a, **k), [x, y, x + 16, y + 16],
               radius=4, fill=(15, 18, 28, int(rng.integers(120, 200))),
               outline=(255, 255, 255, 190), width=1)
        c.text((x + 4, y + 3), rng.choice(["!", "?", "M", "≡", "✉", "⚙"]),
               V3.font(rng, 9), (255, 255, 255, 255))


def draw_party(c, rng):
    # 좌측 세로 파티 초상 + 체력바
    n = int(rng.integers(2, 5))
    x, y0 = 8, int(rng.integers(44, 60))
    for i in range(n):
        y = y0 + i * 22
        if y + 18 > H - 6:
            break
        c.both(lambda d, *a, **k: d.rounded_rectangle(*a, **k), [x, y, x + 18, y + 18],
               radius=4, fill=V3.col(rng, 60, a=220),
               outline=(255, 255, 255, 210), width=1)
        frac = rng.uniform(0.15, 1)
        c.both(lambda d, *a, **k: d.rectangle(*a, **k), [x + 20, y + 12, x + 46, y + 16],
               fill=(15, 15, 20, 190))
        c.both(lambda d, *a, **k: d.rectangle(*a, **k),
               [x + 20, y + 12, x + 20 + int(26 * frac), y + 16], fill=(80, 220, 100, 235))


def draw_quest_chat(c, rng):
    if rng.random() < 0.75:  # 상단 중앙 퀘스트/목표 텍스트
        s = rng.choice(V3.WORDS)
        f = V3.font(rng, int(rng.integers(9, 14)))
        tw = c.d.textlength(s, font=f)
        x = (W - tw) / 2; y = int(rng.integers(6, 18))
        if rng.random() < 0.6:
            c.both(lambda d, *a, **k: d.rounded_rectangle(*a, **k),
                   [x - 6, y - 3, x + tw + 6, y + f.size + 4], radius=4,
                   fill=(0, 0, 0, int(rng.integers(80, 160))))
        c.text((x, y), s, f, (255, 240, 190, 255))
    if rng.random() < 0.6:  # 하단 중앙 자막/채팅
        s = rng.choice(["[채팅] ㄱㄱ", "Quest updated", "지역 이동 중...",
                        "파티 모집 중", "Checkpoint reached"])
        f = V3.font(rng, int(rng.integers(9, 13)))
        tw = c.d.textlength(s, font=f)
        x = (W - tw) / 2; y = H - int(rng.integers(16, 26))
        c.both(lambda d, *a, **k: d.rounded_rectangle(*a, **k),
               [x - 5, y - 2, x + tw + 5, y + f.size + 3], radius=3,
               fill=(0, 0, 0, int(rng.integers(90, 170))))
        c.text((x, y), s, f, (255, 255, 255, 255))


# ---------------- 자막 ----------------

SUB_LINES = [
    "여기가... 우리가 찾던 곳이야.", "조심해, 앞에 적이 있어!",
    "이 문은 열쇠가 있어야 열 수 있어.", "드디어 도착했군. 오래 기다렸다.",
    "그 힘은 아직 네가 감당할 수 없어.", "마을 사람들은 모두 대피했어.",
    "다음 목적지는 북쪽 탑이다.", "정말로 그걸 믿는 거야?",
    "We need to move, now!", "This place... it feels familiar.",
    "Stay behind me. I will handle this.", "The gate is opening!",
    "오랜만이야. 잘 지냈어?", "시간이 없어. 서둘러야 해.",
    "이건 함정이야, 물러서!", "약속했잖아. 반드시 돌아오겠다고.",
]
SUB_NAMES = ["여행자", "페이몬", "단장", "???", "노인", "기사", "Astra", "Kai", "미라", "교관"]


def draw_subtitle(c, rng, variant=0):
    """자막 스타일: bottom_bar / dialogue(이름표+대사창) / shadow / bg_box / top.
    variant가 다르면 다른 대사 (자막 교체 케이스용). 레이아웃/스타일은 rng 고정."""
    style = rng.choice(["bottom_bar", "dialogue", "shadow", "bg_box", "top"],
                       p=[0.25, 0.3, 0.2, 0.15, 0.1])
    line_rng = np.random.default_rng(int(rng.integers(0, 2**31)) + variant * 7919)
    line = SUB_LINES[int(line_rng.integers(0, len(SUB_LINES)))]
    fsize = int(rng.integers(10, 15))
    f = V3.font(rng, fsize)
    # 한글 폰트 우선 시도
    for p in ("/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
              "/usr/share/fonts/opentype/noto/NotoSerifCJK-Regular.ttc"):
        try:
            from PIL import ImageFont
            f = ImageFont.truetype(p, fsize)
            break
        except Exception:
            pass
    tw = c.d.textlength(line, font=f)
    if style == "bottom_bar":
        bh = int(rng.integers(20, 30))
        c.both(lambda d, *a, **k: d.rectangle(*a, **k), [0, H - bh, W, H],
               fill=(0, 0, 0, int(rng.integers(140, 210))))
        c.text(((W - tw) / 2, H - bh + (bh - fsize) / 2 - 1), line, f,
               (255, 255, 255, 255), shadow=False)
    elif style == "dialogue":
        bh = int(rng.integers(34, 48)); mx = int(rng.integers(10, 26))
        y0 = H - bh - int(rng.integers(4, 10))
        c.both(lambda d, *a, **k: d.rounded_rectangle(*a, **k),
               [mx, y0, W - mx, y0 + bh], radius=6,
               fill=(12, 14, 24, int(rng.integers(170, 225))),
               outline=(220, 225, 240, 200), width=1)
        name = SUB_NAMES[int(rng.integers(0, len(SUB_NAMES)))]
        nf = V3.font(rng, int(rng.integers(9, 12)))
        nw = c.d.textlength(name, font=nf)
        c.both(lambda d, *a, **k: d.rounded_rectangle(*a, **k),
               [mx + 8, y0 - 7, mx + 8 + nw + 12, y0 + 8], radius=4,
               fill=V3.col(rng, 70, a=240))
        c.text((mx + 14, y0 - 5), name, nf, (255, 255, 255, 255), shadow=False)
        c.text((mx + 12, y0 + 12), line, f, (255, 255, 255, 255), shadow=False)
        if rng.random() < 0.5:  # 두 번째 줄 / 진행 표시
            c.text((W - mx - 18, y0 + bh - 14), "▼", V3.font(rng, 9),
                   (255, 230, 150, 255), shadow=False)
    elif style == "shadow":
        y = H - int(rng.integers(24, 40))
        c.text(((W - tw) / 2, y), line, f,
               (255, 255, 255, 255) if rng.random() < 0.7 else (255, 240, 180, 255), shadow=True)
    elif style == "bg_box":
        y = H - int(rng.integers(26, 42)); x = (W - tw) / 2
        c.both(lambda d, *a, **k: d.rounded_rectangle(*a, **k),
               [x - 7, y - 3, x + tw + 7, y + fsize + 5], radius=4,
               fill=(0, 0, 0, int(rng.integers(110, 190))))
        c.text((x, y), line, f, (255, 255, 255, 255), shadow=False)
    else:  # top
        y = int(rng.integers(8, 20)); x = (W - tw) / 2
        c.both(lambda d, *a, **k: d.rectangle(*a, **k),
               [0, y - 4, W, y + fsize + 6], fill=(0, 0, 0, int(rng.integers(120, 190))))
        c.text((x, y), line, f, (255, 255, 255, 255), shadow=False)


def subtitle_layer(seed, variant=0):
    c = V3.Canvas()
    draw_subtitle(c, np.random.default_rng(seed), variant=variant)
    return c.hud, np.asarray(c.mask) > 0


MOBILE_DRAWERS = [draw_joystick, draw_skill_cluster, draw_avatar_hp,
                  draw_minimap_icons, draw_party, draw_quest_chat]


def mobile_hud(rng):
    """모바일 HUD 레이어+마스크. 레이아웃은 rng 시드로 고정 가능."""
    c = V3.Canvas()
    # 조이스틱+스킬 클러스터는 모바일 HUD의 핵심이라 높은 확률로 포함
    if rng.random() < 0.8:
        draw_joystick(c, rng)
    if rng.random() < 0.8:
        draw_skill_cluster(c, rng)
    for fn in (draw_avatar_hp, draw_minimap_icons, draw_party, draw_quest_chat):
        if rng.random() < 0.45:
            fn(c, rng)
    if rng.random() < 0.25:
        draw_subtitle(c, rng)
    return c.hud, np.asarray(c.mask) > 0


def make_sample(canvas, rng, kind):
    """kind: 'neg' | 'pos_mobile' | 'pos_mixed' -> x(3,144,256) f32, y bool"""
    frames = bg_pair(canvas, rng)
    seed = int(rng.integers(0, 2**31))
    sub_swap = kind == "pos_subtitle" or (kind != "neg" and rng.random() < 0.25)
    out, masks = [], []
    for t, fr in enumerate(frames):
        mask = np.zeros((H, W), bool)
        if kind != "neg":
            if sub_swap:
                # 자막 교체: 같은 스타일/위치, 대사만 변경. 마스크는 합집합
                shud, sm = subtitle_layer(seed + 555, variant=t)
                fr.alpha_composite(shud); mask |= sm
            # 프레임 간 HUD 동일 레이아웃 (값 변화는 variant로 일부)
            hud, m = mobile_hud(np.random.default_rng(seed))
            fr.alpha_composite(hud); mask |= m
            if kind == "pos_mixed":
                if seed % 2 == 0:
                    hud2, m2, _ = G.hud_layer(np.random.default_rng(seed + 7),
                                              variant=t if rng.random() < 0.3 else 0)
                    fr.alpha_composite(hud2); mask |= m2
                else:
                    c = V3.Canvas(); R = np.random.default_rng(seed + 99)
                    for fn in V3.HUD_DRAWERS.values():
                        if R.random() < 0.35:
                            fn(c, R)
                    fr.alpha_composite(c.hud); mask |= np.asarray(c.mask) > 0
        out.append(np.asarray(fr.convert("L")).astype(np.float32) / 255.0)
        masks.append(mask)
    a, b = out
    x = np.stack([a, b, np.abs(a - b)]).astype(np.float32)
    return x, (masks[0] | masks[1])


def load_meta():
    meta = json.load(open(os.path.join(BG_DIR, "sources.json")))
    labels_path = os.path.join(BG_DIR, "labels.json")
    labels = json.load(open(labels_path)) if os.path.exists(labels_path) else {}
    for m in meta:
        m["label"] = labels.get(m["file"], "unknown")
    return meta
