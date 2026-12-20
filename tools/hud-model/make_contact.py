"""real_bg 컨택트시트 생성: 5x5 격자, 파일명 라벨. HUD 유무 수동 분류용."""
import json, os
from PIL import Image, ImageDraw

BG = os.path.join(os.path.dirname(os.path.abspath(__file__)), "real_bg")
meta = json.load(open(os.path.join(BG, "sources.json")))
meta.sort(key=lambda m: (m["genre"], m["file"]))
os.makedirs(os.path.join(BG, "contact"), exist_ok=True)
CELL_W, CELL_H, COLS, ROWS = 320, 200, 5, 5
sheets = []
for s in range(0, len(meta), COLS * ROWS):
    chunk = meta[s:s + COLS * ROWS]
    sheet = Image.new("RGB", (COLS * CELL_W, ROWS * CELL_H), (30, 30, 30))
    d = ImageDraw.Draw(sheet)
    for i, m in enumerate(chunk):
        x, y = (i % COLS) * CELL_W, (i // COLS) * CELL_H
        try:
            im = Image.open(os.path.join(BG, m["file"])).convert("RGB")
            im.thumbnail((CELL_W - 4, CELL_H - 22))
            sheet.paste(im, (x + 2, y + 2))
        except Exception:
            pass
        d.rectangle([x, y + CELL_H - 20, x + CELL_W, y + CELL_H], fill=(0, 0, 0))
        d.text((x + 4, y + CELL_H - 16), f"{s+i} {m['file']}", fill=(255, 255, 0))
    fn = os.path.join(BG, "contact", f"sheet_{s//(COLS*ROWS):02d}.jpg")
    sheet.save(fn, quality=82)
    sheets.append(fn)
    print(fn, len(chunk))
json.dump([m["file"] for m in meta], open(os.path.join(BG, "contact", "order.json"), "w"))
print("total", len(meta), "sheets", len(sheets))
