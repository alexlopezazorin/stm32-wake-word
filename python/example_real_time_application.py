import torch
import sounddevice as sd
import numpy as np
import matplotlib.pyplot as plt
import queue
import time
from model import WAKE_WORD, CLASSES, DSCNN, to_db, mel

# device configuration
if torch.cuda.is_available():
    device = "cuda"
else:
    device = "cpu"
print(f"Using device: {device}")

# Blocks recorded by the callback, waiting to be processed by the main loop (thread-safe)
audio_queue = queue.Queue()

# Circular buffer with the last 5 seconds of audio, used to plot the input and to take the window for the model
PLOT_SAMPLES = 16000 * 5
plot_buffer = np.zeros(PLOT_SAMPLES, dtype=np.float32)
plot_write_index = 0

LOOP_PAUSE_S = 0.03 # pause of each iteration of the main loop, limits the redraw to ~30 fps

# Sliding window: every HOP_SAMPLES new samples, the model classifies the last WINDOW_SAMPLES of audio (1 s, the same duration as the training clips)
WINDOW_SAMPLES = 16000
HOP_SAMPLES = 3200 # 200 ms, a hop that the STM32 can also keep up with
samples_since_last_prediction = 0

# The wake word is detected when P(WAKE_WORD) of a window is above this value.
DETECTION_THRESHOLD = 0.9

# Number of consecutive windows above the threshold to trigger a detection
CONSECUTIVE_HOPS = 2
hops_above_threshold = 0

# After a detection, the next REFRACTORY_HOPS windows are ignored (5 hops = 1 s), so the same word, which appears in several consecutive windows, is only detected once
REFRACTORY_HOPS = 5
blocked_hops = 0
detections = 0

# P(WAKE_WORD) of the windows of the last 5 seconds, to plot it
PROB_HISTORY = PLOT_SAMPLES // HOP_SAMPLES
p_wake_word_history = np.zeros(PROB_HISTORY, dtype=np.float32)

def audio_callback(indata, frames, time, status):
    """
    This function is called every time a block of audio is recorded.
    Sends the new audio block to the main loop.
    """
    new_audio = indata[:, 0].copy() # [BLOCK_SIZE, 1] -> [BLOCK_SIZE]. Copy, as sounddevice reuses indata
    audio_queue.put(new_audio)

def write_to_plot_buffer(new_audio):
    """
    Writes the new audio into the circular plot buffer, overwriting the oldest samples.
    """
    global plot_write_index

    new_audio = new_audio[-PLOT_SAMPLES:]
    indices = (plot_write_index + np.arange(len(new_audio))) % PLOT_SAMPLES
    plot_buffer[indices] = new_audio
    plot_write_index = (plot_write_index + len(new_audio)) % PLOT_SAMPLES

@torch.no_grad() # inference only, no gradients needed
def model_predicts_an_audio(audio_for_model):
    audio = to_db(mel(audio_for_model))

    audio = audio.unsqueeze(0) # add de batch dimension [1, 40, 49] -> [1, 1, 40, 49].
    audio = audio.to(device)
    output = model(audio)
    probabilities = torch.softmax(output, dim=1)

    prediction = probabilities.argmax(dim=1)
    predicted_class = CLASSES[prediction.item()]
    probability_values = probabilities.squeeze(0).cpu().numpy() # Convert the tensor to a numpy array so matplotlib can use them

    return predicted_class, probability_values


# --- Model ---
model = DSCNN(len(CLASSES)).to(device)
model.load_state_dict(torch.load("best_model.pth", map_location=device))
model.eval()


# We plot a dashboard containing:
# Left column: 3 subplots:
# 1. Audio input
# 2. P(WAKE_WORD) of every window
# 3. Window given to the model (last second)
# Right column: Model Predictions
plt.ion() # interactive mode of matplotlib, allows us to update the data being plotted in real time

fig = plt.figure(figsize=(14, 9))
gs = fig.add_gridspec(3, 2, width_ratios=[2, 1], height_ratios=[1, 1, 1])

# Left column: audio plots
ax_input = fig.add_subplot(gs[0, 0])
ax_prob = fig.add_subplot(gs[1, 0])
ax_model = fig.add_subplot(gs[2, 0])

ax_input.set_xlabel("Time (s)")
ax_input.set_ylabel("Amplitude")
ax_input.set_title("Audio input")
ax_input.set_ylim(-1, 1)
line_input, = ax_input.plot([], [])

# The last point of P(WAKE_WORD) is the newest window, so it is placed at 5 s, aligned with the end of the audio input plot
prob_time_axis = PLOT_SAMPLES / 16000 - np.arange(PROB_HISTORY)[::-1] * HOP_SAMPLES / 16000
ax_prob.set_xlabel("Time (s)")
ax_prob.set_ylabel("Probability")
ax_prob.set_title(f"P({WAKE_WORD}) of every window")
ax_prob.set_xlim(0, PLOT_SAMPLES / 16000)
ax_prob.set_ylim(0, 1.05)
ax_prob.axhline(DETECTION_THRESHOLD, color="red", linestyle="--", label="threshold")
ax_prob.legend(loc="upper left")
line_prob, = ax_prob.plot(prob_time_axis, p_wake_word_history, marker="o")

ax_model.set_xlabel("Time (s)")
ax_model.set_ylabel("Amplitude")
ax_model.set_title("Window given to the model (last second)")
ax_model.set_xlim(0, WINDOW_SAMPLES / 16000)
ax_model.set_ylim(-1, 1)
line_model, = ax_model.plot([], [])

# Right column: model predictions
ax_prediction = fig.add_subplot(gs[:, 1])

ax_prediction.set_title("MODEL PREDICTION", fontsize=16, fontweight="bold")
ax_prediction.axis("off")
prediction_text = ax_prediction.text(0.5, 0.85, "---", transform=ax_prediction.transAxes, ha="center", va="center", fontsize=36, fontweight="bold")
ax_prediction.text(0.05, 0.72, "Model confidence", transform=ax_prediction.transAxes, fontsize=13, fontweight="bold")
probability_texts = []

for i, class_name in enumerate(CLASSES):
    text = ax_prediction.text(0.05, 0.65 - i * 0.055, f"{class_name:>7}: ---", transform=ax_prediction.transAxes, fontsize=12, family="monospace")
    probability_texts.append(text)

detections_text = ax_prediction.text(0.05, 0.40, "Detections: 0", transform=ax_prediction.transAxes, fontsize=13, fontweight="bold")

plt.tight_layout()
plt.show()


with sd.InputStream(samplerate=16000, channels=1, blocksize=1024, dtype="float32", callback=audio_callback):

    while True:
        # Take all the blocks recorded since the last iteration
        new_blocks = []
        while not audio_queue.empty():
            new_blocks.append(audio_queue.get_nowait())

        if new_blocks:
            new_audio = np.concatenate(new_blocks)
            write_to_plot_buffer(new_audio)
            samples_since_last_prediction += len(new_audio)

        # we plot the last 5 seconds of the audio, ordered from oldest to newest
        plot_audio = np.roll(plot_buffer, -plot_write_index)

        # every HOP_SAMPLES new samples, the model classifies the last second of audio
        if samples_since_last_prediction >= HOP_SAMPLES:
            samples_since_last_prediction -= HOP_SAMPLES

            window = torch.from_numpy(plot_audio[-WINDOW_SAMPLES:]).unsqueeze(0) # last second of audio, adds the num_channels dimension [16000] -> [1, 16000]
            predicted_class, output_values = model_predicts_an_audio(window)
            p_wake_word = output_values[0] # 0 = WAKE_WORD

            p_wake_word_history = np.roll(p_wake_word_history, -1) # the oldest value goes to the end and is overwritten by the newest
            p_wake_word_history[-1] = p_wake_word

            # Detection: P(WAKE_WORD) above the threshold in CONSECUTIVE_HOPS consecutive windows, and not blocked by a previous detection
            if blocked_hops > 0:
                blocked_hops -= 1
                if blocked_hops == 0:
                    prediction_text.set_text("---")
            elif p_wake_word >= DETECTION_THRESHOLD:
                hops_above_threshold += 1
                if hops_above_threshold == CONSECUTIVE_HOPS:
                    detections += 1
                    blocked_hops = REFRACTORY_HOPS
                    hops_above_threshold = 0
                    prediction_text.set_text(WAKE_WORD.upper())
                    detections_text.set_text(f"Detections: {detections}")
                    print(f"Wake word detected! P({WAKE_WORD}) = {p_wake_word:.2f} | total detections: {detections}")
            else:
                hops_above_threshold = 0

            for i, value in enumerate(output_values):
                probability_texts[i].set_text(f"{CLASSES[i]:>7}: {value * 100:6.2f}%")

            # update plot of P(WAKE_WORD) and of the window given to the model
            line_prob.set_ydata(p_wake_word_history)
            line_model.set_data(np.arange(WINDOW_SAMPLES) / 16000, window.squeeze(0).numpy())


        # update plot of original audio
        time_axis = np.arange(len(plot_audio)) / 16000
        line_input.set_data(time_axis, plot_audio)
        ax_input.set_xlim(0, max(5, len(plot_audio) / 16000))

        # refresh the plot
        fig.canvas.draw()
        fig.canvas.flush_events()

        # short pause so the loop doesn't use a whole CPU core. The audio keeps arriving in the queue meanwhile
        time.sleep(LOOP_PAUSE_S)
