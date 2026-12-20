"""학습 + 평가. CPU 전용. 체크포인트와 학습 로그를 남긴다."""
import json, pickle, time
import numpy as np
import torch
import torch.nn as nn
from model import HudNet

torch.set_num_threads(4)
EPOCHS = 14
BS = 16


def dice_loss(logit, y):
    p = torch.sigmoid(logit)
    inter = (p * y).sum(dim=(1, 2, 3))
    union = p.sum(dim=(1, 2, 3)) + y.sum(dim=(1, 2, 3))
    return (1 - (2 * inter + 1) / (union + 1)).mean()


def metrics(pred, y):
    tp = (pred & y).sum(); fp = (pred & ~y).sum(); fn = (~pred & y).sum()
    iou = tp / max(tp + fp + fn, 1)
    dice = 2 * tp / max(2 * tp + fp + fn, 1)
    return float(iou), float(dice)


def boundary_f1(pred, y):
    """경계 밴드(팽창-침식) 안에서의 F1 근사. numpy shift 기반."""
    def dilate(m):
        o = m.copy()
        o[1:] |= m[:-1]; o[:-1] |= m[1:]; o[:, 1:] |= m[:, :-1]; o[:, :-1] |= m[:, 1:]
        return o
    def erode(m):
        return ~dilate(~m)
    pb = dilate(pred) & ~erode(pred)
    yb = dilate(y) & ~erode(y)
    # 허용 오차 1px: 상대 경계를 팽창시켜 매칭
    prec = (pb & dilate(yb)).sum() / max(pb.sum(), 1)
    rec = (yb & dilate(pb)).sum() / max(yb.sum(), 1)
    return float(2 * prec * rec / max(prec + rec, 1e-9))


def main():
    d = np.load("data.npz")
    xtr, ytr, xte, yte = d["xtr"], d["ytr"], d["xte"], d["yte"]
    with open("tags.pkl", "rb") as f:
        tags = pickle.load(f)
    # CPU 학습 속도 때문에 입력/출력을 절반 해상도(128x72)로 줄인다.
    # 앱 접합점도 모션 그리드 해상도 마스크면 충분하다는 기획과 일치.
    import torch.nn.functional as F
    Xtr = F.interpolate(torch.from_numpy(xtr.astype(np.float32)), size=(72,128), mode="bilinear", align_corners=False)
    Ytr = F.interpolate(torch.from_numpy(ytr.astype(np.float32))[:, None], size=(72,128), mode="nearest")
    Xte = F.interpolate(torch.from_numpy(xte.astype(np.float32)), size=(72,128), mode="bilinear", align_corners=False)
    yte = F.interpolate(torch.from_numpy(yte.astype(np.float32))[:, None], size=(72,128), mode="nearest")[:,0].numpy().astype(np.uint8)
    xte = Xte.numpy()
    net = HudNet(base=16)
    print(f"params {sum(p.numel() for p in net.parameters()):,}", flush=True)
    opt = torch.optim.AdamW(net.parameters(), lr=1.5e-3, weight_decay=1e-4)
    steps = EPOCHS * (len(Xtr) // BS)
    sched = torch.optim.lr_scheduler.CosineAnnealingLR(opt, steps)
    bce = nn.BCEWithLogitsLoss(pos_weight=torch.tensor(4.0))
    log = []
    g = torch.Generator().manual_seed(0)
    for ep in range(EPOCHS):
        t0 = time.time()
        net.train()
        perm = torch.randperm(len(Xtr), generator=g)
        tot = 0.0
        for i in range(0, len(Xtr) - BS + 1, BS):
            idx = perm[i:i + BS]
            x, y = Xtr[idx], Ytr[idx]
            if torch.rand((), generator=g) < 0.5:
                x, y = x.flip(-1), y.flip(-1)
            logit = net(x)
            loss = bce(logit, y) + dice_loss(logit, y)
            opt.zero_grad(); loss.backward(); opt.step(); sched.step()
            tot += loss.item()
        # 검증 (테스트셋 앞 200장)
        net.eval()
        with torch.no_grad():
            preds = []
            for i in range(0, 200, 25):
                preds.append(torch.sigmoid(net(Xte[i:i + 25]))[:, 0].numpy())
            p = np.concatenate(preds) > 0.5
        iou, dice = metrics(p, yte[:200].astype(bool))
        rec = {"epoch": ep, "loss": tot / (len(Xtr) // BS), "val_iou": iou,
               "val_dice": dice, "sec": round(time.time() - t0)}
        log.append(rec)
        print(json.dumps(rec), flush=True)
        torch.save({"state": net.state_dict(), "epoch": ep, "log": log},
                   "checkpoint.pt")
    torch.save({"state": net.state_dict(), "log": log}, "hudnet.pt")

    # 최종 평가: 전체 테스트셋
    net.eval()
    with torch.no_grad():
        preds = []
        for i in range(0, len(Xte), 25):
            preds.append(torch.sigmoid(net(Xte[i:i + 25]))[:, 0].numpy())
    prob = np.concatenate(preds)
    pred = prob > 0.5
    yb = yte.astype(bool)
    iou, dice = metrics(pred, yb)
    bf1 = float(np.mean([boundary_f1(pred[i], yb[i]) for i in range(0, len(yb), 5)]))
    # 베이스라인: 차분 임계값 + 구조(국소 분산 근사: 차분 작고 밝기 극단)
    diff = xte[:, 2].astype(np.float32)
    base = diff < 0.03
    biou, bdice = metrics(base, yb)
    # 카테고리별
    cats = {}
    for cat in ["translucent", "shadow_subtitle", "color_subtitle", "bar",
                "crosshair", "minimap", "subtitle", "numbers"]:
        idx = [i for i, t in enumerate(tags) if cat in t]
        if idx:
            ci, cd = metrics(pred[idx], yb[idx])
            cats[cat] = {"n": len(idx), "iou": round(ci, 4), "dice": round(cd, 4)}
    result = {"iou": round(iou, 4), "dice": round(dice, 4),
              "boundary_f1": round(bf1, 4),
              "baseline_diff_iou": round(biou, 4), "baseline_diff_dice": round(bdice, 4),
              "per_category": cats, "log": log}
    with open("eval.json", "w") as f:
        json.dump(result, f, indent=1)
    print(json.dumps({k: v for k, v in result.items() if k != "log"}, indent=1))

    # ONNX 내보내기 (레거시 익스포터)
    try:
        net.eval()
        torch.onnx.export(net, torch.zeros(1, 3, 72, 128), "hudnet.onnx",
                          input_names=["x"], output_names=["logit"],
                          dynamic_axes={"x": {0: "n"}, "logit": {0: "n"}},
                          opset_version=13, dynamo=False)
        print("onnx exported")
    except Exception as e:
        print("onnx export failed:", e)


if __name__ == "__main__":
    main()
