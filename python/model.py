# This script contains everything that main.py (training) and the example scripts (inference) need to share: classes, audio transforms, the model,...
from torch import nn
import torchaudio


# The model will have 3 classes (same idea as the official Speech Commands benchmark):
#   - WAKE_WORD: "marvin", the wake word.
#   - "unknown": any of the other 34 words of speechcommands, so the model can say "this is speech, but not the wake word".
#   - "silence": background noise without speech, so the model can say "there is no word speaking here".
WAKE_WORD = "marvin"
CLASSES = [WAKE_WORD, "unknown", "silence"]

# We use the following parameters for the MelSpectrogram:
#   - n_fft=512, win_length=512: windows of 32 ms
#   - hop_length=320: one frame every 20 ms
#   - n_mels=40: 40 frequency bands
#   - center=False: no padding at the edges, so 1 s gives (16000 - 512) // 320 + 1 = 49 frames
# So every waveform [1, 16000] becomes a log-mel spectrogram [1, 40, 49].
mel = torchaudio.transforms.MelSpectrogram(sample_rate=16000, n_fft=512, win_length=512, hop_length=320, n_mels=40, center=False)
to_db = torchaudio.transforms.AmplitudeToDB()

# --- Modelo ---
# Depthwise separable block: a depthwise 3x3 conv (one filter per channel, groups=channels) followed by a pointwise 1x1 convolution that mixes the channels.
# This block is used instead of a 3x3 convolution to reduce the number of parameters and to make the model more efficient. Depthwise separable convolutions can be up to 9 times faster (9 times less parameters) than normal convolutions.
def ds_block(channels, stride=1):
    return nn.Sequential(
        nn.Conv2d(channels, channels, kernel_size=3, stride=stride, padding=1, groups=channels), # depthwise
        nn.BatchNorm2d(channels),
        nn.ReLU(),
        nn.Conv2d(channels, channels, kernel_size=1), # pointwise
        nn.BatchNorm2d(channels),
        nn.ReLU(),
    )


# DS-CNN model (from paper 'Hello Edge', Zhang et al. 2017, ARM) that takes as input the log-mel spectrogram of shape [B, 1, 40, 49] and outputs a tensor of shape [B, num_classes] with the logits for each class.
# This model has ~21k parameters, so once quantized to int8 it fits in the flash and RAM of the STM32F401RE.
class DSCNN(nn.Module):
    def __init__(self, num_classes):
        super().__init__()
        self.features = nn.Sequential(
            # Input: [B, 1, 40, 49] (BATCH_SIZE, 1, 40 mel bins, 49 time frames)

            nn.Conv2d(1, 64, kernel_size=(5, 3), stride=2, padding=(2, 1)),
            nn.BatchNorm2d(64),
            nn.ReLU(),
            # [B, 64, 20, 25]

            ds_block(64, stride=2),
            # [B, 64, 10, 13]

            ds_block(64),
            ds_block(64),
            ds_block(64),
            # [B, 64, 10, 13]

            nn.AdaptiveAvgPool2d(1),
            # [B, 64, 1, 1] -> average over frequency and time
        )
        self.classifier = nn.Sequential(
            #Input: [B, 64, 1, 1]

            nn.Flatten(),
            # [B, 64]

            nn.Linear(64, num_classes),
            #  Output: [B, num_classes]
        )

    def forward(self, x):
        x = self.features(x)
        return self.classifier(x)

