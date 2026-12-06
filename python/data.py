# Dataset and features, shared by main.py (training) and quantize.py (calibration + evaluation of the int8 model).
# Keeping it in a single file makes sure both of them use exactly the same splits and log-mel features, and allows quantize.py to load the splits without training the model again.

import torchaudio
import random
import glob
import os
import csv
from audio_utils import pcm_stream_to_tensor, wav_audio_to_tensor, wav_audio_to_tensor_without_adapting_duration
from model import CLASSES, WAKE_WORD, to_db, mel

UNKNOWN_FACTOR = 3 # "unknown" mixes 34 different words, so with the same size as "marvin" it would have way less samples. To compensate, we give it an UNKNOWN_FACTOR.

# Background noise files, used to create the "silence" samples.
NOISE_DIR = "./data/SpeechCommands/speech_commands_v0.02/_background_noise_"
# Our own recordings of background noise with the laptop microphone, so the model learns the noise of a real microphone.
MY_NOISE_DIR = "./data/my_noise"

# "Hard fakes": clips of words that sound like "marvin" (marfil, martín, monday...) from the MSWC dataset, downloaded with get_hard_fakes.py. They are added to "unknown".
# Clips in "./data/hard_fakes/<lang>/<word>/<file>.wav", and the official MSWC splits (separated by speaker) in "./data/hard_fakes/<lang>_splits.csv".
HARD_FAKES_DIR = "./data/hard_fakes"
MAX_CLIPS_PER_WORD = 200 # only for train: without it, "morning" (~2500 clips) and "garden" (~1000) would be more than half of the hard fakes

def load_hard_fakes(split, max_clips_per_word=None):
    """
    Returns a list of (waveform [1, 16000], "unknown") with the hard fakes of one MSWC split ("TRAIN", "DEV" or "TEST").
    If max_clips_per_word is given, every word keeps at most that number of clips, chosen at random.
    """
    clips = {} # {(lang, word): [paths of its .wav files in this split]}
    for csv_path in sorted(glob.glob(os.path.join(HARD_FAKES_DIR, "*_splits.csv"))):
        lang = os.path.basename(csv_path).split("_")[0] # "es_splits.csv" -> "es"
        with open(csv_path, encoding="utf-8") as f:
            for row in csv.DictReader(f):
                path = os.path.join(HARD_FAKES_DIR, lang, row["LINK"]) # LINK = "<word>/<file>.wav"
                if row["SET"] == split and os.path.exists(path):
                    clips.setdefault((lang, row["WORD"]), []).append(path)

    rng = random.Random(0) # own rng, so the shared rng of load_splits (and the "unknown" and "silence" samples) stays the same as before adding the hard fakes
    samples = []
    for key in sorted(clips):
        paths = sorted(clips[key])
        if max_clips_per_word is not None and len(paths) > max_clips_per_word:
            paths = rng.sample(paths, max_clips_per_word)
        samples += [(wav_audio_to_tensor(p)[0], WAKE_WORD if key[1] == WAKE_WORD else "unknown") for p in paths]
    return samples

# Our own recordings of the hard fakes and of WAKE_WORD with the laptop microphone, in "./data/my_words/<word>/<word>_<session>_<rep>.wav".
MY_WORDS_DIR = "./data/my_words"

def load_my_words(split):
    """
    Returns a list of (waveform [1, 16000], label) with our own recordings of one split: WAKE_WORD keeps its label and the hard fakes go to "unknown".
    The split is made by session: the last session goes to "TEST" and the rest to "TRAIN", so the test measures a recording session the model has never heard. "DEV" gets none.
    """
    paths = sorted(glob.glob(os.path.join(MY_WORDS_DIR, "*", "*.wav")))
    session = lambda p: "_".join(os.path.basename(p).split("_")[-3:-1]) # "marvin_20261115_130541_03.wav" -> "20261115_130541"
    sessions = sorted({session(p) for p in paths})
    split_sessions = {"TRAIN": sessions[:-1], "DEV": [], "TEST": sessions[-1:]}[split]
    return [(wav_audio_to_tensor(p)[0], WAKE_WORD if os.path.basename(os.path.dirname(p)) == WAKE_WORD else "unknown") for p in paths if session(p) in split_sessions]

def load_noise():
    """
    Returns a list with the background noise files, each one a waveform of shape [1, num_samples].
    """
    return [wav_audio_to_tensor_without_adapting_duration(f)[0] for f in sorted(glob.glob(os.path.join(NOISE_DIR, "*.wav"))) + sorted(glob.glob(os.path.join(MY_NOISE_DIR, "*.wav")))]

def make_silence_samples(rng, noise_waveforms, num_samples, start_fraction, end_fraction):
    """
    Creates num_samples "silence" audios of shape [1, 16000] from the background noise files.
    Each split only uses its own part of every noise file (between start_fraction and end_fraction of its duration), so the same noise is never in train and test.
    Each sample has a duration of 1 s (no zero padding: a real microphone never gives digital zeros) and a random gain from 0 to -60 dB, uniform in dB, so quiet and loud noise are equally likely.
    """
    samples = []
    for _ in range(num_samples):
        noise = rng.choice(noise_waveforms)
        part_start = int(noise.shape[1] * start_fraction)
        part_end = int(noise.shape[1] * end_fraction)

        duration = 16000
        crop_start = rng.randint(part_start, part_end - duration)
        crop = noise[:, crop_start:crop_start + duration] * 10 ** (rng.uniform(-60, 0) / 20)

        samples.append(pcm_stream_to_tensor(crop, 16000)[0])
    return samples

def build_split(rng, noise_waveforms, dataset, noise_start_fraction, noise_end_fraction, hard_fakes):
    """
    Returns a list of (waveform [1, 16000], label) for one split: all the WAKE_WORD audios, plus "unknown" and "silence" samples.
    "silence" gets the same number of samples as WAKE_WORD, and "unknown" gets UNKNOWN_FACTOR times that number, plus the hard_fakes of this split.
    """
    # get_metadata reads only the label (index 2), without loading the audio, so we only load the audios we keep (loading all of them would need ~5 GB of RAM)
    labels = [dataset.get_metadata(i)[2] for i in range(len(dataset))]
    wake_word_indices = [i for i, label in enumerate(labels) if label == WAKE_WORD]
    other_indices = [i for i, label in enumerate(labels) if label != WAKE_WORD]

    unknown_indices = rng.sample(other_indices, min(UNKNOWN_FACTOR * len(wake_word_indices), len(other_indices)))

    def load(i):
        waveform, sample_rate = dataset[i][:2]
        return pcm_stream_to_tensor(waveform, sample_rate)[0]

    wake_word = [(load(i), WAKE_WORD) for i in wake_word_indices]
    unknown = [(load(i), "unknown") for i in unknown_indices]
    silence = [(x, "silence") for x in make_silence_samples(rng, noise_waveforms, len(wake_word_indices), noise_start_fraction, noise_end_fraction)]

    return wake_word + unknown + hard_fakes + silence

def load_splits():
    """
    Returns train_set, val_set, test_set, each one a list of (waveform [1, 16000], label).
    The 3 splits share the same rng and are always built in the same order (train, val, test), so the "unknown" and "silence" samples are the same in every run and in every script.
    """
    rng = random.Random(0) # fixed seed, so the "unknown" and "silence" samples are the same in every run

    # dataset - we will work with torchaudio.datasets.SPEECHCOMMANDS, this is a dataset of 1 s clips of spoken words such as "yes", "no", "up", "down", etc.
    # The dataset has 35 words, and one of them is "marvin", which is the wake word of this project.
    # Each sample returned by the dataset is: (waveform, sample_rate, label, speaker_id, utterance_number)
    train_set = torchaudio.datasets.SPEECHCOMMANDS(root="./data", download=True, subset="training")
    test_set = torchaudio.datasets.SPEECHCOMMANDS(root="./data", download=True, subset="testing")
    val_set = torchaudio.datasets.SPEECHCOMMANDS(root="./data", download=True, subset="validation")

    noise_waveforms = load_noise()

    # Some of the audios are shorter than 1 s (e.g. 0.73 s), so build_split uses "pcm_stream_to_tensor" to pad them to (1, 16000).
    # The noise files are split by time: first 80% for training (0-0.8), next 10% for validation(0.8-0.9), and last 10% for testing(0.9-1).
    # The hard fakes use the official MSWC splits (TRAIN / DEV / TEST), and only train is limited to MAX_CLIPS_PER_WORD per word.
    train_set = build_split(rng, noise_waveforms, train_set, 0.0, 0.8, load_hard_fakes("TRAIN", MAX_CLIPS_PER_WORD) + load_my_words("TRAIN"))
    val_set = build_split(rng, noise_waveforms, val_set, 0.8, 0.9, load_hard_fakes("DEV") + load_my_words("DEV"))
    test_set = build_split(rng, noise_waveforms, test_set, 0.9, 1.0, load_hard_fakes("TEST") + load_my_words("TEST"))

    return train_set, val_set, test_set

def to_features(split):
    """
    Converts a split of (waveform [1, 16000], label) into a list of (log-mel spectrogram [1, 40, 49], class index), which is what the model receives ('0' = WAKE_WORD, '1' = unknown, '2' = silence).
    """
    return [(to_db(mel(x[0])), CLASSES.index(x[1])) for x in split]

