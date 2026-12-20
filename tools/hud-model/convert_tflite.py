"""hudnet_v3 -> TFLite(LiteRT) 변환 + 벤치마크 + IoU. fp32와 int8(PTQ) 시도."""
import json, os, time
import numpy as np
import torch
from model import HudNet
from eval_hard import down, iou_dice

os.chdir(os.path.dirname(os.path.abspath(__file__)))
net = HudNet(base=16)
net.load_state_dict(torch.load("hudnet_v3.pt", map_location="cpu")["state"])
net.eval()
sample = (torch.zeros(1, 3, 72, 128),)
result = {}

import litert_torch
try:
    edge = litert_torch.convert(net, sample)
    edge.export("hudnet_v3.tflite")
    result["fp32"] = {"ok": True, "file": "hudnet_v3.tflite",
                      "size_bytes": os.path.getsize("hudnet_v3.tflite")}
    print(result["fp32"], flush=True)
except Exception as e:
    import traceback; traceback.print_exc()
    result["fp32"] = {"ok": False, "error": repr(e)[:800]}


def bench_eval(path):
    from ai_edge_litert.interpreter import Interpreter
    out = {}
    for threads in (1, 4):
        interp = Interpreter(model_path=path, num_threads=threads)
        interp.allocate_tensors()
        inp = interp.get_input_details()[0]
        outd = interp.get_output_details()[0]
        rng = np.random.default_rng(0)
        a = rng.random((1, 1, 72, 128), dtype=np.float32)
        b = np.clip(a + rng.normal(0, 0.05, a.shape).astype(np.float32), 0, 1)
        x = np.concatenate([a, b, np.abs(a - b)], axis=1).astype(np.float32)
        if inp["dtype"] == np.int8:
            scale, zp = inp["quantization"]
            x = np.clip(np.round(x / scale) + zp, -128, 127).astype(np.int8)
        for _ in range(30):
            interp.set_tensor(inp["index"], x); interp.invoke()
        ts = []
        for _ in range(200):
            t0 = time.perf_counter()
            interp.set_tensor(inp["index"], x); interp.invoke()
            _ = interp.get_tensor(outd["index"])
            ts.append((time.perf_counter() - t0) * 1000)
        ts = np.array(ts)
        out[f"bench_t{threads}"] = {
            "mean_ms": round(float(ts.mean()), 3),
            "median_ms": round(float(np.median(ts)), 3),
            "p90_ms": round(float(np.percentile(ts, 90)), 3),
            "min_ms": round(float(ts.min()), 3)}
    # IoU (1스레드, 샘플별)
    interp = Interpreter(model_path=path, num_threads=4)
    interp.allocate_tensors()
    inp = interp.get_input_details()[0]
    outd = interp.get_output_details()[0]
    out["input_dtype"] = str(inp["dtype"])
    out["output_dtype"] = str(outd["dtype"])
    out["eval"] = {}
    for name, data in [("hard_test", "data_hard_test.npz"),
                       ("v3_test", "data_v3_test.npz")]:
        d = np.load(data)
        X, Y = down(d["x"], d["y"])
        xn = X.numpy()
        probs = []
        for i in range(len(xn)):
            x = xn[i:i + 1]
            if inp["dtype"] == np.int8:
                scale, zp = inp["quantization"]
                x = np.clip(np.round(x / scale) + zp, -128, 127).astype(np.int8)
            interp.set_tensor(inp["index"], x); interp.invoke()
            y = interp.get_tensor(outd["index"]).astype(np.float32)
            if outd["dtype"] == np.int8:
                scale, zp = outd["quantization"]
                y = (y - zp) * scale
            probs.append(1 / (1 + np.exp(-y[0, 0])))
        prob = np.array(probs)
        entry = {}
        for thr in (0.5, 0.7):
            iou, dice = iou_dice(prob > thr, Y)
            entry[str(thr)] = {"iou": round(iou, 4), "dice": round(dice, 4)}
        out["eval"][name] = entry
        print(name, entry, flush=True)
    return out


if result["fp32"]["ok"]:
    result["fp32"].update(bench_eval("hudnet_v3.tflite"))

# int8 PTQ via litert_torch quantize API
try:
    from litert_torch.quantize import pt2e_quantizer, quant_config
    # 캘리브레이션 데이터
    xs = []
    for data in ("data_hard_train.npz", "data_v3_train.npz"):
        d = np.load(data)
        X, _ = down(d["x"][:64], d["y"][:64])
        xs.append(X)
    calib = [(x[i:i + 1],) for x in xs for i in range(len(x))]
    q = pt2e_quantizer.PT2EQuantizer().set_global(
        pt2e_quantizer.get_symmetric_quantization_config(is_per_channel=True))
    cfg = quant_config.QuantConfig(pt2e_quantizer=q)
    # litert_torch 0.11.1 convert()는 캘리브레이션 목록을 받지 않음 (단일 샘플만).
    # PT2E 양자화 설정을 단일 샘플로 적용해 본다.
    edge = litert_torch.convert(net, sample, quant_config=cfg)
    edge.export("hudnet_v3_int8.tflite")
    result["int8"] = {"ok": True, "file": "hudnet_v3_int8.tflite",
                      "size_bytes": os.path.getsize("hudnet_v3_int8.tflite")}
    print(result["int8"], flush=True)
    result["int8"].update(bench_eval("hudnet_v3_int8.tflite"))
except Exception as e:
    import traceback; traceback.print_exc()
    result["int8"] = {"ok": False, "error": repr(e)[:800]}

json.dump(result, open("eval_tflite.json", "w"), indent=1, ensure_ascii=False)
print(json.dumps(result, indent=1, ensure_ascii=False))
