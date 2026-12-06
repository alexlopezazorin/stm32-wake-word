# In this script, we quantize the ONNX model exported by export.py (model_fp32.onnx) from float32 to int8 (model_int8.onnx), and we evaluate both models on the test set.
# int8 is needed to fit the model in the STM32F401RE (96KB of SRAM): the RAM peak of the activations is ~136 KB in float32 and ~34 KB in int8.
#
# Every float is stored as an int8 plus a scale and a zero point per tensor (or per channel): real_value ≈ scale * (int8_value - zero_point)
#   - weights: their range is known, so their scales are computed directly from them.
#   - activations: their range depends on the input, so we run some real log-mel spectrograms through the model (calibration) to measure it.

import random
import os
import numpy as np
import onnxruntime as ort
from onnxruntime.quantization import quantize_static, quant_pre_process, CalibrationDataReader, QuantFormat, QuantType, CalibrationMethod
from data import load_splits, to_features
from model import CLASSES

NUM_CALIBRATION_SAMPLES = 500 # number of audios used for calibration, the more audios we use, the more accurate the quantization is.

# --- Data ---
# same splits and log-mel features as in main.py (script where the model was trained)
train_set, val_set, test_set = load_splits()

# calibration: random samples from train_set (never from test_set, so the evaluation is fair)
calibration_set = to_features(random.Random(0).sample(train_set, NUM_CALIBRATION_SAMPLES))
test_set = to_features(test_set)

# --- Calibration data reader ---
# quantize_static asks for the calibration inputs one by one through get_next(), until it returns None
class LogMelDataReader(CalibrationDataReader):
    def __init__(self, dataset):
        self.samples = iter(dataset)

    def get_next(self):
        sample = next(self.samples, None)
        if sample is None:
            return None
        log_mel, _ = sample
        return {"input": log_mel.unsqueeze(0).numpy()} # [1, 40, 49] -> [1, 1, 40, 49], the input name is the one given in export.py

# --- Pre-processing ---
quant_pre_process("model_fp32.onnx", "model_fp32_prep.onnx") # quant_pre_process optimizes the graph (fuses operations, adds the shape of every tensor), which is recommended before quantizing. The result is saved as model_fp32_prep.onnx

# --- Quantization ---
# QDQ format: each quantized tensor is surrounded by QuantizeLinear/DequantizeLinear nodes, it is the format recommended by ST Edge AI
# per_channel=True: one scale for each output channel of the conv weights, more precise than one scale for the whole tensor (needs opset >= 13 in torch.onnx.export in export.py)
# MinMax: the range of each activation is the min and max seen during calibration
quantize_static(
    "model_fp32_prep.onnx",
    "model_int8.onnx",
    LogMelDataReader(calibration_set),
    quant_format=QuantFormat.QDQ,
    activation_type=QuantType.QInt8,
    weight_type=QuantType.QInt8,
    per_channel=True,
    calibrate_method=CalibrationMethod.MinMax,
)
print("Model quantized to model_int8.onnx")
print(f"Size: model_fp32.onnx {os.path.getsize('model_fp32.onnx') / 1024:.1f} KB | model_int8.onnx {os.path.getsize('model_int8.onnx') / 1024:.1f} KB")

# --- Evaluation on the test set ---
def evaluate_onnx(model_path, dataset):
    """
    Runs every sample of the dataset through the ONNX model (batch of 1, like in the STM32) and returns the predictions and the targets.
    """
    session_options = ort.SessionOptions()
    session_options.graph_optimization_level = ort.GraphOptimizationLevel.ORT_DISABLE_ALL # exact QDQ math
    session = ort.InferenceSession(model_path, session_options)
    preds, targets = [], []
    for log_mel, label in dataset:
        output = session.run(None, {"input": log_mel.unsqueeze(0).numpy()})[0] # [1, num_classes]
        preds.append(output.argmax(axis=1).item())
        targets.append(label)
    return np.array(preds), np.array(targets)

fp32_preds, targets = evaluate_onnx("model_fp32.onnx", test_set)
int8_preds, _ = evaluate_onnx("model_int8.onnx", test_set) # the targets are the same in both models, since we use the same dataset

print(f"Test accuracy: fp32 {(fp32_preds == targets).mean():.1%} | int8 {(int8_preds == targets).mean():.1%}")
print(f"Predictions that change after quantizing: {(fp32_preds != int8_preds).sum()} of {len(targets)}")

# Accuracy per class
print(f"{'':8s} {'fp32':>6s} {'int8':>6s}")
for i, name in enumerate(CLASSES):
    mask = targets == i
    print(f"{name:8s} {(fp32_preds[mask] == i).mean():6.1%} {(int8_preds[mask] == i).mean():6.1%}")


false_wake_word_fp32 = ((fp32_preds == 0) & (targets != 0)).sum()
false_wake_word_int8 = ((int8_preds == 0) & (targets != 0)).sum()
print(f"False '{CLASSES[0]}': fp32 {false_wake_word_fp32} | int8 {false_wake_word_int8} of {(targets != 0).sum()}")