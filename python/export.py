# In this script, we export the model trained in main.py (best_model.pth) to ONNX, so it can be read by ST Edge AI and converted to C code for the STM32F401RE.
# best_model.pth only stores the weights (state_dict), the ONNX file stores the whole graph (layers + connections) and the weights in a single file.

import torch
import onnx
import onnxruntime as ort
import numpy as np
from model import DSCNN, CLASSES

# load the trained model on CPU
model = DSCNN(len(CLASSES))
model.load_state_dict(torch.load("best_model.pth", map_location="cpu")) # the model may have been trained on GPU, the export is done on CPU
model.eval() # BatchNorm uses its saved running mean/var, so it can be fused with the previous conv later

# example input with the exact shape the STM32 will use: one log-mel spectrogram at a time
# [1, 1, 40, 49] (batch 1, 1 channel, 40 mel bins, 49 time frames)
dummy_input = torch.randn(1, 1, 40, 49)

# --- Export to ONNX ---
# torch.onnx.export runs the model once with dummy_input and records every operation, building the graph that is saved in the .onnx file.
# opset_version=13 is the minimum that supports per-channel int8 quantization (QDQ), which we will need in the next step.
torch.onnx.export(
    model,
    dummy_input,
    "model_fp32.onnx",
    input_names=["input"],
    output_names=["logits"],
    opset_version=13,
)
print("Model exported to model_fp32.onnx")

# --- Check the ONNX file ---
# checks that the file is a valid ONNX graph (correct structure, known operators...)
onnx_model = onnx.load("model_fp32.onnx")
onnx.checker.check_model(onnx_model)
print("ONNX operators:", [node.op_type for node in onnx_model.graph.node])

# --- Compare PyTorch and ONNX outputs ---
# we run the same input through both models, the outputs must be the same (only tiny float rounding differences)
session = ort.InferenceSession("model_fp32.onnx")
onnx_output = session.run(None, {"input": dummy_input.numpy()})[0]

with torch.no_grad(): # inference only, no gradients needed
    torch_output = model(dummy_input).numpy()


print("PyTorch output:", torch_output.round(3))
print("ONNX output:   ", onnx_output.round(3))
print("Max difference:", np.abs(torch_output - onnx_output).max())
