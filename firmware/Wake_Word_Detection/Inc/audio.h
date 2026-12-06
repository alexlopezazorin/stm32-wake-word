/**
   ******************************************************************************
   * @file           : audio.h
   * @author         : Alejandro Lopez Azorin
   * @description    : continuous audio capture of the ICS-43434 I2S microphone into a
   *                   ring buffer, read in hops of 320 int16 samples with a fixed gain
   ******************************************************************************
   */

  #ifndef AUDIO_H
  #define AUDIO_H

  #include <stdbool.h>
  #include <stdint.h>

  #define AUDIO_HOP_SIZE  320 // 20 ms, the hop of the log-mel

  // Starts the I2S and the DMA: from now on the DMA interrupt fills the ring buffer
  void audio_Start(void);

  // If a whole hop is available, copies it to 'hop' and returns true
  bool audio_ReadHop(int16_t *hop);

  // Number of times audio was lost because the hops were not read in time
  uint32_t audio_GetOverruns(void);

  #endif /* AUDIO_H */
