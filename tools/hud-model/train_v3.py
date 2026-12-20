"""v3 파인튜닝: 쉬운 셋 + 어려운 셋 + v3(다양화/하드네거티브) 혼합, hudnet_v2에서 시작."""
import json, time
import numpy as np
import torch
import torch.nn as nn
from model import HudNet
from train import dice_loss
from eval_hard import down

torch.set_num_threads(4)
EPOCHS, BS = 6, 16

de = np.load("data_easy.npz")
dh = np.load("data_hard_train.npz")
dv = np.load("data_v3_train.npz")
x = np.concatenate([de["xtr"], dh["x"], dv["x"]])
y = np.concatenate([de["ytr"], dh["y"], dv["y"]])
X, Y = down(x, y)
Y = torch.from_numpy(Y.astype(np.float32))[:, None]
print("train mix v3", X.shape, "mask_frac", float(Y.mean()), flush=True)

net = HudNet(base=16)
net.load_state_dict(torch.load("hudnet_v2.pt", map_location="cpu")["state"])
opt = torch.optim.AdamW(net.parameters(), lr=4e-4, weight_decay=1e-4)
steps = EPOCHS * (len(X) // BS)
sched = torch.optim.lr_scheduler.CosineAnnealingLR(opt, steps)
bce = nn.BCEWithLogitsLoss(pos_weight=torch.tensor(4.0))
g = torch.Generator().manual_seed(3)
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
    rec = {"epoch": ep, "loss": round(tot / (len(X) // BS), 4),
           "sec": round(time.time() - t0)}
    log.append(rec); print(json.dumps(rec), flush=True)
    torch.save({"state": net.state_dict(), "log": log}, "hudnet_v3.pt")
print("saved hudnet_v3.pt")
