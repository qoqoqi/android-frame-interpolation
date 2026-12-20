"""어려운 데이터 혼합 파인튜닝 + 전후 비교 (어려운 셋 + 쉬운 셋)."""
import json, time
import numpy as np
import torch
import torch.nn as nn
import torch.nn.functional as F
from model import HudNet
from train import dice_loss, metrics
import gen_data as G
from eval_hard import evaluate, down

torch.set_num_threads(4)
EPOCHS, BS = 6, 16

# 쉬운 데이터 재생성 (원본 data.npz 없음)
try:
    d = np.load("data_easy.npz")
    xtr_e, ytr_e, xte_e, yte_e = d["xtr"], d["ytr"], d["xte"], d["yte"]
except FileNotFoundError:
    xtr_e, ytr_e, _ = G.make_dataset(1500, 31337)
    xte_e, yte_e, _ = G.make_dataset(300, 999)
    np.savez_compressed("data_easy.npz", xtr=xtr_e, ytr=ytr_e, xte=xte_e, yte=yte_e)

dh = np.load("data_hard_train.npz")
x = np.concatenate([xtr_e, dh["x"]]); y = np.concatenate([ytr_e, dh["y"]])
X, Y = down(x, y)
Y = torch.from_numpy(Y.astype(np.float32))[:, None]
print("train mix", X.shape, flush=True)

net = HudNet(base=16)
net.load_state_dict(torch.load("hudnet.pt", map_location="cpu")["state"])
opt = torch.optim.AdamW(net.parameters(), lr=5e-4, weight_decay=1e-4)
steps = EPOCHS * (len(X) // BS)
sched = torch.optim.lr_scheduler.CosineAnnealingLR(opt, steps)
bce = nn.BCEWithLogitsLoss(pos_weight=torch.tensor(4.0))
g = torch.Generator().manual_seed(1)
log = []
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
    rec = {"epoch": ep, "loss": round(tot / (len(X) // BS), 4), "sec": round(time.time() - t0)}
    log.append(rec); print(json.dumps(rec), flush=True)
torch.save({"state": net.state_dict(), "log": log}, "hudnet_v2.pt")

# 전후 비교: 어려운 셋 + 쉬운 셋
def easy_iou(weights):
    Xe, Ye = down(xte_e, yte_e)
    n = HudNet(base=16); n.load_state_dict(torch.load(weights, map_location="cpu")["state"]); n.eval()
    with torch.no_grad():
        p = np.concatenate([torch.sigmoid(n(Xe[i:i+25]))[:, 0].numpy()
                            for i in range(0, len(Xe), 25)]) > 0.5
    return metrics(p, Ye)

before = evaluate("hudnet.pt")
after = evaluate("hudnet_v2.pt")
cmp = {"log": log,
       "hard_before_iou": before["overall"]["model"]["iou"],
       "hard_after_iou": after["overall"]["model"]["iou"],
       "easy_before": easy_iou("hudnet.pt"), "easy_after": easy_iou("hudnet_v2.pt"),
       "per_category_after": {k: v["model"] for k, v in after["per_category"].items()},
       "per_category_before": {k: v["model"] for k, v in before["per_category"].items()}}
json.dump(cmp, open("eval_hard_compare.json", "w"), indent=1, ensure_ascii=False)
json.dump(after, open("eval_hard_v2.json", "w"), indent=1, ensure_ascii=False)
print(json.dumps(cmp, indent=1, ensure_ascii=False))
