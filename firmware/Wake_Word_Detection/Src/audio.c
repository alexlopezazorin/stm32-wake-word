/**
   ******************************************************************************
   * @file           : audio.c
   * @author         : Alejandro Lopez Azorin
   * @description    : continuous audio capture of the ICS-43434 I2S microphone into a
   *                   ring buffer, read in hops of 320 int16 samples with a fixed gain
   ******************************************************************************
   */

  #include "audio.h"
  #include "i2s.h"

  // 512 ms of audio. Power of 2, so (count % RING_SIZE) stays correct when the counters wrap
  #define RING_SIZE   8192U

  // 24-bit -> int16: >> 8 keeps the level, >> 6 adds +12 dB to match the level of the training audio
  #define GAIN_SHIFT  6

  static volatile int16_t ring[RING_SIZE];
  static volatile uint32_t written_count = 0; // written only by the interrupt
  static uint32_t read_count = 0;             // written only by main
  static uint32_t overruns = 0;

  // Called by the DMA interrupt every 10 ms. If main is too slow, the oldest samples are overwritten
  static void SaveBlock(const int32_t *samples, uint32_t count) {
      for (uint32_t i = 0; i < count; i++) {
          int32_t value = samples[i] >> GAIN_SHIFT;
          if (value > 32767) {
              value = 32767;
          } else if (value < -32768) {
              value = -32768;
          }
          ring[(written_count + i) % RING_SIZE] = (int16_t)value;
      }
      written_count = written_count + count;
  }

  void audio_Start(void) {
      i2s2_Init();
      i2s2_StartDma(SaveBlock);
  }

  bool audio_ReadHop(int16_t *hop) {
      uint32_t available = written_count - read_count; // correct even after the counters wrap

      // 1. The interrupt is overwriting samples that were not read: skip to the newest audio
      if (available > RING_SIZE - AUDIO_HOP_SIZE) {
          overruns++;
          read_count = written_count;
          return false;
      }

      // 2. Not a whole hop yet
      if (available < AUDIO_HOP_SIZE) {
          return false;
      }

      // 3. Copy the hop
      for (uint32_t i = 0; i < AUDIO_HOP_SIZE; i++) {
          hop[i] = ring[(read_count + i) % RING_SIZE];
      }

      read_count = read_count + AUDIO_HOP_SIZE;
      return true;
  }

  uint32_t audio_GetOverruns(void) {
      return overruns;
  }
