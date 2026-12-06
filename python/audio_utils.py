# In this file, we will define the audio processing functions.
# These functions are used in main.py, where the model is trained, so the model can be trained with different audio input types.

import torchaudio
import torch
import sounddevice as sd

def play_audio(waveform, sample_rate=16000):
    """
    Plays an audio of shape [1, num_samples] on the default speakers of the computer.
    It doesn't return to the code until the audio has finished.
    """
    sd.play(waveform[0].numpy(), sample_rate) # sounddevice needs a numpy array of shape [num_samples]
    sd.wait()                                 # blocks until the audio has finished

def wav_audio_to_tensor(file_path):
    """
    This function loads an audio .wav file, and returns it as a tensor of shape [1, 16000] (1 channel, 16000 samples).

    It's done in 5 steps:
        1. loads an audio file, which must be a .wav file.
        2. converts the audio to mono if necessary.
        3. if the audio's sampling rate is not 16000, it is resampled to 16000.
        4. if the audio's duration is not 1 second, it is converted to 1 second by padding or trimming.
        5. returns the audio as a tensor of shape [1, 16000]
    """
    
    waveform, sample_rate = torchaudio.load(file_path)
    return pcm_stream_to_tensor(waveform, sample_rate)

def wav_audio_to_tensor_without_adapting_duration(file_path):
    """
    This function does the same as wav_audio_to_tensor, but it doesn't adapt the duration of the audio to 1 second. So, it can be used by the VAD function,
    which needs to load a wav file, but doesn't need to adapt the duration of the audio to 1 second, as it is already done in the VAD function.
    """
    
    waveform, sample_rate = torchaudio.load(file_path)
    return pcm_stream_to_tensor_without_adapting_duration(waveform, sample_rate)

def pcm_stream_to_tensor_without_adapting_duration(waveform, sample_rate):
    """
        This function does the same as pcm_stream_to_tensor, but it doesn't adapt the duration of the audio to 1 second. So, it can be used by the VAD function,
        which needs to load a wav file, but doesn't need to adapt the duration of the audio to 1 second, as it is already done in the VAD function.
    """

    num_channels, num_samples = waveform.shape

    if num_channels != 1:
        waveform = waveform.mean(dim=0, keepdim=True)
        num_channels = 1

    if sample_rate != 16000:
            waveform = torchaudio.transforms.Resample(orig_freq=sample_rate, new_freq=16000)(waveform)
            sample_rate = 16000
            num_samples = waveform.shape[1]

    
    return waveform, sample_rate


def pcm_stream_to_tensor(waveform, sample_rate):
    """
    This function takes an audio as pcm stream as input, and returns it as a tensor of shape [1, 16000] (1 channel, 16000 samples).

    It's done in 4 steps:
    Steps:
        1. Converts the audio to mono if necessary.
        2. if the audio's sampling rate is not 16000, it is resampled to 16000.
        3. if the audio's duration is not 1 second, it is converted to 1 second by padding or trimming.
        4. returns the audio as a tensor of shape [1, 16000]        
    """

    waveform, sample_rate = pcm_stream_to_tensor_without_adapting_duration(waveform, sample_rate)

    num_channels, num_samples = waveform.shape

    if (num_samples != 16000):
        if (num_samples) > 16000:
            waveform = waveform[:, :16000] # this trimming technique should be improved in the future, as it can lead to loss of information of the audio as we are only keeping the first 1s of the audio
        else:
            padding = 16000 - num_samples
            padding_left = padding // 2
            padding_right = padding - padding_left
            waveform = torch.nn.functional.pad(waveform, (padding_left, padding_right))
        
        num_samples = 16000
    
    return waveform, sample_rate

