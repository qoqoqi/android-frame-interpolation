import os, sys, json
shard = int(sys.argv[1]); nshard = int(sys.argv[2])
os.environ["PREFIX"] = f"s{shard}_"
import collect_real as C
done = set()
try:
    done = {m["query"] for m in json.load(open(os.path.join(C.OUT, "sources.json")))}
except Exception:
    pass
extra = [
    ("mobile_subtitle", "Genshin Impact cutscene dialogue subtitle screenshot"),
    ("mobile_subtitle", "Honkai Star Rail dialogue cutscene screenshot subtitle"),
    ("mobile_subtitle", "Zenless Zone Zero dialogue scene screenshot"),
    ("mobile_subtitle", "Wuthering Waves cutscene dialogue screenshot"),
    ("mobile_subtitle", "Blue Archive story dialogue screenshot"),
    ("mobile_subtitle", "mobile game visual novel dialogue box screenshot"),
    ("mobile_subtitle", "Arknights story dialogue screenshot"),
    ("mobile_subtitle", "Fate Grand Order story dialogue screenshot"),
]
queries = [q for q in C.QUERIES if q[1] not in done] + extra
C.QUERIES = queries[shard::nshard]
# 샤드별 sources 파일 분리 (병합은 나중에)
orig_main = C.main
print("shard", shard, "queries", len(C.QUERIES), flush=True)
orig_main()
