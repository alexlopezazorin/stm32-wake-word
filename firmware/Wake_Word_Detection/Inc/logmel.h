/**
   ******************************************************************************
   * @file           : logmel.h
   * @author         : Alejandro Lopez Azorin
   * @description    : log-mel spectrogram of the wake word model, the same as model.py
   *                   (Hann window, real FFT 512, power, 40 mel filters, dB)
   *                   and quantization to the int8 input of the network
   ******************************************************************************
   */

  #ifndef LOGMEL_H
  #define LOGMEL_H

  #include <stdbool.h>
  #include <stdint.h>
  #include "logmel_tables.h"

  // Prepares the FFT. Returns false if CMSIS-DSP has no tables for LOGMEL_FFT_SIZE
  bool logmel_Init(void);

  // One frame: LOGMEL_FFT_SIZE audio samples -> LOGMEL_NUM_MELS values in dB
  void logmel_ComputeFrame(const int16_t *samples, float *mel_db);

  // dB -> int8 input of the network
  int8_t logmel_Quantize(float db);

  #endif /* LOGMEL_H */
