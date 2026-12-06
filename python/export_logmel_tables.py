# In this script, we export the constants of the log-mel spectrogram to a C header (logmel_tables.h), so the STM32 computes exactly the same features as model.py.
# The values are taken from the "mel" and "to_db" objects of model.py, not recomputed, so they are the same float32 numbers used in training.
#
# logmel_tables.h contains:
#   - the parameters (FFT size, hop, number of bins, mels and frames, amin of AmplitudeToDB)
#   - the quantization parameters of the network input (scale, zero point), read from model_int8.onnx
#   - hann_window[512]: periodic Hann window of torch.hann_window
#   - the 40 triangular mel filters in sparse form: only the non-zero weights of each filter are stored.
#     Filter m uses the bins mel_first_bin[m] .. mel_first_bin[m] + mel_num_bins[m] - 1, and its weights are mel_weights[mel_weight_start[m]] .. mel_weights[mel_weight_start[m] + mel_num_bins[m] - 1]
#
# At the end, the same algorithm as the C code is run in numpy with the exported tables and compared with torchaudio.

import numpy as np
import onnx
import torch
from onnx import numpy_helper
from model import mel, to_db

MODEL_PATH = "model_int8.onnx"
OUTPUT_PATH = "logmel_tables.h" # this file is generated, copy this file to the Inc folder of the STM32 project

NUM_SAMPLES = 16000 # 1 s of audio at 16 kHz
FFT_SIZE = mel.n_fft
HOP = mel.hop_length
NUM_BINS = FFT_SIZE // 2 + 1 # 257: bins 0 (DC) .. 256 (Nyquist) of the real FFT
NUM_MELS = mel.n_mels
NUM_FRAMES = 1 + (NUM_SAMPLES - FFT_SIZE) // HOP # 49, center=False: no padding

# --- Check that model.py uses what the C code will do ---
assert mel.spectrogram.center == False, "the C code assumes center=False"
assert mel.spectrogram.power == 2.0, "the C code computes the power re^2 + im^2"
assert to_db.stype == "power" and to_db.top_db is None and to_db.db_multiplier == 0.0, "the C code computes 10 * log10(max(x, amin))"

# --- Window and mel filters, taken from model.py ---
window = mel.spectrogram.window.numpy().astype(np.float32) # [512]
filters = mel.mel_scale.fb.numpy().astype(np.float32).T  # [257, 40] -> [40, 257]

first_bins = []
num_bins = []
weight_starts = []
weights = []
for m in range(NUM_MELS):
    non_zero = np.nonzero(filters[m])[0]
    first, last = int(non_zero[0]), int(non_zero[-1]) # a triangular filter has its non-zero weights next to each other, so storing first bin + count is enough
    assert len(non_zero) == last - first + 1, f"filter {m} is not contiguous"
    
    first_bins.append(first)
    num_bins.append(last - first + 1)
    weight_starts.append(len(weights))
    weights.extend(filters[m, first:last + 1].tolist())

print(f"Hann window: {len(window)} values, w[0] = {window[0]}, w[256] = {window[256]}, w[511] = {window[511]:.3e}")
print(f"Mel filters: {sum(num_bins)} non-zero weights of {NUM_MELS * NUM_BINS} ({sum(num_bins) * 4} bytes instead of {NUM_MELS * NUM_BINS * 4})")

# --- Quantization parameters of the network input ---
# real_value = scale * (int8_value - zero_point), from the QuantizeLinear node that has "input" as input
model = onnx.load(MODEL_PATH)
initializers = {init.name: numpy_helper.to_array(init) for init in model.graph.initializer}
quantize_node = next(node for node in model.graph.node if node.op_type == "QuantizeLinear" and node.input[0] == "input")
input_scale = float(initializers[quantize_node.input[1]])
input_zero_point = int(initializers[quantize_node.input[2]])
print(f"Input quantization: scale {input_scale:.9f}, zero point {input_zero_point}")

# --- Same algorithm as the C code, in numpy, with the exported tables ---
def logmel_like_c(waveform):
    """
    waveform [16000] float32 -> log-mel [40, 49] in dB, frame by frame, as the STM32 will do it.
    """
    result = np.zeros((NUM_MELS, NUM_FRAMES), dtype=np.float32)
    for frame in range(NUM_FRAMES):
        x = waveform[frame * HOP: frame * HOP + FFT_SIZE] * window # 1. window
        spectrum = np.fft.rfft(x) # 2. real FFT, 257 complex bins
        power = spectrum.real ** 2 + spectrum.imag ** 2 # 3. power
        for m in range(NUM_MELS): # 4. sparse mel filters
            start = weight_starts[m]
            n = num_bins[m]
            energy = np.dot(weights[start:start + n], power[first_bins[m]:first_bins[m] + n])
            result[m, frame] = 10.0 * np.log10(max(energy, to_db.amin)) # 5. dB
    return result

# random audio with the volume of speech, a test that doesn't need the dataset
torch.manual_seed(0)
waveform = (0.1 * torch.randn(1, NUM_SAMPLES)).float() # generate random audio
reference = to_db(mel(waveform))[0].numpy() # [40, 49]. This is what torchaudio will do
ours = logmel_like_c(waveform[0].numpy()) # This is what the C code will do
print(f"numpy with the tables vs torchaudio: max difference {np.abs(ours - reference).max():.6f} dB")

# --- Write the header ---
def c_float(value):
    """
    Returns a C float literal. 9 significant digits are enough to get back exactly the same float32.
    "0f" or "1f" are not valid in C, so ".0" is added when there is no decimal point or exponent.
    """
    text = f"{float(value):.9g}"
    if "." not in text and "e" not in text:
        text += ".0"
    return text + "f"

def c_floats(values, per_line):
    lines = []
    for i in range(0, len(values), per_line):
        lines.append("    " + ", ".join(c_float(v) for v in values[i:i + per_line]))
    return ",\n".join(lines)

def c_ints(values, per_line):
    lines = []
    for i in range(0, len(values), per_line):
        lines.append("    " + ", ".join(f"{v:3d}" for v in values[i:i + per_line]))
    return ",\n".join(lines)

with open(OUTPUT_PATH, "w") as f:
    f.write("/**\n")
    f.write(" ******************************************************************************\n")
    f.write(" * @file           : logmel_tables.h\n")
    f.write(" * @description    : generated by export_logmel_tables.py, do not edit.\n")
    f.write(" *                   Constants of the log-mel spectrogram of model.py (torchaudio MelSpectrogram\n")
    f.write(f" *                   n_fft {FFT_SIZE}, hop {HOP}, {NUM_MELS} mels, center=False + AmplitudeToDB) and\n")
    f.write(" *                   quantization of the network input.\n")
    f.write(" ******************************************************************************\n")
    f.write(" */\n\n")
    f.write("#ifndef LOGMEL_TABLES_H\n#define LOGMEL_TABLES_H\n\n")
    f.write("#include <stdint.h>\n\n")
    f.write(f"#define LOGMEL_NUM_SAMPLES   {NUM_SAMPLES}\n")
    f.write(f"#define LOGMEL_FFT_SIZE      {FFT_SIZE}\n")
    f.write(f"#define LOGMEL_HOP           {HOP}\n")
    f.write(f"#define LOGMEL_NUM_BINS      {NUM_BINS}\n")
    f.write(f"#define LOGMEL_NUM_MELS      {NUM_MELS}\n")
    f.write(f"#define LOGMEL_NUM_FRAMES    {NUM_FRAMES}\n")
    f.write(f"#define LOGMEL_AMIN          {c_float(to_db.amin)}\n\n")
    f.write(f"#define LOGMEL_INPUT_SCALE       {c_float(input_scale)}\n")
    f.write(f"#define LOGMEL_INPUT_ZERO_POINT  {input_zero_point}\n\n")
    f.write(f"// periodic Hann window\n")
    f.write(f"static const float hann_window[{FFT_SIZE}] = {{\n{c_floats(window, 8)}\n}};\n\n")
    f.write(f"// mel filter m: bins mel_first_bin[m] .. + mel_num_bins[m] - 1, weights from mel_weights[mel_weight_start[m]]\n")
    f.write(f"static const uint16_t mel_first_bin[{NUM_MELS}] = {{\n{c_ints(first_bins, 20)}\n}};\n\n")
    f.write(f"static const uint16_t mel_num_bins[{NUM_MELS}] = {{\n{c_ints(num_bins, 20)}\n}};\n\n")
    f.write(f"static const uint16_t mel_weight_start[{NUM_MELS}] = {{\n{c_ints(weight_starts, 20)}\n}};\n\n")
    f.write(f"static const float mel_weights[{len(weights)}] = {{\n{c_floats(weights, 8)}\n}};\n\n")
    f.write("#endif /* LOGMEL_TABLES_H */\n")

print(f"Header written to {OUTPUT_PATH}")
