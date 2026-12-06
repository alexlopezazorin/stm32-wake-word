/**
   ******************************************************************************
   * @file           : logmel.c
   * @author         : Alejandro Lopez Azorin
   * @description    : log-mel spectrogram of the wake word model, the same as model.py
   *                   (Hann window, real FFT 512, power, 40 mel filters, dB)
   *                   and quantization to the int8 input of the network
   ******************************************************************************
   */

  #include <math.h>
  #include "arm_math.h"
  #include "logmel.h"

  static arm_rfft_fast_instance_f32 fft;

  static float frame[LOGMEL_FFT_SIZE];    // input of the FFT, destroyed by it
  static float spectrum[LOGMEL_FFT_SIZE]; // packed: [Re0, Re256, Re1, Im1, ..., Re255, Im255]
  static float power[LOGMEL_NUM_BINS];    // re^2 + im^2 of the 257 bins

  bool logmel_Init(void) {
      return arm_rfft_fast_init_f32(&fft, LOGMEL_FFT_SIZE) == ARM_MATH_SUCCESS;
  }

  void logmel_ComputeFrame(const int16_t *samples, float *mel_db) {
      // 1. int16 -> float in [-1, 1) like torchaudio, and Hann window
      for (int n = 0; n < LOGMEL_FFT_SIZE; n++) {
          frame[n] = ((float)samples[n] / 32768.0f) * hann_window[n];
      }

      // 2. Real FFT (0 = forward, not normalized, like torch.stft)
      arm_rfft_fast_f32(&fft, frame, spectrum, 0);

      // 3. Power of each bin. Bins 0 and 256 are real, CMSIS-DSP stores them in spectrum[0] and spectrum[1]
      power[0] = spectrum[0] * spectrum[0];
      power[LOGMEL_NUM_BINS - 1] = spectrum[1] * spectrum[1];
      for (int k = 1; k < LOGMEL_NUM_BINS - 1; k++) {
          float re = spectrum[2 * k];
          float im = spectrum[2 * k + 1];
          power[k] = re * re + im * im;
      }

      // 4. Mel filters (only the non-zero weights) and dB
      for (int m = 0; m < LOGMEL_NUM_MELS; m++) {
          float energy = 0.0f;
          for (int i = 0; i < mel_num_bins[m]; i++) {
              energy = energy + mel_weights[mel_weight_start[m] + i] * power[mel_first_bin[m] + i];
          }
          if (energy < LOGMEL_AMIN) {
              energy = LOGMEL_AMIN;
          }
          mel_db[m] = 10.0f * log10f(energy);
      }
  }

  int8_t logmel_Quantize(float db) {
      // Same as QuantizeLinear of ONNX: round half to even (rintf), add the zero point, saturate
      float q = rintf(db / LOGMEL_INPUT_SCALE) + LOGMEL_INPUT_ZERO_POINT;

      if (q > 127.0f) {
          return 127;
      }
      if (q < -128.0f) {
          return -128;
      }
      return (int8_t)q;
  }
