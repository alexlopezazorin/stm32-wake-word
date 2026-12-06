# In this script, we measure the false alarms per hour of the wake word detector on continuous speech (LibriSpeech dataset of audiobooks).
# "marvin" never appears in the transcripts of the subsets used, so every detection is a false alarm.
# We use the same sliding window as example_real_time_application.py:
# a 1 s window every HOP_SAMPLES, detection when P(WAKE_WORD) >= DETECTION_THRESHOLD, then REFRACTORY_HOPS windows ignored.

import glob
import os
import torch
import torchaudio
from model import CLASSES, DSCNN, mel, to_db

# device configuration
if torch.cuda.is_available():
    device = "cuda"
else:
    device = "cpu"
print(f"Using device: {device}")


WINDOW_SAMPLES = 16000
HOP_SAMPLES = 3200
DETECTION_THRESHOLD = 0.9
REFRACTORY_HOPS = 5
CONSECUTIVE_HOPS = 2 # number of consecutive windws above the threshold to trigger a detection
FRAMES_PER_WINDOW = (WINDOW_SAMPLES - 512) // 320 + 1 # 49
FRAMES_PER_HOP = HOP_SAMPLES // 320 # 10

# --- Model ---
model = DSCNN(len(CLASSES)).to(device)
model.load_state_dict(torch.load("best_model.pth", map_location=device))
model.eval()

@torch.no_grad() # inference only, no gradients needed
def p_wake_word_of_file(file_path):
    """
    Returns P(WAKE_WORD) of every window of the sliding window over the file, and the duration of the file in seconds.
    """
    waveform, sample_rate = torchaudio.load(file_path) # [1, num_samples], LibriSpeech is already 16 kHz
    log_mel = to_db(mel(waveform)) # [1, 40, num_frames]

    windows = log_mel.unfold(2, FRAMES_PER_WINDOW, FRAMES_PER_HOP) # [1, 40, num_windows, 49]
    windows = windows.permute(2, 0, 1, 3) # [num_windows, 1, 40, 49]
    windows = windows.to(device)

    logits = model(windows) # [num_windows, num_classes]
    probabilities = torch.softmax(logits, dim=1) # [num_windows, num_classes]
    p_wake_word = probabilities[:, 0].cpu() # [num_windows], 0 = WAKE_WORD

    duration_seconds = waveform.shape[1] / sample_rate
    return p_wake_word, duration_seconds

def count_detections(probabilities):
    """
    Same detection logic as example_real_time_application.py. Returns the indices of the windows that trigger a detection.
    """
    detections = []
    blocked_hops = 0
    hops_above_threshold = 0
    for i, p in enumerate(probabilities):
        if blocked_hops > 0:
            blocked_hops -= 1
        elif p >= DETECTION_THRESHOLD:
            hops_above_threshold += 1
            if hops_above_threshold == CONSECUTIVE_HOPS:
                detections.append(i)
                blocked_hops = REFRACTORY_HOPS
                hops_above_threshold = 0
        else:
            hops_above_threshold = 0
    return detections

files = []
for subset in ["dev-clean", "dev-other", "test-clean"]: # ~16 h of speech never used in training
    torchaudio.datasets.LIBRISPEECH(root="./data", url=subset, download=True) # downloads and extracts the subset to ./data/LibriSpeech/<subset> only if it is not there yet
    subset_files = glob.glob(
        os.path.join("./data/LibriSpeech", subset, "**", "*.flac"),
        recursive=True,
    )
    files += sorted(subset_files)
print(f"{len(files)} files in LibriSpeech dev-clean, dev-other and test-clean subsets")

total_seconds = 0
false_alarms = 0
for file_path in files:
    probabilities, seconds = p_wake_word_of_file(file_path)
    total_seconds += seconds
    for i in count_detections(probabilities):
        false_alarms += 1

hours = total_seconds / 3600
print(f"\nTotal: {hours:.2f} h of speech, {false_alarms} false alarms -> {false_alarms / hours:.2f} false alarms per hour")
