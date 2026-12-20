"""v4 파인튜닝: 실제 배경(모바일 위주) 음성/양성 + 합성 혼합, hudnet_v3에서 시작.

전처리: 256x144 -> 128x72 면적 축소(avg_pool). bilinear 직접 축소 금지 규약 준수.
체크포인트 선택: 홀드아웃 실제 음성 FP@0.7, 실제 양성 IoU, 어려운 셋 부분 IoU 종합.
"""
import hashlib, json, os, time
import numpy as np
import torch
import torch.nn as nn
import torch.nn.functional as F
from model import HudNet
from train import dice_loss
import gen_v4

torch.set_num_threads(4)
EPOCHS, BS = 5, 16
RNG_SEED = 20261220


def down_area(x, y):
    """256x144 -> 128x72 면적 축소. x: (N,3,144,256), y: (N,144,256)"""
    X = F.avg_pool2d(torch.from_numpy(np.asarray(x, dtype=np.float32)), 2)
    Y = F.max_pool2d(torch.from_numpy(np.asarray(y, dtype=np.float32))[:, None], 2)
    return X, Y[:, 0].numpy().astype(bool)


def is_holdout(fname):
    return int(hashlib.sha1(fname.encode()).hexdigest()[:8], 16) % 5 == 0


def build_real():
    """실제 배경 학습/홀드아웃 데이터 생성 (캐시)."""
    if os.path.exists("data_v4_real.npz") and os.path.exists("data_v4_holdout.npz"):
        return
    meta = gen_v4.load_meta()
    clean = [m for m in meta if m["label"] == "clean"]
    other = [m for m in meta if m["label"] in ("hud", "unknown")]
    print(f"meta {len(meta)} clean {len(clean)} hud/unknown {len(other)}", flush=True)
    canvases = {}
    def canvas(m, center=False):
        key = (m["file"], center)
        if key not in canvases:
            canvases[key] = gen_v4.load_bg(os.path.join(gen_v4.BG_DIR, m["file"]),
                                           center_crop=center)
        return canvases[key]
    rng = np.random.default_rng(RNG_SEED)
    clean_tr = [m for m in clean if not is_holdout(m["file"])]
    clean_ho = [m for m in clean if is_holdout(m["file"])]
    print(f"clean train {len(clean_tr)} holdout {len(clean_ho)}", flush=True)

    def gen(pool, n, kind, center=False):
        xs, ys = [], []
        for i in range(n):
            m = pool[int(rng.integers(0, len(pool)))]
            x, y = gen_v4.make_sample(canvas(m, center), rng, kind)
            xs.append(x.astype(np.float16)); ys.append(y.astype(np.uint8))
        return np.stack(xs), np.stack(ys)

    parts, cats = [], []
    # 음성: clean만
    x, y = gen(clean_tr, 1600, "neg"); parts.append((x, y)); cats += ["real_neg"] * len(x)
    # 양성 모바일: clean 위주 + hud/unknown 중앙 크롭 일부
    x, y = gen(clean_tr, 1000, "pos_mobile"); parts.append((x, y)); cats += ["real_pos_mobile"] * len(x)
    if other:
        x, y = gen(other, 300, "pos_mobile", center=True); parts.append((x, y)); cats += ["real_pos_center"] * len(x)
    x, y = gen(clean_tr, 600, "pos_mixed"); parts.append((x, y)); cats += ["real_pos_mixed"] * len(x)
    x, y = gen(clean_tr, 500, "pos_subtitle"); parts.append((x, y)); cats += ["real_pos_subtitle"] * len(x)
    X = np.concatenate([p[0] for p in parts]); Y = np.concatenate([p[1] for p in parts])
    np.savez_compressed("data_v4_real.npz", x=X, y=Y)
    json.dump(cats, open("cats_v4_real.json", "w"))
    print("real train", X.shape, "mask_frac", float(Y.mean()), flush=True)

    # 홀드아웃: 음성 400 + 양성 400 (clean_ho만, 학습에 안 쓴 이미지)
    xn, yn = gen(clean_ho, 400, "neg")
    xp, yp = gen(clean_ho, 250, "pos_mobile")
    xs2, ys2 = gen(clean_ho, 200, "pos_subtitle")
    np.savez_compressed("data_v4_holdout.npz",
                        x=np.concatenate([xn, xp, xs2]),
                        y=np.concatenate([yn, yp, ys2]))
    json.dump(["holdout_neg"] * 400 + ["holdout_pos"] * 250 +
              ["holdout_subtitle"] * 200,
              open("cats_v4_holdout.json", "w"))
    # 홀드아웃 장르 기록 (음성 FP 장르별 분석용은 별도 평가에서 재생성 대신 파일 목록 저장)
    json.dump([m["file"] for m in clean_ho], open("holdout_files.json", "w"))
    print("holdout", xn.shape, xp.shape, flush=True)


def down_into(x, y, X, Y, off):
    """청크 단위 면적 축소해 미리 할당된 텐서에 채움 (메모리 피크 방지)."""
    for i in range(0, len(x), 200):
        xc, yc = down_area(x[i:i+200], y[i:i+200])
        X[off+i:off+i+len(xc)] = xc
        Y[off+i:off+i+len(yc), 0] = torch.from_numpy(yc.astype(np.float32))


def load_mix():
    build_real()
    rng = np.random.default_rng(7)
    sources = []
    dr = np.load("data_v4_real.npz")
    sources.append((dr["x"], dr["y"]))
    total = len(dr["x"])
    for fn, n in [("data_easy.npz", 800), ("data_hard_train.npz", 1200),
                  ("data_v3_train.npz", 1200)]:
        d = np.load(fn)
        xk = "xtr" if "xtr" in d else "x"; yk = "ytr" if "ytr" in d else "y"
        idx = np.sort(rng.choice(len(d[xk]), size=min(n, len(d[xk])), replace=False))
        sources.append((d[xk][idx], d[yk][idx]))
        total += len(idx)
        print(fn, len(idx), flush=True)
    X = torch.empty(total, 3, 72, 128)
    Y = torch.empty(total, 1, 72, 128)
    off = 0
    for x, y in sources:
        down_into(x, y, X, Y, off)
        off += len(x)
    del sources
    return X, Y


def quick_eval(net):
    """홀드아웃 FP/IoU + 어려운 셋 부분 IoU (임계값 0.7)."""
    net.eval(); out = {}
    d = np.load("data_v4_holdout.npz"); cats = json.load(open("cats_v4_holdout.json"))
    X = torch.empty(len(d["x"]), 3, 72, 128); Yt = torch.empty(len(d["x"]), 1, 72, 128)
    down_into(d["x"], d["y"], X, Yt, 0); Y = Yt[:, 0].numpy() > 0.5
    with torch.no_grad():
        prob = np.concatenate([torch.sigmoid(net(X[i:i+32]))[:, 0].numpy()
                               for i in range(0, len(X), 32)])
    pred = prob > 0.7
    neg = [i for i, c in enumerate(cats) if c == "holdout_neg"]
    pos = [i for i, c in enumerate(cats) if c in ("holdout_pos", "holdout_subtitle")]
    out["holdout_neg_fp"] = float(pred[neg].mean())
    tp = (pred[pos] & Y[pos]).sum(); fp = (pred[pos] & ~Y[pos]).sum(); fn = (~pred[pos] & Y[pos]).sum()
    out["holdout_pos_iou"] = float(tp / max(tp + fp + fn, 1))
    d = np.load("data_hard_test.npz")
    X = torch.empty(500, 3, 72, 128); Yt = torch.empty(500, 1, 72, 128)
    down_into(d["x"][:500], d["y"][:500], X, Yt, 0); Y = Yt[:, 0].numpy() > 0.5
    with torch.no_grad():
        prob = np.concatenate([torch.sigmoid(net(X[i:i+32]))[:, 0].numpy()
                               for i in range(0, len(X), 32)])
    pred = prob > 0.7
    tp = (pred & Y).sum(); fp = (pred & ~Y).sum(); fn = (~pred & Y).sum()
    out["hard500_iou"] = float(tp / max(tp + fp + fn, 1))
    out["score"] = out["holdout_pos_iou"] + out["hard500_iou"] - 2 * out["holdout_neg_fp"]
    return out


def main():
    X, Y = load_mix()
    print("train mix v4", X.shape, "mask_frac", float(Y.mean()), flush=True)
    net = HudNet(base=16)
    net.load_state_dict(torch.load("hudnet_v3.pt", map_location="cpu")["state"])
    print("v3 baseline", json.dumps(quick_eval(net)), flush=True)
    opt = torch.optim.AdamW(net.parameters(), lr=3e-4, weight_decay=1e-4)
    steps = EPOCHS * (len(X) // BS)
    sched = torch.optim.lr_scheduler.CosineAnnealingLR(opt, steps)
    bce = nn.BCEWithLogitsLoss(pos_weight=torch.tensor(3.0))
    g = torch.Generator().manual_seed(11)
    log, best = [], -9
    for ep in range(EPOCHS):
        t0 = time.time(); net.train()
        perm = torch.randperm(len(X), generator=g); tot = 0.0
        for i in range(0, len(X) - BS + 1, BS):
            idx = perm[i:i + BS]; xb, yb = X[idx], Y[idx]
            if torch.rand((), generator=g) < 0.5:
                xb, yb = xb.flip(-1), yb.flip(-1)
            logit = net(xb)
            loss = bce(logit, yb) + dice_loss(logit, yb)
            opt.zero_grad(); loss.backward(); opt.step(); sched.step()
            tot += loss.item()
        ev = quick_eval(net)
        rec = {"epoch": ep, "loss": round(tot / (len(X) // BS), 4),
               "sec": round(time.time() - t0), **{k: round(v, 4) for k, v in ev.items()}}
        log.append(rec); print(json.dumps(rec), flush=True)
        torch.save({"state": net.state_dict(), "log": log}, "hudnet_v4_last.pt")
        if ev["score"] > best:
            best = ev["score"]
            torch.save({"state": net.state_dict(), "log": log, "best_epoch": ep},
                       "hudnet_v4.pt")
            print(f"  new best epoch {ep} score {best:.4f}", flush=True)
    print("saved hudnet_v4.pt best", best)


if __name__ == "__main__":
    main()
