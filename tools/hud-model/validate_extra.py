"""강화 검증: 시드 2회 안정성, int8 동적 양자화, 채널 민감도, 실패 이미지 저장."""
import json, os
import numpy as np
import torch
from PIL import Image
from model import HudNet
from eval_hard import down, iou_dice, rule_approx
import gen_hard

torch.set_num_threads(4)


def predict(net, X):
    net.eval()
    with torch.no_grad():
        return np.concatenate([torch.sigmoid(net(X[i:i+25]))[:, 0].numpy()
                                 for i in range(0, len(X), 25)])


def load(weights):
    net = HudNet(base=16)
    net.load_state_dict(torch.load(weights, map_location="cpu")["state"])
    net.eval()
    return net


def overall_iou(pred, Y, cats):
    idx = [i for i, c in enumerate(cats) if c != "no_hud"]
    return iou_dice(pred[idx], Y[idx])[0]


def per_cat(pred, Y, cats):
    out = {}
    for cat in sorted(set(cats)):
        idx = [i for i, c in enumerate(cats) if c == cat]
        out[cat] = (round(float(pred[idx].mean()), 4) if cat == "no_hud"
                    else round(iou_dice(pred[idx], Y[idx])[0], 4))
    return out


def main():
    weights = "hudnet_v2.pt" if os.path.exists("hudnet_v2.pt") else "hudnet.pt"
    result = {"weights": weights}

    # 1) 시드 2회: 기존 테스트셋(seed 4242) + 새 셋(seed 20261220)
    sets = []
    d = np.load("data_hard_test.npz"); cats = json.load(open("cats_hard_test.json"))
    sets.append(("seed4242", d["x"], d["y"], cats))
    if os.path.exists("data_hard_test2.npz"):
        d2 = np.load("data_hard_test2.npz"); cats2 = json.load(open("cats_hard_test2.json"))
    else:
        x2, y2, cats2 = gen_hard.make_hard_dataset(100, 20261220)
        np.savez_compressed("data_hard_test2.npz", x=x2, y=y2)
        json.dump(cats2, open("cats_hard_test2.json", "w"))
        d2 = {"x": x2, "y": y2}
    sets.append(("seed20261220", d2["x"], d2["y"], cats2))

    net = load(weights)
    for name, x, y, cs in sets:
        X, Y = down(x, y)
        pred = predict(net, X) > 0.5
        rule = rule_approx(X.numpy())
        base = X.numpy()[:, 2] < 0.03
        result[name] = {
            "model_iou": round(overall_iou(pred, Y, cs), 4),
            "rule_iou": round(overall_iou(rule, Y, cs), 4),
            "diff_iou": round(overall_iou(base, Y, cs), 4),
            "model_per_cat": per_cat(pred, Y, cs),
            "rule_per_cat": per_cat(rule, Y, cs),
        }
        print(name, result[name]["model_iou"], "rule", result[name]["rule_iou"], flush=True)

    # 2) int8 동적 양자화 (Conv는 동적 양자화 대상이 아님을 명시하고 측정)
    #    PyTorch 동적 양자화는 Linear만 지원하므로, 정적 양자화(fbgemm) 시도 후 실패 시 기록.
    name, x, y, cs = sets[0]
    X, Y = down(x, y)
    try:
        qnet = HudNet(base=16)
        qnet.load_state_dict(torch.load(weights, map_location="cpu")["state"])
        qnet.eval()
        qnet.qconfig = torch.quantization.get_default_qconfig("fbgemm")
        torch.quantization.prepare(qnet, inplace=True)
        with torch.no_grad():
            for i in range(0, 200, 25):  # 캘리브레이션
                qnet(X[i:i+25])
        torch.quantization.convert(qnet, inplace=True)
        pred_q = predict(qnet, X) > 0.5
        result["int8_static"] = {"iou": round(overall_iou(pred_q, Y, cs), 4),
                                 "per_cat": per_cat(pred_q, Y, cs),
                                 "note": "fbgemm 정적 양자화, 캘리브레이션 200장"}
    except Exception as e:
        result["int8_static"] = {"error": str(e)[:300]}
    print("int8", result["int8_static"], flush=True)

    # 가중치만 int8로 반올림하는 근사(양자화 오차 상한 감각)
    try:
        import copy
        rnet = load(weights)
        with torch.no_grad():
            for p in rnet.parameters():
                scale = p.abs().max() / 127.0
                if scale > 0:
                    p.copy_(torch.round(p / scale) * scale)
        pred_r = predict(rnet, X) > 0.5
        result["weight_int8_rounding"] = {"iou": round(overall_iou(pred_r, Y, cs), 4)}
    except Exception as e:
        result["weight_int8_rounding"] = {"error": str(e)[:200]}
    print("weight rounding", result["weight_int8_rounding"], flush=True)

    # 3) 채널 민감도: 추론 시 채널 제거
    sens = {}
    for label, fn in [("full", lambda t: t),
                      ("no_diff", lambda t: torch.cat([t[:, :2], torch.zeros_like(t[:, 2:])], 1)),
                      ("luma_b_only", lambda t: torch.cat([torch.zeros_like(t[:, :1]), t[:, 1:2],
                                                           torch.zeros_like(t[:, 2:])], 1)),
                      ("diff_only", lambda t: torch.cat([torch.zeros_like(t[:, :2]), t[:, 2:]], 1)),
                      ("half_res_input", lambda t: torch.nn.functional.interpolate(
                          torch.nn.functional.interpolate(t, size=(36, 64), mode="bilinear",
                                                          align_corners=False),
                          size=(72, 128), mode="bilinear", align_corners=False))]:
        pred = predict(net, fn(X.clone())) > 0.5
        sens[label] = round(overall_iou(pred, Y, cs), 4)
    result["channel_sensitivity"] = sens
    print("sensitivity", sens, flush=True)

    # 4) 실패 케이스 이미지: 카테고리별 IoU 하위 3장, [luma_b | GT(초록) | pred(빨강) | FP/FN]
    os.makedirs("failures", exist_ok=True)
    prob = predict(net, X); pred = prob > 0.5
    xn = X.numpy()
    fail_index = []
    for cat in sorted(set(cs)):
        if cat == "no_hud":
            continue
        idx = [i for i, c in enumerate(cs) if c == cat]
        scored = sorted(idx, key=lambda i: iou_dice(pred[i], Y[i])[0])[:3]
        rows = []
        for i in scored:
            iou = iou_dice(pred[i], Y[i])[0]
            fail_index.append({"cat": cat, "idx": int(i), "iou": round(iou, 4)})
            base_img = (xn[i, 1] * 255).astype(np.uint8)
            gt = np.stack([base_img] * 3, -1); gt[Y[i]] = (0, 255, 0)
            pr = np.stack([base_img] * 3, -1); pr[pred[i]] = (255, 0, 0)
            ov = np.stack([base_img] * 3, -1)
            ov[pred[i] & Y[i]] = (255, 255, 0)      # TP 노랑
            ov[pred[i] & ~Y[i]] = (255, 0, 0)       # FP 빨강
            ov[~pred[i] & Y[i]] = (0, 80, 255)      # FN 파랑
            rows.append(np.concatenate([np.stack([base_img] * 3, -1), gt, pr, ov], axis=1))
        img = Image.fromarray(np.concatenate(rows, axis=0))
        img = img.resize((img.width * 2, img.height * 2), Image.NEAREST)
        img.save(f"failures/{cat}.png")
    result["worst_cases"] = fail_index
    json.dump(result, open("eval_extra.json", "w"), indent=1, ensure_ascii=False)
    print(json.dumps(result, indent=1, ensure_ascii=False))


if __name__ == "__main__":
    main()
