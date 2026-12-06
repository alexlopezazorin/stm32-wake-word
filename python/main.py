import torch
from torch import nn
import matplotlib.pyplot as plt
from tqdm import tqdm
import random
from torch.utils.data import DataLoader
from data import load_noise, load_splits, to_features
from model import CLASSES, DSCNN

# device configuration
if torch.cuda.is_available():
    device = "cuda"
else:
    device = "cpu"
print(f"Using device: {device}")

if device == "cuda":
    torch.cuda.set_per_process_memory_fraction(0.7)


rng = random.Random(0) # fixed seed, so the data augmentation is the same in every run
torch.manual_seed(42) # fixed seed for PyTorch, so the initial weights of the model and the shuffle of the DataLoader are the same in every run


# ----- DATASET -----
# The splits are built in data.py, so quantize.py can load them without training the model again.
train_set, val_set, test_set = load_splits()

# we print the number of audios of each class in every split
for name, split in [("train", train_set), ("val", val_set), ("test", test_set)]:
    print(f"{name}: {len(split)} audios")
    for class_name in CLASSES:
        print(f"  {class_name:8s} {sum(1 for x in split if x[1] == class_name)}")

# --- Data augmentation ---
# AUGMENT_COPIES modified copies of every training audio are added to the training set, so the model can't just memorize the original audios:
#   - Time shift: the audio is moved up to MAX_SHIFT samples left or right (filling with zeros), so the word is not always in the same position.
#   - Background noise: with probability NOISE_PROB, a random piece of background noise with a random volume between 0 and NOISE_MAX_VOLUME is added.
# Only for training: validation and test keep the original audios.
AUGMENT_COPIES = 2
MAX_SHIFT = 1600 # 100 ms
NOISE_PROB = 0.8
NOISE_MAX_VOLUME = 0.1

noise_waveforms = load_noise()

def augment(waveform):
    """
    Returns a new waveform [1, 16000] with a random time shift and, with probability NOISE_PROB, background noise added.
    The noise is taken only from the first 80% of every noise file (the training part), so the noise of validation and test is never used in training.
    """
    out = torch.zeros_like(waveform)
    shift = rng.randint(-MAX_SHIFT, MAX_SHIFT)
    if shift >= 0:
        out[:, shift:] = waveform[:, :16000 - shift] # moved to the right, zeros at the start
    else:
        out[:, :shift] = waveform[:, -shift:] # moved to the left, zeros at the end

    if rng.random() < NOISE_PROB:
        noise = rng.choice(noise_waveforms) # choose a random noise audio
        start = rng.randint(0, int(noise.shape[1] * 0.8) - 16000) # choose a random part of the noise
        out += noise[:, start:start + 16000] * rng.uniform(0.0, NOISE_MAX_VOLUME) # add a random volume of the noise to the output
    return out


# we filter the dataset to work with the log-mel spectrogram of the waveform and the label, and we convert the label to an integer index ('0' = WAKE_WORD, '1' = unknown, '2' = silence)
train_set = to_features(train_set) + to_features([(augment(x[0]), x[1]) for _ in range(AUGMENT_COPIES) for x in train_set]) # originals + augmented copies. In total, x3 times more data
test_set = to_features(test_set)
val_set = to_features(val_set)

# we group the data into batches and we shuffle the training data to make sure the model doesn't learn the order of the data
BATCH_SIZE = 32
train_loader = DataLoader(train_set, batch_size=BATCH_SIZE, shuffle=True)
val_loader = DataLoader(val_set, batch_size=BATCH_SIZE)
test_loader = DataLoader(test_set, batch_size=BATCH_SIZE)

# --- Model ---
# DS-CNN (input [B, 1, 40, 49], output [B, num_classes])
model = DSCNN(len(CLASSES)).to(device)
print(model)
print("Parámetros:", sum(p.numel() for p in model.parameters()))

(features, label) = next(iter(train_loader))

print("Input:", features.shape)
print("Labels:", label)
print("Label type:", type(label))
print("Output:", model(features.to(device)).shape)


# --- Loss function and optimizer ---
# Class weights: weight = total / (num_classes * count), so every class contributes the same to the loss.
# Without them, "unknown" (UNKNOWN_FACTOR times bigger) would push the model to predict "unknown" too often, since there is more data in that class.
class_counts = torch.bincount(torch.tensor([y for _, y in train_set]), minlength=len(CLASSES)).float()
class_weights = class_counts.sum() / (len(CLASSES) * class_counts)
print("Class weights:", {name: round(w, 2) for name, w in zip(CLASSES, class_weights.tolist())})

criterion = nn.CrossEntropyLoss(weight=class_weights.to(device))
optimizer = torch.optim.Adam(model.parameters(), lr=1e-3)

# Learning rate scheduler: allows the learning rate (lr) to be halved every time the val loss doesn't improve for 'patience' epochs
scheduler = torch.optim.lr_scheduler.ReduceLROnPlateau(optimizer, mode="min", factor=0.5, patience=3, min_lr=1e-5)



# ---Training function ---
def train_one_epoch(model, loader):
    model.train()                      # activate training mode
    total_loss, correct, total = 0.0, 0, 0
    for x, y in tqdm(loader, desc="Train", leave=False):
        x, y = x.to(device), y.to(device)

        outputs = model(x)             # 1. forward
        loss = criterion(outputs, y)   # 2. error

        optimizer.zero_grad()          # 3. clean gradients
        loss.backward()                # 4. backward
        optimizer.step()               # 5. update weights

        total_loss += loss.item() * x.size(0)
        correct += (outputs.argmax(dim=1) == y).sum().item()
        total += x.size(0)
    return total_loss / total, correct / total

# --- Evaluation function ---
@torch.no_grad()
def evaluate(model, loader):
    model.eval() # activate evaluation mode
    total_loss, correct, total = 0.0, 0, 0
    for x, y in tqdm(loader, desc="Val", leave=False):
        x, y = x.to(device), y.to(device)
        outputs = model(x)
        loss = criterion(outputs, y)
        total_loss += loss.item() * x.size(0)
        correct += (outputs.argmax(dim=1) == y).sum().item()
        total += x.size(0)
    return total_loss / total, correct / total

# --- Main loop ---
EPOCHS = 30
history = {"train_loss": [], "val_loss": [], "train_acc": [], "val_acc": []}
best_va_loss = float("inf")

for epoch in range(EPOCHS):
    tr_loss, tr_acc = train_one_epoch(model, train_loader)
    va_loss, va_acc = evaluate(model, val_loader)
    lr = optimizer.param_groups[0]["lr"] # learning rate used in this epoch (before the scheduler changes it)
    scheduler.step(va_loss) # the scheduler checks if the val loss has improved, and halves the lr if it hasn't improved for 'patience' epochs

    history["train_loss"].append(tr_loss)
    history["val_loss"].append(va_loss)
    history["train_acc"].append(tr_acc)
    history["val_acc"].append(va_acc)
    print(f"Epoch {epoch+1:2d}/{EPOCHS} | " f"train loss {tr_loss:.3f} acc {tr_acc:.1%} | " f"val loss {va_loss:.3f} acc {va_acc:.1%} | lr {lr:.1e}")

    # --- Save best model ---
    if va_loss < best_va_loss:
        best_va_loss = va_loss
        torch.save(model.state_dict(), "best_model.pth")
        print(f"Best model saved with val loss {best_va_loss:.3f}")



# ---  Learning curves ---
fig, (ax1, ax2) = plt.subplots(1, 2, figsize=(11, 4))
ax1.plot(history["train_loss"], label="train")
ax1.plot(history["val_loss"], label="val")
ax1.set_title("Loss"); ax1.set_xlabel("Epoch"); ax1.legend()
ax2.plot(history["train_acc"], label="train")
ax2.plot(history["val_acc"], label="val")
ax2.set_title("Accuracy"); ax2.set_xlabel("Epoch"); ax2.legend()
plt.tight_layout()
plt.savefig("evaluation/performance_curves.png")
plt.show()


# --- Test + confusion matrix ---
@torch.no_grad()
def get_predictions(model, loader):
    model.eval()
    preds, targets = [], []
    for x, y in loader:
        out = model(x.to(device))
        preds.append(out.argmax(dim=1).cpu())
        targets.append(y)
    return torch.cat(preds), torch.cat(targets)

model.load_state_dict(torch.load("best_model.pth", map_location=device))
preds, targets = get_predictions(model, test_loader)
print(f"Test accuracy: {(preds == targets).float().mean():.1%}")

# Confusion matrix: rows = real class, columns = predicted class
num_classes = len(CLASSES)
cm = torch.zeros(num_classes, num_classes, dtype=torch.int)
for t, p in zip(targets, preds):
    cm[t, p] += 1

fig, ax = plt.subplots(figsize=(8, 8))
ax.imshow(cm, cmap="Blues")
ax.set_xticks(range(num_classes)); ax.set_xticklabels(CLASSES, rotation=45)
ax.set_yticks(range(num_classes)); ax.set_yticklabels(CLASSES)
ax.set_xlabel("Predicted"); ax.set_ylabel("True")
for i in range(num_classes):
    for j in range(num_classes):
        ax.text(j, i, cm[i, j].item(), ha="center", va="center",
                color="white" if cm[i, j] > cm.max() / 2 else "black", fontsize=8)
plt.tight_layout()
plt.savefig("evaluation/confusion_matrix.png")
plt.show()

# Accuracy per class
for i, name in enumerate(CLASSES):
    print(f"{name:8s} {cm[i, i].item() / cm[i].sum().item():.1%}")

