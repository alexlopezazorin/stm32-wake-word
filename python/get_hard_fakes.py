# Checks which of our "HARD_FAKES" words (words that sound like "marvin") are in the Multilingual Spoken Words Corpus (MSWC), and how many clips each one has.
# It downloads the MSWC metadata file which contains a dictionary {language: {word: number of clips}}.
import os
import io
import csv
import gzip
import json
import tarfile
import urllib.request
import torchaudio
from audio_utils import pcm_stream_to_tensor
from model import WAKE_WORD

METADATA_URL = "https://mswc.mlcommons-storage.org/metadata.json.gz"
METADATA_PATH = "./data/mswc/metadata.json.gz"

# List of words that sound like "marvin" (only spanish and english words by now).
HARD_FAKES = {
    "es": ["mar", "jardín", "martín", "mario", "marta", "marcos", "marfil", "martes", "fermín"],
    "en": ["morning", "garden", "martin", "monday", "kevin", "calvin"],
}

# Clips of the wake word itself, downloaded together with the hard fakes so "sounds like MSWC" doesn't always mean "unknown" for the model.
WAKE_WORD_CLIPS = {"en": [WAKE_WORD]}
WORDS = {lang: HARD_FAKES.get(lang, []) + WAKE_WORD_CLIPS.get(lang, []) for lang in HARD_FAKES | WAKE_WORD_CLIPS}

if not os.path.exists(METADATA_PATH):
    os.makedirs(os.path.dirname(METADATA_PATH), exist_ok=True)
    print(f"Downloading {METADATA_URL} ...")
    request = urllib.request.Request(METADATA_URL, headers={"User-Agent": "Mozilla/5.0"})  # the server blocks Python's default User-Agent (HTTP 403), so we use a common browser's User-Agent instead
    with urllib.request.urlopen(request) as response, open(METADATA_PATH, "wb") as f:
        f.write(response.read())

with gzip.open(METADATA_PATH, "rt", encoding="utf-8") as f:
    metadata = json.load(f)

for lang, words in WORDS.items():
    wordcounts = metadata[lang]["wordcounts"]
    print(f"\n=== {lang} ({len(wordcounts)} words in MSWC) ===")
    for word in words:
        if word in wordcounts:
            print(f"{word}: {wordcounts[word]}")

# Download of the audio clips of HARD_FAKES of the MSWC dataset by downloading the .tar.gz as a streamfrom the server and only saving the clips of our words: this way only a few MB are written to disk.
# Audios in MSCW come in .opus format, so we convert them into .wav and save them in OUT_DIR.
AUDIO_URL = "https://storage.googleapis.com/public-datasets-mswc/audio/{lang}.tar.gz"
OUT_DIR = "./data/hard_fakes" # clips saved in "./data/hard_fakes/<lang>/<word>/<file>.wav"

def ascii_only(text):
    """
    Removes the non-ASCII characters (e.g. "jardín" -> "jardn").
    Needed because the Spanish language has accented word names, which are not stored in UTF-8 inside the .tar.gz
    """
    return "".join(c for c in text if c.isascii())

class ProgressReader:
    """
    Wraps the HTTP response to print how many GB have been read so far.
    """
    def __init__(self, response):
        self.response = response
        self.total = int(response.headers["Content-Length"])
        self.read_bytes = 0
        self.next_print = 0

    def read(self, size=-1):
        data = self.response.read(size)
        self.read_bytes += len(data)
        if self.read_bytes >= self.next_print:
            print(f"  {self.read_bytes / 1e9:.2f} / {self.total / 1e9:.2f} GB", end="\r")
            self.next_print += 100_000_000
        return data

for lang, words in WORDS.items():
    wanted = {(ascii_only(word), filename): word for word in words for filename in metadata[lang]["filenames"][word]} # wanted: {(word without accents, file name): word}, with all the clips we want for this language

    # remove the clips we already have (from a previous run) from the list of wanted clips.
    wanted = {key: word for key, word in wanted.items() if not os.path.exists(os.path.join(OUT_DIR, lang, word, key[1].replace(".opus", ".wav")))}
    if not wanted:
        print(f"\n{lang}: all the clips are already downloaded")
        continue

    print(f"\n{lang}: downloading {len(wanted)} clips from {AUDIO_URL.format(lang=lang)} ...")
    request = urllib.request.Request(AUDIO_URL.format(lang=lang), headers={"User-Agent": "Mozilla/5.0"})
    with urllib.request.urlopen(request) as response:
        archive = tarfile.open(fileobj=ProgressReader(response), mode="r|gz") # "r|gz" = read as a stream (forward only), without needing the whole file
        for member in archive:
            parts = member.name.split("/") # [lang, "clips", word, file]
            if len(parts) != 4 or (ascii_only(parts[2]), parts[3]) not in wanted:
                continue
            word = wanted.pop((ascii_only(parts[2]), parts[3]))
            os.makedirs(os.path.join(OUT_DIR, lang, word), exist_ok=True)
            waveform, sample_rate = torchaudio.load(io.BytesIO(archive.extractfile(member).read()), format="opus") # [1, 48000] at 48 kHz, read from memory not from the disk
            waveform, sample_rate = pcm_stream_to_tensor(waveform, sample_rate) # [1, 16000] at 16 kHz
            torchaudio.save(os.path.join(OUT_DIR, lang, word, parts[3].replace(".opus", ".wav")), waveform, sample_rate, encoding="PCM_S", bits_per_sample=16) # save the audio as .wav 16-bit PCM
            if not wanted:
                break
    print(f"\n{lang}: done" + (f" ({len(wanted)} clips not found)" if wanted else ""))

# Download of the official MSWC splits (TRAIN / DEV / TEST), which are separated by speaker: the same person is never in two splits.
# They come in "<lang>_splits.csv" (columns SET, LINK, WORD, VALID, SPEAKER, GENDER) inside "splits/<lang>.tar.gz" (es: 106 MB, en: 778 MB).
# As with the audio, we read the .tar.gz as a stream and only save the rows of our words in "./data/hard_fakes/<lang>_splits.csv" (columns SET, LINK, WORD).
SPLITS_URL = "https://storage.googleapis.com/public-datasets-mswc/splits/{lang}.tar.gz"

for lang, words in WORDS.items():
    splits_path = os.path.join(OUT_DIR, f"{lang}_splits.csv")
    if os.path.exists(splits_path):
        print(f"\n{lang}: splits already downloaded")
        continue

    print(f"\n{lang}: downloading splits from {SPLITS_URL.format(lang=lang)} ...")
    request = urllib.request.Request(SPLITS_URL.format(lang=lang), headers={"User-Agent": "Mozilla/5.0"})
    with urllib.request.urlopen(request) as response:
        archive = tarfile.open(fileobj=ProgressReader(response), mode="r|gz")
        for member in archive:
            if member.name != f"{lang}_splits.csv":
                continue
            reader = csv.DictReader(line.decode("utf-8") for line in archive.extractfile(member)) # read line by line (the English csv is >1 GB); each row is a dictionary {"SET": ..., "LINK": ..., "WORD": ..., ...}
            rows = [(row["SET"], row["LINK"].replace(".opus", ".wav"), row["WORD"]) for row in reader if row["WORD"] in words]
            break

    os.makedirs(OUT_DIR, exist_ok=True)
    with open(splits_path, "w", newline="", encoding="utf-8") as f:
        writer = csv.writer(f)
        writer.writerow(["SET", "LINK", "WORD"])
        writer.writerows(rows)
    print(f"\n{lang}: {len(rows)} rows saved in {splits_path}")

# After downloading the clips, count the number of clips per word
for lang, words in WORDS.items():
    print(f"\n=== {lang}: clips on disk ===")
    for word in words:
        folder = os.path.join(OUT_DIR, lang, word)
        print(f"{word}: {len(os.listdir(folder)) if os.path.isdir(folder) else 0}")
    with open(os.path.join(OUT_DIR, f"{lang}_splits.csv"), encoding="utf-8") as f:
        sets = [row["SET"] for row in csv.DictReader(f)]
    print(f"splits: TRAIN {sets.count('TRAIN')}, DEV {sets.count('DEV')}, TEST {sets.count('TEST')}")
