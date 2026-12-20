"""hudnet_v3.tflite -> int8 (LiteRT Quantizer, static wi8/ai8, 캘리브레이션 256장)."""
import json, os
import numpy as np
from eval_hard import down, iou_dice
import time
# convert_tflite.py는 import 시 변환을 실행하므로 bench_eval 정의만 추출해 사용
_src = open(os.path.join(os.path.dirname(os.path.abspath(__file__)),
                         "convert_tflite.py")).read()
exec(_src[_src.index("def bench_eval"):_src.index("\nif result")])

os.chdir(os.path.dirname(os.path.abspath(__file__)))

from ai_edge_litert.interpreter import Interpreter
interp = Interpreter(model_path="hudnet_v3.tflite")
interp.allocate_tensors()
inp = interp.get_input_details()[0]
print("input", inp["name"], inp["shape"], inp["dtype"], flush=True)
sig = interp.get_signature_list()
print("signatures", sig, flush=True)
input_name = inp["name"].split(":")[0]
if sig and "serving_default" in sig:
    input_name = sig["serving_default"]["inputs"][0]

xs = []
for data in ("data_hard_train.npz", "data_v3_train.npz"):
    d = np.load(data)
    X, _ = down(d["x"][:128], d["y"][:128])
    xs.append(X.numpy())
calib = np.concatenate(xs)
dataset = {"serving_default": [{input_name: calib[i:i + 1]}
                               for i in range(len(calib))]}

from litert_quantizer import quantizer, recipe
qt = quantizer.Quantizer("hudnet_v3.tflite")
qt.load_quantization_recipe(recipe.static_wi8_ai8())
cal = qt.calibrate(dataset)
res = qt.quantize(cal)
raw = res.quantized_model
if raw is None:
    raise SystemExit("quantized model is None")
with open("hudnet_v3_int8.tflite", "wb") as f:
    f.write(bytes(raw))
out = {"ok": True, "file": "hudnet_v3_int8.tflite",
       "size_bytes": os.path.getsize("hudnet_v3_int8.tflite"),
       "method": "litert_quantizer static_wi8_ai8, calib 256"}
print(out, flush=True)
out.update(bench_eval("hudnet_v3_int8.tflite"))
# eval_tflite.json의 int8 항목 교체
prev = json.load(open("eval_tflite.json"))
prev["int8"] = out
json.dump(prev, open("eval_tflite.json", "w"), indent=1, ensure_ascii=False)
print(json.dumps(out, indent=1, ensure_ascii=False))
