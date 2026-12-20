"""어려운 합성 테스트셋 생성기.

기존 gen_data의 배경/HUD를 재사용하되, 실게임에서 모델이 무너질 조건을 카테고리별로 만든다.
카테고리: static_bg, jitter, noise, fade, subtitle_swap, hud_anim,
similar_color, translucent_static, world_signs, no_hud
"""
import json
import numpy as np
from PIL import Image, ImageDraw
import gen_data as G

W, H, CW, CH = G.W, G.H, G.CW, G.CH
CATS = ["static_bg", "jitter", "noise", "fade", "subtitle_swap", "hud_anim",
        "similar_color", "translucent_static", "world_signs", "no_hud"]


def scale_alpha(hud, s):
    a = np.asarray(hud).astype(np.float32)
    a[..., 3] *= s
    return Image.fromarray(np.clip(a, 0, 255).astype(np.uint8), "RGBA")


def erase_region(hud, box):
    a = np.asarray(hud).copy()
    x0, y0, x1, y1 = box
    a[y0:y1, x0:x1, 3] = 0
    return Image.fromarray(a, "RGBA")


def draw_subtitle(hud, rng, text):
    d = ImageDraw.Draw(hud)
    size = int(rng.integers(11, 15))
    f = G._font(size)
    tw = d.textlength(text, font=f)
    x, y = (W - tw) / 2, H - 26
    d.text((x + 1, y + 1), text, font=f, fill=(0, 0, 0, 220))
    d.text((x, y), text, font=f, fill=(255, 255, 255, 255))
    return hud


def add_noise(luma, rng):
    """독립 가우시안 노이즈 + 양자화 + 8x8 블록 아티팩트 근사."""
    x = luma + rng.normal(0, rng.uniform(0.02, 0.05), luma.shape).astype(np.float32)
    step = rng.uniform(0.03, 0.07)
    x = np.round(x / step) * step
    # 블록 경계 아티팩트: 8x8 블록 평균 쪽으로 부분 수렴
    hb, wb = H // 8, W // 8
    blk = x.reshape(hb, 8, wb, 8).mean(axis=(1, 3), keepdims=True)
    x = x.reshape(hb, 8, wb, 8)
    x = x * 0.75 + blk * 0.25
    return np.clip(x.reshape(H, W), 0, 1)


def make_hard(rng, cat):
    bg = G.make_background(rng)
    seed = int(rng.integers(0, 2**31))
    # 기본 움직임 (카테고리별 조정)
    if cat in ("static_bg", "translucent_static"):
        dx = dy = 0
        movers = []
    elif cat == "jitter":
        dx = int(rng.choice([-1, 1])); dy = int(rng.choice([-1, 0, 1]))
        movers = [(rng.integers(20, W-20), rng.integers(30, H-20),
                   rng.integers(-4, 5), rng.integers(-2, 3), int(rng.integers(4, 12)),
                   tuple(int(v) for v in rng.integers(30, 240, 3)) + (255,))
                  for _ in range(int(rng.integers(0, 3)))]
    else:
        dx = int(rng.integers(-14, 15)); dy = int(rng.integers(-6, 7))
        movers = [(rng.integers(20, W-20), rng.integers(30, H-20),
                   rng.integers(-26, 27), rng.integers(-8, 9), int(rng.integers(4, 14)),
                   tuple(int(v) for v in rng.integers(30, 240, 3)) + (255,))
                  for _ in range(int(rng.integers(1, 6)))]
    x0 = (CW - W) // 2 - dx // 2
    y0 = (CH - H) // 2 - dy // 2

    # world_signs: 배경 캔버스에 간판/텍스트풍 정적 요소 (배경과 함께 움직임)
    if cat == "world_signs":
        d = ImageDraw.Draw(bg, "RGBA")
        for _ in range(int(rng.integers(3, 7))):
            x, y = rng.integers(10, CW - 90), rng.integers(10, CH - 50)
            w, h = int(rng.integers(40, 90)), int(rng.integers(16, 36))
            d.rectangle([x, y, x + w, y + h], fill=(20, 20, 30, 220),
                        outline=(240, 240, 240, 255), width=2)
            f = G._font(int(rng.integers(10, 15)))
            d.text((x + 5, y + 4), rng.choice(["SHOP", "EXIT", "BAR", "HOTEL", "QUEST", "SAVE"]),
                   font=f, fill=(255, 240, 180, 255))
            for i in range(3):
                d.rectangle([x + 5, y + h - 12 + i * 0, x + w - 10, y + h - 8],
                            fill=(230, 230, 230, 200))

    frames, masks = [], []
    for t in (0, 1):
        fr = bg.crop((x0 + dx * t, y0 + dy * t, x0 + dx * t + W, y0 + dy * t + H)).convert("RGBA")
        G.draw_moving(ImageDraw.Draw(fr, "RGBA"), movers, t)
        if cat == "no_hud":
            hud = Image.new("RGBA", (W, H), (0, 0, 0, 0))
            mask = np.zeros((H, W), bool)
        elif cat == "subtitle_swap":
            hud, mask, _ = G.hud_layer(np.random.default_rng(seed), variant=0)
            hud = erase_region(hud, (30, H - 36, W - 30, H))
            txt = ["We need to move now", "Look out behind you"][t] if rng.random() < 0.5 \
                else ["The gate is open", "Hold on, almost there"][t]
            hud = draw_subtitle(hud, np.random.default_rng(seed + 7), txt)
            mask = np.asarray(hud)[..., 3] > 8
        elif cat == "hud_anim":
            # variant를 강하게: 체력/숫자 변화 + 전체 알파 펄스
            hud, mask, _ = G.hud_layer(np.random.default_rng(seed), variant=t)
            if t == 1:
                hud = scale_alpha(hud, float(rng.uniform(0.75, 1.0)))
        elif cat == "fade":
            hud, mask, _ = G.hud_layer(np.random.default_rng(seed), variant=0)
            s = float(rng.uniform(0.25, 0.45)) if t == 0 else float(rng.uniform(0.6, 0.9))
            if rng.random() < 0.5:
                s = 1.05 - s  # 페이드 아웃 방향도
            hud = scale_alpha(hud, s)
        elif cat == "similar_color":
            hud, mask, _ = G.hud_layer(np.random.default_rng(seed), variant=0)
            hud = scale_alpha(hud, float(rng.uniform(0.3, 0.5)))  # 저대비
        elif cat == "translucent_static":
            hud, mask, _ = G.hud_layer(np.random.default_rng(seed), variant=0)
            hud = scale_alpha(hud, 0.7)
        else:
            hud, mask, _ = G.hud_layer(np.random.default_rng(seed),
                                       variant=t if rng.random() < 0.3 else 0)
        fr.alpha_composite(hud)
        luma = np.asarray(fr.convert("L")).astype(np.float32) / 255.0
        if cat == "noise":
            luma = add_noise(luma, rng)
        frames.append(luma)
        masks.append(mask)
    mask = masks[0] | masks[1]
    a, b = frames
    x = np.stack([a, b, np.abs(a - b)]).astype(np.float32)
    return x, mask.astype(np.float32)


def make_hard_dataset(n_per_cat, seed):
    rng = np.random.default_rng(seed)
    xs, ys, cats = [], [], []
    for cat in CATS:
        for _ in range(n_per_cat):
            x, y = make_hard(rng, cat)
            xs.append(x.astype(np.float16)); ys.append(y.astype(np.uint8)); cats.append(cat)
    return np.stack(xs), np.stack(ys), cats


if __name__ == "__main__":
    import sys, time
    t0 = time.time()
    xte, yte, cats = make_hard_dataset(100, 4242)
    np.savez_compressed("data_hard_test.npz", x=xte, y=yte)
    json.dump(cats, open("cats_hard_test.json", "w"))
    print("hard test", xte.shape, "mask_frac", float(yte.mean()), f"{time.time()-t0:.0f}s")
    xtr, ytr, cats_tr = make_hard_dataset(200, 777)
    np.savez_compressed("data_hard_train.npz", x=xtr, y=ytr)
    json.dump(cats_tr, open("cats_hard_train.json", "w"))
    print("hard train", xtr.shape, "mask_frac", float(ytr.mean()), f"{time.time()-t0:.0f}s")
