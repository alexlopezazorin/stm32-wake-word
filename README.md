# Wake Word Detection on an STM32F401RE

Detection of the wake word **"marvin"** running entirely on a **NUCLEO-F401RE** (Cortex-M4F, 84 MHz, 512 KB flash, 96 KB RAM). An I2S MEMS microphone captures the audio continuously, the board computes a log-mel spectrogram and every 200 ms an int8 DS-CNN classifies the last second of audio. When "marvin" is detected, a pair of animated eyes opens on an OLED display. No PC, no cloud: everything runs on the microcontroller.

The firmware is **bare-metal**: no HAL and no CubeMX-generated code. Every peripheral (clock tree, GPIO, UART, I2C, I2S, DMA, timers…) is driven through its registers by my own library, [`firmware/my_own_library`](firmware/my_own_library).




https://github.com/user-attachments/assets/9f8a8380-9384-46ae-a6d8-fbc0bb69e48f




![Project](docs/images/project.jpeg)

## Results

| | |
|---|---|
| Wake word | **marvin** |
| Classes | 3: `marvin`, `unknown` (any other word), `silence` |
| Model | DS-CNN, ~21k parameters, int8 (weights 22 KB flash, activations 40 KB RAM) |
| Test accuracy (fp32, 1800 clips) | **97.3 %** |
| `marvin` detected (recall, isolated 1 s clips) | **88.5 %** (185 / 209) |
| Other words predicted as `marvin` | **1.0 %** (16 / 1591) |
| False alarms on continuous speech (LibriSpeech, 15.9 h) | **4.52 per hour** |
| Inference | one 1 s window every **200 ms**, at 84 MHz |

The test set mixes Speech Commands, the "hard fakes" of MSWC (words that sound like *marvin*) and a recording session of my own voice that the model never heard during training.

The **false alarms per hour** are measured with [`false_alarms_librispeech.py`](python/false_alarms_librispeech.py): the model listens to ~16 h of audiobooks (LibriSpeech `dev-clean`, `dev-other`, `test-clean`) and every wrong detection is counted as a false alarm.

| OLED | ICS-43434 microphone |
|---|---|
| ![OLED](docs/images/OLED_screen.jpeg) | ![ICS-43434 microphone](docs/images/ICS43434_microphone.jpeg) |

## How it works

```mermaid
flowchart LR
    A[ICS-43434<br/>I2S mic] -->|"24-bit, 16 kHz<br/>I2S2 + DMA"| B[Ring buffer<br/>int16, +12 dB gain]
    B -->|20 ms hops| C[Log-mel column<br/>CMSIS-DSP FFT]
    C --> D[Circular spectrogram<br/>40 × 49 = last 1 s]
    D -->|"every 200 ms, int8"| E[DS-CNN<br/>X-CUBE-AI runtime]
    E --> F["Softmax<br/>P(marvin) ≥ 90 %<br/>in 2 windows in a row"]
    F --> G[Robot eyes on OLED<br/>+ UART]
```

### 1. Audio capture: I2S + DMA

The ICS-43434 has its own ADC and sends 24-bit samples over I2S. The STM32 is the I2S master:

- **Clock**: Configured exactly for **16 kHz**.
- **DMA** reads audio in circular mode into a ping-pong buffer. Every 10 ms (half-transfer / transfer-complete interrupt) the samples are converted from 24-bit to int16 and saved in a 512 ms ring buffer with a fixed of **12dB**.
- The main loop reads the ring buffer in **20 ms hops**.

### 2. Streaming log-mel spectrogram

Same parameters as in the python training: FFT 512, Hann window 512, hop 320, 40 mel bins, `center=False`. Instead of recomputing the whole second every time, the board computes **one new column per 20 ms hop** from the last 512 samples and rewrites the oldest column of a circular spectrogram:

- Hann window and a sparse mel filterbank exported from Python ([`export_logmel_tables.py`](python/export_logmel_tables.py)) to `logmel_tables.h`.
- Each column is quantized to int8 with the scale and zero point of the network input, so the circular buffer is only 40 × 49 bytes.

### 3. Neural network

A **DS-CNN** (from *Hello Edge*, Zhang et al., 2017), small enough for the F401:

```
Input [1, 40, 49]  (40 mel bins × 49 frames)
 → Conv 5×3, stride 2, 64 ch + BN + ReLU      → [64, 20, 25]
 → DS block (depthwise 3×3 + pointwise 1×1), stride 2 → [64, 10, 13]
 → 3 × DS block                                 → [64, 10, 13]
 → Global average pooling → Linear(64, 3)
```

~21k parameters, 2.9 M MACs. It is trained in PyTorch with:

- `marvin`: the "marvin" clips of [Google Speech Commands v0.02](https://arxiv.org/abs/1804.03209), plus my own recordings.
- `unknown`: a sample of the other 34 Speech Commands words, plus **hard fakes**: words that sound like *marvin* in Spanish and English (*mar, martín, marta, marcos, mario, marfil, martes, jardín, fermín, morning, garden, martin, monday, kevin, calvin*), taken from the [Multilingual Spoken Words Corpus](https://mlcommons.org/datasets/multilingual-spoken-words/) and recorded with my own voice in several sessions ([`python/data/my_words`](python/data/my_words)).
- `silence`: 1 s slices of background noise (Speech Commands and recordings of my room, [`python/data/my_noise`](python/data/my_noise)) with a random gain from 0 to −60 dB.
- Data augmentation (time shift and background noise), class weights for the imbalance and a learning rate scheduler.

Then it is exported to ONNX, quantized to int8 with ONNX Runtime (static, per-channel, 500 calibration clips), and converted to C with **X-CUBE-AI** / ST Edge AI.


### 4. Robot eyes

The SSD1306 OLED shows a pair of animated robot eyes ([`eyes.c`](firmware/my_own_library/eyes.c), shapes and timings inspired by RobotEye by fonzu, MIT): they are closed while the board listens, and open with a smooth transition and automatic blinking when "marvin" is detected.


## UART console output

Besides the OLED, the board prints its activity on the UART (115200 baud, ST-LINK virtual COM port).

It prints one line per detection and a summary every minute:

```
MARVIN detected #1 | P 95 %
MARVIN detected #2 | P 100 %
MARVIN detected #3 | P 98 %
MARVIN detected #4 | P 99 %
60 s | detections 4 | max P(marvin) 100 % | overruns 0
```

| Field | Meaning |
|---|---|
| `MARVIN detected #3` | A detection, and the number of detections since start-up. |
| `P 98 %` | P(marvin) of the window that completed the detection. |
| `60 s \| detections 4` | Summary of the last minute of listening (300 windows) and total detections. |
| `max P(marvin) 100 %` | Highest P(marvin) of the last minute. Useful to see how close the model got to a false alarm. |
| `overruns 0` | Number of times the main loop was too slow and audio in the ring buffer was overwritten before being read. It stays at 0: no audio is lost. |

## Hardware

![Circuit](docs/images/circuit_from_top.jpeg)

| Part | Connection |
|---|---|
| NUCLEO-F401RE | USB to the PC (power, programming, UART console at 115200 baud) |
| ICS-43434 I2S microphone | 3V → 3V3, GND → GND, BCLK → **PB10** (D6), LRCL → **PB12 (CN10-16)**, DOUT → **PB15 (CN10-26)**, SEL → GND |
| SSD1306 OLED 128×64, I2C (0x3C) | VCC → 3V3, GND → GND, SCL → **PB8** (D15), SDA → **PB9** (D14) |
PB12 and PB15 are on the morpho connector CN10 (pins 16 and 26).

## Repository structure

```
.
├── firmware/
│   ├── Wake_Word_Detection/   # STM32CubeIDE project (bare-metal)
│   │   ├── Src/               # main.c (sliding window + detection), audio.c (I2S capture), logmel.c, network*.c (X-CUBE-AI)
│   │   ├── Inc/               # headers + test input exported from Python (test_input.h)
│   │   ├── AI/                # X-CUBE-AI runtime library (ST license)
│   │   └── CMSIS_DSP/         # FFT sources from Arm CMSIS-DSP + tables exported from Python (logmel_tables.h, test_audio.h)
│   └── my_own_library/        # register-level drivers: clock, gpio, uart, i2c, i2s, dma, adc, timer, ssd1306, eyes…
├── python/
│   ├── data.py                # datasets, splits, log-mel (shared by every script)
│   ├── model.py               # DS-CNN, classes, log-mel parameters
│   ├── main.py                # training + evaluation
│   ├── get_hard_fakes.py      # downloads the hard fakes from MSWC
│   ├── false_alarms_librispeech.py  # false alarms per hour on LibriSpeech
│   ├── export.py              # PyTorch → ONNX
│   ├── quantize.py            # ONNX fp32 → int8 + accuracy check
│   ├── export_logmel_tables.py  # Hann window + mel filterbank → logmel_tables.h
│   ├── export_test_input.py     # initial test vectors → test_input.h, test_audio.h
│   ├── audio_utils.py, example_real_time_application.py  # real-time demo on the PC
│   ├── best_model.pth, model_fp32.onnx, model_int8.onnx
│   ├── data/                  # my own recordings: my_words/ (marvin + hard fakes), my_noise/ (room noise)
│   └── evaluation/
└── docs/                      # photos and demo video
```

## How to reproduce

### Firmware

You need [STM32CubeIDE](https://www.st.com/en/development-tools/stm32cubeide.html) (tested with 2.2.0) and the hardware above.

1. Clone the repository.
2. In STM32CubeIDE: **File → Import → General → Existing Projects into Workspace**, then select `firmware/Wake_Word_Detection`. Leave **"Copy projects into workspace" unchecked**, the project uses `firmware/my_own_library` through a relative path.
3. Build (Debug configuration) and run it on the board.
4. Open a serial terminal at 115200 baud. You will see the two self-tests, then the board starts listening. Say "marvin".

The int8 model is already converted to C (`network*.c`), so you don't need X-CUBE-AI to build.

### Python (training and export)

> **Not needed to run the project on the board.** The `firmware` folder already contains everything the board needs: the trained and int8-quantized network converted to C (`network*.c`), the log-mel tables (`logmel_tables.h`) and the self-test vectors (`test_input.h`, `test_audio.h`). The Python part is only useful if you want to retrain the model or change something in it (wake word, architecture, log-mel parameters…).

Python 3.12. Install the dependencies:

```bash
cd python
pip install -r requirements.txt
```

`requirements.txt` installs the CPU version of PyTorch. To train on an NVIDIA GPU, install `torch` and `torchaudio` from the [PyTorch index](https://pytorch.org/get-started/locally/) first.

Run every script from the `python/` folder:

| Step | Command | Output |
|---|---|---|
| Download the hard fakes from MSWC (streams the Spanish and English archives, only the needed clips are saved) | `python get_hard_fakes.py` | `data/hard_fakes/` |
| Train (downloads Speech Commands, ~2.4 GB, the first time) | `python main.py` | `best_model.pth`, `evaluation/` |
| False alarms per hour (downloads 3 LibriSpeech subsets, ~1 GB, the first time) | `python false_alarms_librispeech.py` | false alarms per hour |
| Export to ONNX | `python export.py` | `model_fp32.onnx` |
| Quantize to int8 | `python quantize.py` | `model_int8.onnx` |
| Log-mel tables for the MCU | `python export_logmel_tables.py` | `logmel_tables.h` |
| Golden test vectors | `python export_test_input.py` | `test_input.h`, `test_audio.h` |
| Real-time demo on the PC | `python example_real_time_application.py` | live plot of P(marvin) with the PC microphone |

The recordings in `data/my_words` and `data/my_noise` are of my voice and my room. The model trains without them, but it will generalize worse to your own voice and microphone: recording a few sessions of your own (1 s clips of "marvin" and of the hard fakes) helps a lot.

After retraining:

1. Convert `model_int8.onnx` to C with X-CUBE-AI (STM32CubeMX or ST Edge AI Developer Cloud).
2. Replace the `network*` files in the firmware.
3. Copy the generated `.h` files to the firmware (`test_input.h` to `Inc/`, `logmel_tables.h` and `test_audio.h` to `CMSIS_DSP/Inc/`).

## Limitations and future work

- **False alarms on continuous speech (4.52 per hour).** The `unknown` class is made of isolated 1 s words, so the model has never seen continuous speech, where most windows contain cut words and joined syllables. Adding random 1 s slices of continuous speech (e.g. LibriSpeech `train-clean-100`) to `unknown` should reduce them a lot.
- **Recall measured on isolated clips.** The 88.5 % recall is measured on centred 1 s clips, not with the sliding window on continuous speech.

## Licenses

- My code (`firmware/my_own_library`, `python/` and the firmware sources I wrote): [MIT](LICENSE).
- `firmware/Wake_Word_Detection/AI/` and the generated `network*` files: X-CUBE-AI, © STMicroelectronics, under its own license ([`AI/LICENSE.txt`](firmware/Wake_Word_Detection/AI/LICENSE.txt)). It may only be used on ST microcontrollers.
- `syscalls.c`, `sysmem.c`, startup file and linker scripts: STM32CubeIDE templates, © STMicroelectronics (license in each file header).
- `firmware/Wake_Word_Detection/CMSIS_DSP/`: © Arm Limited, Apache License 2.0.
- Datasets: Google Speech Commands v0.02 (CC BY 4.0), Multilingual Spoken Words Corpus (CC BY 4.0), LibriSpeech (CC BY 4.0, only used for evaluation).
