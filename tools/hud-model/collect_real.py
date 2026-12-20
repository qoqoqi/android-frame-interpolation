"""실제 게임 스크린샷 수집 (image-search CLI 경유).

장르별 쿼리로 'HUD 없음/photo mode/clean' 위주 검색, media_url 다운로드,
해상도/종횡비 필터, 해시 중복 제거. 출처는 real_bg/sources.json에 기록.
"""
import hashlib, json, os, subprocess, sys
import urllib.request
from PIL import Image
import io

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "real_bg")
os.makedirs(OUT, exist_ok=True)

QUERIES = [
    # 모바일 우선 (앱 대상 기기 = 안드로이드 핸드헬드)
    ("mobile_rpg", "Genshin Impact screenshot scenery landscape no HUD"),
    ("mobile_rpg", "Genshin Impact photo mode screenshot"),
    ("mobile_rpg", "Honkai Star Rail screenshot scenery"),
    ("mobile_rpg", "Zenless Zone Zero screenshot city street"),
    ("mobile_rpg", "Wuthering Waves screenshot landscape scenery"),
    ("mobile_rpg", "Tower of Fantasy screenshot scenery"),
    ("mobile_rpg", "Blue Archive screenshot background scenery"),
    ("mobile_rpg", "Arknights Endfield screenshot landscape"),
    ("mobile_fps", "PUBG Mobile gameplay screenshot scenery no HUD"),
    ("mobile_fps", "Call of Duty Mobile gameplay screenshot map"),
    ("mobile_fps", "Delta Force Mobile screenshot gameplay"),
    ("mobile_fps", "Arena Breakout screenshot gameplay"),
    ("mobile_action", "Punishing Gray Raven screenshot gameplay"),
    ("mobile_action", "Aether Gazer screenshot gameplay"),
    ("mobile_action", "Solo Leveling Arise screenshot gameplay"),
    ("mobile_racing", "Asphalt Legends Unite screenshot car race"),
    ("mobile_racing", "Racing Master mobile screenshot car"),
    ("mobile_racing", "Need for Speed Mobile screenshot car city"),
    ("mobile_moba", "Honor of Kings gameplay screenshot map"),
    ("mobile_moba", "League of Legends Wild Rift screenshot gameplay"),
    ("mobile_moba", "Mobile Legends gameplay screenshot"),
    ("mobile_sports", "eFootball mobile gameplay screenshot stadium"),
    ("mobile_sports", "FC Mobile gameplay screenshot"),
    ("mobile_sim", "Genshin Impact city screenshot street buildings"),
    ("mobile_sim", "Zenless Zone Zero New Eridu street screenshot"),
    # 모바일 HUD 있는 장면 (양성 배경 후보/대조)
    ("mobile_hud", "Genshin Impact gameplay HUD skill buttons screenshot"),
    ("mobile_hud", "PUBG Mobile gameplay HUD joystick buttons screenshot"),
    ("mobile_hud", "Call of Duty Mobile gameplay HUD buttons screenshot"),
    ("mobile_hud", "Zenless Zone Zero gameplay HUD screenshot"),
    ("mobile_hud", "Wuthering Waves gameplay HUD screenshot"),
    # PC/콘솔 보조 소량
    ("pc_aux", "Battlefield 1 gameplay screenshot no HUD"),
    ("pc_aux", "GTA V gameplay screenshot no HUD clean screen"),
    ("pc_aux", "Forza Horizon 5 screenshot car landscape no HUD"),
]

def search(q, n=30):
    r = subprocess.run(["/opt/hatch/bin/image-search", "--max-results", str(n), q],
                       capture_output=True, text=True, timeout=120)
    if r.returncode != 0:
        print("search fail", q, r.stderr[:200], flush=True)
        return []
    try:
        return json.loads(r.stdout).get("results", [])
    except Exception as e:
        print("parse fail", q, e, flush=True)
        return []

def download(url):
    req = urllib.request.Request(url, headers={"User-Agent": "Mozilla/5.0"})
    with urllib.request.urlopen(req, timeout=12) as resp:
        return resp.read()

def main():
    meta_path = os.path.join(OUT, os.environ.get("SOURCES", "sources.json"))
    meta = json.load(open(meta_path)) if os.path.exists(meta_path) else []
    seen_hash = {m["sha1"] for m in meta}
    seen_url = {m["media_url"] for m in meta}
    base_path = os.path.join(OUT, "sources.json")
    if meta_path != base_path and os.path.exists(base_path):
        for m in json.load(open(base_path)):
            seen_hash.add(m["sha1"]); seen_url.add(m["media_url"])
    idx = len(meta)
    for genre, q in QUERIES:
        results = search(q, 18)
        got = 0
        for res in results:
            url = res.get("media_url") or ""
            if not url or url in seen_url:
                continue
            seen_url.add(url)
            try:
                data = download(url)
                if len(data) < 20000 or len(data) > 15_000_000:
                    continue
                im = Image.open(io.BytesIO(data))
                im.load()
                w, h = im.size
                if w < 640 or h < 320:
                    continue
                ar = w / h
                if ar < 1.3 or ar > 2.1:
                    continue
                sha = hashlib.sha1(data).hexdigest()
                if sha in seen_hash:
                    continue
                seen_hash.add(sha)
                ext = "png" if im.format == "PNG" else "jpg"
                fn = f"{os.environ.get('PREFIX','')}{genre}_{idx:04d}.{ext}"
                # 원본 그대로 저장 (재압축 없음)
                with open(os.path.join(OUT, fn), "wb") as f:
                    f.write(data)
                meta.append({"file": fn, "genre": genre, "query": q,
                             "media_url": url, "page_url": res.get("page_url", ""),
                             "title": res.get("title", ""),
                             "description": (res.get("description") or "")[:500],
                             "w": w, "h": h, "sha1": sha})
                idx += 1; got += 1
            except Exception:
                continue
        json.dump(meta, open(meta_path, "w"), indent=1, ensure_ascii=False)
        print(f"{genre} | {q} -> +{got} (total {len(meta)})", flush=True)
    print("TOTAL", len(meta))

if __name__ == "__main__":
    main()
