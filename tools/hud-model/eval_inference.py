"""hudnet_v3 실추론 검증: ONNX 변환/벤치마크, int8 양자화, MACs 분해.

입력 3x72x128 (NCHW), 출력 1x72x128 로짓.
실행: .venv/bin/python eval_inference.py
"""
import json, os, time
import numpy as np
import torch
import torch.nn.functional as F
from model import HudNet
from eval_hard import down, iou_dice

HERE = os.path.dirname(os.path.abspath(__file__))
os.chdir(HERE)

SETS = [
    ("hard_test", "data_hard_test.npz"),
    ("hard_test2", "data_hard_test2.npz"),
    ("v3_test", "data_v3_test.npz"),
    ("v3_test2", "data_v3_test2.npz"),
]


def load_net():
    net = HudNet(base=16)
    net.load_state_dict(torch.load("hudnet_v3.pt", map_location="cpu")["state"])
    net.eval()
    return net


def export_onnx(net, path="hudnet_v3.onnx"):
    dummy = torch.zeros(1, 3, 72, 128)
    torch.onnx.export(
        net, dummy, path,
        input_names=["input"], output_names=["logits"],
        dynamic_axes={"input": {0: "batch"}, "logits": {0: "batch"}},
        opset_version=17, dynamo=False,
    )
    return path


def make_session(path, threads):
    import onnxruntime as ort
    so = ort.SessionOptions()
    so.intra_op_num_threads = threads
    so.inter_op_num_threads = 1
    so.graph_optimization_level = ort.GraphOptimizationLevel.ORT_ENABLE_ALL
    return ort.InferenceSession(path, so, providers=["CPUExecutionProvider"])


def bench(path, threads, runs=300, warmup=30):
    sess = make_session(path, threads)
    rng = np.random.default_rng(0)
    # 실제 분포에 가까운 입력: luma 쌍 + 차분
    a = rng.random((1, 1, 72, 128), dtype=np.float32)
    b = np.clip(a + rng.normal(0, 0.05, a.shape).astype(np.float32), 0, 1)
    x = np.concatenate([a, b, np.abs(a - b)], axis=1).astype(np.float32)
    name = sess.get_inputs()[0].name
    for _ in range(warmup):
        sess.run(None, {name: x})
    ts = []
    for _ in range(runs):
        t0 = time.perf_counter()
        sess.run(None, {name: x})
        ts.append((time.perf_counter() - t0) * 1000)
    ts = np.array(ts)
    return {"threads": threads, "runs": runs,
            "mean_ms": round(float(ts.mean()), 3),
            "median_ms": round(float(np.median(ts)), 3),
            "p90_ms": round(float(np.percentile(ts, 90)), 3),
            "p99_ms": round(float(np.percentile(ts, 99)), 3),
            "min_ms": round(float(ts.min()), 3)}


def ort_probs(path, X, threads=4, batch=25):
    sess = make_session(path, threads)
    name = sess.get_inputs()[0].name
    outs = []
    for i in range(0, len(X), batch):
        outs.append(sess.run(None, {name: X[i:i + batch]})[0][:, 0])
    logits = np.concatenate(outs)
    return 1.0 / (1.0 + np.exp(-logits))


def evaluate(path):
    out = {}
    for name, data in SETS:
        d = np.load(data)
        X, Y = down(d["x"], d["y"])
        prob = ort_probs(path, X.numpy())
        entry = {}
        for thr in (0.5, 0.7):
            pred = prob > thr
            iou, dice = iou_dice(pred, Y)
            tp = int((pred & Y).sum()); fp = int((pred & ~Y).sum())
            fn = int((~pred & Y).sum())
            entry[str(thr)] = {
                "iou": round(iou, 4), "dice": round(dice, 4),
                "fp_frac_of_pred": round(fp / max(tp + fp, 1), 4),
                "fn_frac_of_gt": round(fn / max(tp + fn, 1), 4)}
        out[name] = entry
        print(name, entry, flush=True)
    return out


def mac_breakdown():
    # (이름, H, W, Cin, Cout, K)
    layers = [
        ("e1.conv1", 72, 128, 3, 16, 3), ("e1.conv2", 72, 128, 16, 16, 3),
        ("e2.conv1", 36, 64, 16, 32, 3), ("e2.conv2", 36, 64, 32, 32, 3),
        ("e3.conv1", 18, 32, 32, 64, 3), ("e3.conv2", 18, 32, 64, 64, 3),
        ("mid.conv1", 9, 16, 64, 128, 3), ("mid.conv2", 9, 16, 128, 128, 3),
        ("d3.conv1", 18, 32, 192, 64, 3), ("d3.conv2", 18, 32, 64, 64, 3),
        ("d2.conv1", 36, 64, 96, 32, 3), ("d2.conv2", 36, 64, 32, 32, 3),
        ("d1.conv1", 72, 128, 48, 16, 3), ("d1.conv2", 72, 128, 16, 16, 3),
        ("head", 72, 128, 16, 1, 1),
    ]
    rows, total = [], 0
    for name, h, w, cin, cout, k in layers:
        macs = h * w * cout * cin * k * k
        total += macs
        rows.append({"layer": name, "out": f"{cout}x{h}x{w}",
                     "macs": macs, "mmacs": round(macs / 1e6, 2)})
    for r in rows:
        r["pct"] = round(r["macs"] / total * 100, 1)
    # 활성화 트래픽 추정: 각 conv 출력 쓰기 + 입력 읽기 (fp16, 캐시 무시 상한)
    act_bytes = 0
    for name, h, w, cin, cout, k in layers:
        act_bytes += h * w * (cin + cout) * 2  # fp16
    return {"layers": rows, "total_macs": total,
            "total_mmacs": round(total / 1e6, 1),
            "total_mflops": round(total * 2 / 1e6, 1),
            "act_traffic_fp16_mb_upper": round(act_bytes / 1e6, 2),
            "params": sum(p.numel() for p in HudNet().parameters())}


class CalibReader:
    """정적 양자화 캘리브레이션: 학습 분포에서 256장 (hard+v3 train)."""
    def __init__(self, n=256):
        from onnxruntime.quantization import CalibrationDataReader
        xs = []
        for data in ("data_hard_train.npz", "data_v3_train.npz"):
            d = np.load(data)
            X, _ = down(d["x"][:n // 2], d["y"][:n // 2])
            xs.append(X.numpy())
        self.data = np.concatenate(xs)
        self.it = iter([{"input": self.data[i:i + 1]}
                        for i in range(len(self.data))])

    def get_next(self):
        return next(self.it, None)


def quantize():
    from onnxruntime.quantization import (quantize_static, quantize_dynamic,
                                          QuantType, QuantFormat,
                                          CalibrationMethod)
    from onnxruntime.quantization.calibrate import CalibrationDataReader

    class Reader(CalibrationDataReader):
        def __init__(self):
            r = CalibReader()
            self.it = r.it
        def get_next(self):
            return next(self.it, None)

    results = {}
    # 정적 QDQ, per-channel 가중치, 활성화 uint8 / 가중치 int8
    try:
        quantize_static(
            "hudnet_v3.onnx", "hudnet_v3_int8_static.onnx", Reader(),
            quant_format=QuantFormat.QDQ,
            activation_type=QuantType.QUInt8,
            weight_type=QuantType.QInt8,
            per_channel=True,
            calibrate_method=CalibrationMethod.MinMax,
        )
        results["static_qdq"] = {"ok": True,
                                 "file": "hudnet_v3_int8_static.onnx"}
    except Exception as e:
        results["static_qdq"] = {"ok": False, "error": repr(e)[:500]}
    # 동적 양자화 (Conv는 보통 대상 아님 — 확인용)
    try:
        quantize_dynamic("hudnet_v3.onnx", "hudnet_v3_int8_dynamic.onnx",
                         weight_type=QuantType.QInt8)
        results["dynamic"] = {"ok": True,
                              "file": "hudnet_v3_int8_dynamic.onnx"}
    except Exception as e:
        results["dynamic"] = {"ok": False, "error": repr(e)[:500]}
    return results


if __name__ == "__main__":
    import onnxruntime as ort
    result = {"input": "3x72x128 NCHW", "ort_version": ort.__version__,
              "torch_version": torch.__version__,
              "cpu": "AMD EPYC 9D25 (VM 4 vCPU)"}
    net = load_net()
    export_onnx(net)
    result["onnx"] = {"file": "hudnet_v3.onnx",
                      "size_bytes": os.path.getsize("hudnet_v3.onnx")}
    # PyTorch와 출력 일치 확인
    d = np.load("data_v3_test.npz")
    X, _ = down(d["x"][:8], d["y"][:8])
    with torch.no_grad():
        ref = net(X).numpy()
    sess = make_session("hudnet_v3.onnx", 4)
    got = sess.run(None, {"input": X.numpy()})[0]
    result["onnx"]["max_abs_diff_vs_torch"] = float(np.abs(ref - got).max())
    print("onnx", result["onnx"], flush=True)

    result["macs"] = mac_breakdown()
    print("MACs", result["macs"]["total_mmacs"], "M", flush=True)

    result["fp32"] = {"bench": [bench("hudnet_v3.onnx", 1),
                                bench("hudnet_v3.onnx", 4)],
                      "eval": evaluate("hudnet_v3.onnx")}
    print("fp32 bench", result["fp32"]["bench"], flush=True)

    q = quantize()
    result["quantize"] = q
    print("quantize", q, flush=True)
    for key in ("static_qdq", "dynamic"):
        if q.get(key, {}).get("ok"):
            f = q[key]["file"]
            q[key]["size_bytes"] = os.path.getsize(f)
            q[key]["bench"] = [bench(f, 1), bench(f, 4)]
            q[key]["eval"] = evaluate(f)
            print(key, q[key]["size_bytes"], q[key]["bench"], flush=True)

    json.dump(result, open("eval_inference.json", "w"),
              indent=1, ensure_ascii=False)
    print("saved eval_inference.json")
