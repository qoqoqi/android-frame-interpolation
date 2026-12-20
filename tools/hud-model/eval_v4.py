"""v4 평가: v3 vs v4 — 어려운 셋/v3 셋 IoU, 실제 홀드아웃 FP/IoU.
전처리 면적 축소(256x144 -> 128x72 avg_pool) 통일."""
import json
import numpy as np
import torch
from model import HudNet
from train_v4 import down_area

torch.set_num_threads(4)


def predict(net, X):
    net.eval()
    with torch.no_grad():
        return np.concatenate([torch.sigmoid(net(X[i:i+32]))[:, 0].numpy()
                               for i in range(0, len(X), 32)])


def load_net(weights):
    net = HudNet(base=16)
    net.load_state_dict(torch.load(weights, map_location="cpu")["state"])
    return net


def iou(pred, y):
    tp = (pred & y).sum(); fp = (pred & ~y).sum(); fn = (~pred & y).sum()
    return float(tp / max(tp + fp + fn, 1)), float(fp / max(tp + fp, 1)), float(fn / max(tp + fn, 1))


def eval_set(net, data, cats_file=None):
    d = np.load(data)
    X, Y = down_area(d["x"], d["y"])
    prob = predict(net, X)
    out = {}
    for thr in (0.5, 0.7):
        pred = prob > thr
        i, fpp, fnn = iou(pred, Y)
        out[f"thr{thr}"] = {"iou": round(i, 4), "fp_of_pred": round(fpp, 4),
                            "fn_of_gt": round(fnn, 4),
                            "pred_frac": round(float(pred.mean()), 4)}
    if cats_file:
        cats = json.load(open(cats_file))
        per = {}
        for cat in sorted(set(cats)):
            idx = [i for i, c in enumerate(cats) if c == cat]
            pred = prob[idx] > 0.7
            if Y[idx].sum() == 0:
                per[cat] = {"n": len(idx), "fp_frac": round(float(pred.mean()), 4)}
            else:
                i, fpp, fnn = iou(pred, Y[idx])
                per[cat] = {"n": len(idx), "iou": round(i, 4),
                            "fp_of_pred": round(fpp, 4), "fn_of_gt": round(fnn, 4)}
        out["per_category_thr0.7"] = per
    return out


def main():
    result = {}
    for name, w in [("v3", "hudnet_v3.pt"), ("v4", "hudnet_v4.pt")]:
        net = load_net(w)
        result[name] = {
            "hard_test": eval_set(net, "data_hard_test.npz", "cats_hard_test.json"),
            "hard_test2": eval_set(net, "data_hard_test2.npz", "cats_hard_test2.json"),
            "v3_test": eval_set(net, "data_v3_test.npz", "cats_v3_test.json"),
            "v3_test2": eval_set(net, "data_v3_test2.npz", "cats_v3_test2.json"),
            "real_holdout": eval_set(net, "data_v4_holdout.npz", "cats_v4_holdout.json"),
        }
        print(name, json.dumps({k: v["thr0.7"] for k, v in result[name].items()}),
              flush=True)
    json.dump(result, open("eval_v4.json", "w"), indent=1, ensure_ascii=False)
    print("saved eval_v4.json")


if __name__ == "__main__":
    main()
