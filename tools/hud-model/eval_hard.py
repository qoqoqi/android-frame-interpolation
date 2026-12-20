"""어려운 셋 평가: 모델 vs 차분 베이스라인 vs 규칙 기반 근사."""
import json, sys
import numpy as np
import torch
import torch.nn.functional as F
from model import HudNet

torch.set_num_threads(4)


def down(x, y):
    X = F.interpolate(torch.from_numpy(x.astype(np.float32)), size=(72, 128),
                      mode="bilinear", align_corners=False)
    Y = F.interpolate(torch.from_numpy(y.astype(np.float32))[:, None], size=(72, 128),
                      mode="nearest")[:, 0].numpy().astype(bool)
    return X, Y


def iou_dice(pred, y):
    tp = (pred & y).sum(); fp = (pred & ~y).sum(); fn = (~pred & y).sum()
    return float(tp / max(tp + fp + fn, 1)), float(2 * tp / max(2 * tp + fp + fn, 1))


def rule_approx(x):
    """규칙 기반 근사: 차분 작음 + 국소 구조(5x5 luma 범위) + 밝기 극단 아님.
    PR #27 블록 마스크의 픽셀 단위 근사 (threat 항은 생략)."""
    a, diff = x[:, 0], x[:, 2]
    # 국소 범위: shift max/min
    mx = a.copy(); mn = a.copy()
    for dy in (-2, -1, 0, 1, 2):
        for dx in (-2, -1, 0, 1, 2):
            s = np.roll(np.roll(a, dy, 1), dx, 2)
            mx = np.maximum(mx, s); mn = np.minimum(mn, s)
    structure = (mx - mn) > 0.06
    return (diff < 0.045) & structure


def evaluate(weights, data="data_hard_test.npz", cats_file="cats_hard_test.json"):
    d = np.load(data)
    cats = json.load(open(cats_file))
    X, Y = down(d["x"], d["y"])
    net = HudNet(base=16)
    net.load_state_dict(torch.load(weights, map_location="cpu")["state"])
    net.eval()
    with torch.no_grad():
        prob = np.concatenate([torch.sigmoid(net(X[i:i+25]))[:, 0].numpy()
                                 for i in range(0, len(X), 25)])
    pred = prob > 0.5
    xn = X.numpy()
    base = xn[:, 2] < 0.03
    rule = rule_approx(xn)
    out = {"weights": weights, "overall": {}, "per_category": {}}
    for name, p in [("model", pred), ("diff_baseline", base), ("rule_approx", rule)]:
        # no_hud 제외 전체 IoU
        idx = [i for i, c in enumerate(cats) if c != "no_hud"]
        iou, dice = iou_dice(p[idx], Y[idx])
        fp_nohud = float(p[[i for i, c in enumerate(cats) if c == "no_hud"]].mean())
        out["overall"][name] = {"iou": round(iou, 4), "dice": round(dice, 4),
                                "no_hud_fp_frac": round(fp_nohud, 4)}
    for cat in sorted(set(cats)):
        idx = [i for i, c in enumerate(cats) if c == cat]
        entry = {"n": len(idx), "mask_frac": round(float(Y[idx].mean()), 4)}
        for name, p in [("model", pred), ("diff_baseline", base), ("rule_approx", rule)]:
            if cat == "no_hud":
                entry[name] = {"fp_frac": round(float(p[idx].mean()), 4)}
            else:
                iou, dice = iou_dice(p[idx], Y[idx])
                # FP/FN 분해 (모델만)
                entry[name] = {"iou": round(iou, 4), "dice": round(dice, 4)}
        tp = (pred[idx] & Y[idx]).sum(); fp = (pred[idx] & ~Y[idx]).sum(); fn = (~pred[idx] & Y[idx]).sum()
        entry["model_fp_frac_of_pred"] = round(float(fp / max(tp + fp, 1)), 4)
        entry["model_fn_frac_of_gt"] = round(float(fn / max(tp + fn, 1)), 4)
        out["per_category"][cat] = entry
    return out


if __name__ == "__main__":
    weights = sys.argv[1] if len(sys.argv) > 1 else "hudnet.pt"
    out = evaluate(weights)
    print(json.dumps(out, indent=1, ensure_ascii=False))
    fn = "eval_hard.json" if weights == "hudnet.pt" else "eval_hard_v2.json"
    json.dump(out, open(fn, "w"), indent=1, ensure_ascii=False)
