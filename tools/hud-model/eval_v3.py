"""v3 평가: v2 vs v3, 어려운 셋(시드2) + v3 셋(시드2), 임계값, threat 게이트 시뮬레이션."""
import json
import numpy as np
import torch
import torch.nn.functional as F
from model import HudNet
from eval_hard import down, iou_dice

torch.set_num_threads(4)
SETS = [
    ("hard_test", "data_hard_test.npz", "cats_hard_test.json"),
    ("hard_test2", "data_hard_test2.npz", "cats_hard_test2.json"),
    ("v3_test", "data_v3_test.npz", "cats_v3_test.json"),
    ("v3_test2", "data_v3_test2.npz", "cats_v3_test2.json"),
]


def probs(weights, X):
    net = HudNet(base=16)
    net.load_state_dict(torch.load(weights, map_location="cpu")["state"])
    net.eval()
    with torch.no_grad():
        return np.concatenate([torch.sigmoid(net(X[i:i + 25]))[:, 0].numpy()
                               for i in range(0, len(X), 25)])


def stats(pred, Y):
    tp = int((pred & Y).sum()); fp = int((pred & ~Y).sum()); fn = int((~pred & Y).sum())
    iou, dice = iou_dice(pred, Y)
    return {"iou": round(iou, 4), "dice": round(dice, 4),
            "fp_frac_of_pred": round(fp / max(tp + fp, 1), 4),
            "fn_frac_of_gt": round(fn / max(tp + fn, 1), 4),
            "fp_frac_of_pixels": round(fp / pred.size, 5)}


def per_sample_iou(pred, Y):
    tp = (pred & Y).sum(axis=(1, 2)); fp = (pred & ~Y).sum(axis=(1, 2))
    fn = (~pred & Y).sum(axis=(1, 2))
    return tp / np.maximum(tp + fp + fn, 1)


def smoothstep(a, b, x):
    t = np.clip((x - a) / (b - a), 0, 1)
    return t * t * (3 - 2 * t)


def evaluate_set(name, data, cats_file):
    d = np.load(data)
    cats = json.load(open(cats_file))
    X, Y = down(d["x"], d["y"])
    xn = X.numpy()
    # threat 프록시: 샘플별 배경 움직임 = 차분 채널 평균(정지 장면 ~0)
    # v3 셋은 실제 패닝량 motion도 있음
    motion_true = d["motion"] if "motion" in d else None
    diff_mean = xn[:, 2].mean(axis=(1, 2))
    out = {"set": name, "n": len(cats), "models": {}}
    for label, w in [("v2", "hudnet_v2.pt"), ("v3", "hudnet_v3.pt")]:
        prob = probs(w, X)
        entry = {"thresholds": {}, "per_category_thr0.5": {}}
        for thr in (0.5, 0.7, 0.9):
            entry["thresholds"][str(thr)] = stats(prob > thr, Y)
        pred = prob > 0.5
        siou = per_sample_iou(pred, Y)
        for cat in sorted(set(cats)):
            idx = [i for i, c in enumerate(cats) if c == cat]
            if Y[idx].sum() == 0:
                entry["per_category_thr0.5"][cat] = {
                    "fp_frac": round(float(pred[idx].mean()), 5)}
            else:
                s = stats(pred[idx], Y[idx])
                s["worst_sample_iou"] = round(float(siou[idx].min()), 4)
                s["p10_sample_iou"] = round(float(np.percentile(siou[idx], 10)), 4)
                entry["per_category_thr0.5"][cat] = s
        # threat 게이트 시뮬레이션 (v3만): 샘플별 게이트를 확률에 곱함
        if label == "v3":
            gates = {
                # 차분 평균 기반: 정지(~0.005) -> 0, 움직임(>0.04) -> 1
                "diff_gate": smoothstep(0.008, 0.04, diff_mean),
            }
            if motion_true is not None:
                # 실제 패닝량(px, 256폭 기준): 0 -> 0, >=4px -> 1
                gates["motion_gate"] = smoothstep(0.5, 4.0, motion_true)
            entry["threat_gate"] = {}
            for gname, gate in gates.items():
                gpred = (prob * gate[:, None, None]) > 0.5
                ge = {"overall": stats(gpred, Y), "per_category": {}}
                for cat in sorted(set(cats)):
                    idx = [i for i, c in enumerate(cats) if c == cat]
                    if Y[idx].sum() > 0:
                        ge["per_category"][cat] = stats(gpred[idx], Y[idx])
                entry["threat_gate"][gname] = ge
        out["models"][label] = entry
    return out


if __name__ == "__main__":
    results = {}
    for name, data, cats_file in SETS:
        r = evaluate_set(name, data, cats_file)
        results[name] = r
        print(name, "v2", r["models"]["v2"]["thresholds"]["0.5"],
              "v3", r["models"]["v3"]["thresholds"]["0.5"], flush=True)
    json.dump(results, open("eval_v3.json", "w"), indent=1, ensure_ascii=False)
    print("saved eval_v3.json")
