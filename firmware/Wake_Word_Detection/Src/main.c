/**
   ******************************************************************************
   * @file           : main.c
   * @author         : Alejandro Lopez Azorin
   * @description    : Wake word detection on the STM32F401RE. Tests:
   *                   A. Network alone with the log-mel of test_input.h.
   *                   B. Whole pipeline: the log-mel of test_audio.h is computed on
   *                      the board, compared with torchaudio and with test_input.h,
   *                      and given to the network.
   *                   Then, sliding window: 1 s of audio is classified every 200 ms.
   *                   Each detection and a summary per minute are sent over UART.
   *                   The eyes open for 3 s on a detection. While they are open,
   *                   the network doesn't run.
   ******************************************************************************
   */

  #include <stdbool.h>
  #include <stdint.h>
  #include <math.h>
  #include "clock.h"
  #include "fpu.h"
  #include "delays.h"
  #include "uart.h"
  #include "dwt.h"
  #include "i2c.h"
  #include "ssd1306.h"
  #include "eyes.h"
  #include "logmel.h"
  #include "audio.h"
  #include "network.h"
  #include "network_data.h"
  #include "test_input.h"
  #include "test_audio.h"

  #define NUM_CLASSES AI_NETWORK_OUT_1_SIZE
  #define INFERENCE_HOPS  10 // one inference every 200 ms

  #define CLASS_WAKE_WORD      0
  #define DETECTION_THRESHOLD  0.9f
  #define WINDOWS_TO_DETECT    2   // consecutive windows above the threshold
  #define WINDOWS_PER_REPORT   300 // 300 = 60 s of listening

  #define EYES_OPEN_MS         3000U
  #define LISTEN_RESUME_MS     3500U // 3 s open + 0.5 s closing

  // Same order as CLASSES in model.py
  static const char *class_names[NUM_CLASSES] = { "marvin", "unknown", "silence" };

  // Intermediate results of the layers
  AI_ALIGNED(4) static ai_u8 activations[AI_NETWORK_DATA_ACTIVATIONS_SIZE];

  static ai_handle network = AI_HANDLE_NULL;
  static ai_buffer *input;
  static ai_buffer *output;
  static int8_t *input_data;
  static int8_t *output_data;
  static float output_scale; // int8 score -> float logit

  static int16_t history[LOGMEL_FFT_SIZE]; // last 512 samples
  static int8_t spectrogram[LOGMEL_NUM_MELS][LOGMEL_NUM_FRAMES]; // circular in time

  static void ErrorHandler(const char *message, ai_error error) {
      uart2_SendString(message);
      uart2_SendString(": type ");
      uart2_SendUInt(error.type);
      uart2_SendString(", code ");
      uart2_SendUInt(error.code);
      uart2_SendString("\r\n");
      while (1) {
      }
  }

  static void SendCyclesAndUs(uint32_t cycles) {
      uart2_SendUInt(cycles);
      uart2_SendString(" cycles, ");
      uart2_SendUInt(cycles / (clock_GetHclkHz() / 1000000));
      uart2_SendString(" us\r\n");
  }

  // Runs the network with what is in input_data. Returns the CPU cycles
  static uint32_t RunNetwork(void) {
      uint32_t start = dwt_GetCycles();
      ai_i32 batches = ai_network_run(network, input, output);
      uint32_t cycles = dwt_GetCycles() - start;

      if (batches != 1) {
          ErrorHandler("Network run failed", ai_network_get_error(network));
      }
      return cycles;
  }

  static void PrintScores(void) {
      bool all_equal = true;
      int best = 0;

      for (int i = 0; i < NUM_CLASSES; i++) {
          uart2_SendString(class_names[i]);
          uart2_SendString(": board ");
          uart2_SendInt(output_data[i]);
          uart2_SendString(", onnx ");
          uart2_SendInt(test_expected_output[i]);
          uart2_SendString("\r\n");

          if (output_data[i] != test_expected_output[i]) {
              all_equal = false;
          }
          if (output_data[i] > output_data[best]) {
              best = i;
          }
      }

      uart2_SendString("Predicted: ");
      uart2_SendString(class_names[best]);
      uart2_SendString("\r\nSame scores as ONNX: ");
      uart2_SendString(all_equal ? "YES" : "NO");
      uart2_SendString("\r\n");
  }

  static void TestNetworkAlone(void) {
      for (int i = 0; i < AI_NETWORK_IN_1_SIZE; i++) {
          input_data[i] = test_input[i];
      }
      uint32_t cycles = RunNetwork();

      uart2_SendString("\r\n=== A. Network alone ===\r\n");
      PrintScores();
      uart2_SendString("Network: ");
      SendCyclesAndUs(cycles);
  }

  static void TestWholePipeline(void) {
      float mel_db[LOGMEL_NUM_MELS];
      float max_db_difference = 0.0f;
      uint32_t int8_different = 0;
      uint32_t logmel_cycles = 0;

      for (int frame = 0; frame < LOGMEL_NUM_FRAMES; frame++) {
          uint32_t start = dwt_GetCycles();
          logmel_ComputeFrame(&test_audio[frame * LOGMEL_HOP], mel_db);
          logmel_cycles = logmel_cycles + (dwt_GetCycles() - start);

          for (int m = 0; m < LOGMEL_NUM_MELS; m++) {
              int index = m * LOGMEL_NUM_FRAMES + frame;

              float db_difference = mel_db[m] - test_log_mel[index];
              if (db_difference < 0.0f) {
                  db_difference = -db_difference;
              }
              if (db_difference > max_db_difference) {
                  max_db_difference = db_difference;
              }

              input_data[index] = logmel_Quantize(mel_db[m]);
              if (input_data[index] != test_input[index]) {
                  int8_different++;
              }
          }
      }

      uint32_t network_cycles = RunNetwork();

      uart2_SendString("\r\n=== B. Whole pipeline ===\r\n");
      uart2_SendString("Log-mel vs torchaudio: max difference ");
      uart2_SendFloat(max_db_difference, 6);
      uart2_SendString(" dB\r\nint8 values different: ");
      uart2_SendUInt(int8_different);
      uart2_SendString(" of ");
      uart2_SendUInt(AI_NETWORK_IN_1_SIZE);
      uart2_SendString("\r\n");
      PrintScores();
      uart2_SendString("Log-mel per frame: ");
      SendCyclesAndUs(logmel_cycles / LOGMEL_NUM_FRAMES);
      uart2_SendString("Network: ");
      SendCyclesAndUs(network_cycles);
  }

  // Softmax of the int8 scores. The zero point cancels out, because only the differences between scores matter
  static void ComputeProbabilities(float *probabilities) {
      float sum = 0.0f;
      for (int i = 0; i < NUM_CLASSES; i++) {
          probabilities[i] = expf(output_data[i] * output_scale);
          sum = sum + probabilities[i];
      }
      for (int i = 0; i < NUM_CLASSES; i++) {
          probabilities[i] = probabilities[i] / sum;
      }
  }

  // Copies the spectrogram to the network input, from the oldest column to the newest
  static void CopySpectrogramToInput(int oldest_column) {
      for (int m = 0; m < LOGMEL_NUM_MELS; m++) {
          int column = oldest_column;
          for (int frame = 0; frame < LOGMEL_NUM_FRAMES; frame++) {
              input_data[m * LOGMEL_NUM_FRAMES + frame] = spectrogram[m][column];
              column++;
              if (column == LOGMEL_NUM_FRAMES) {
                  column = 0;
              }
          }
      }
  }

  // Never returns
  static void ListenLoop(void) {
      int16_t hop[AUDIO_HOP_SIZE];
      float mel_db[LOGMEL_NUM_MELS];
      float probabilities[NUM_CLASSES];
      int oldest_column = 0;
      int columns_ready = 0;
      int hops_received = 0;
      int hops_since_inference = 0;
      int windows_above = 0;
      int windows_in_report = 0;
      uint32_t detections = 0;
      float max_probability = 0.0f;
      bool awake = false;
      uint32_t detection_time = 0;

      uart2_SendString("\r\n=== Listening ===\r\n");
      audio_Start();

      while (1) {
          eyes_Update();

          if (awake) {
              uint32_t elapsed = delays_GetMillis() - detection_time;

              if (elapsed >= EYES_OPEN_MS) {
                  eyes_SetExpression(EYES_CLOSED);
              }
              if (elapsed >= LISTEN_RESUME_MS) {
                  awake = false;
                  hops_since_inference = 0;
              }
          }

          if (!audio_ReadHop(hop)) {
              continue;
          }

          // 1. Keep the last 512 samples: 192 old + 320 new
          for (int i = 0; i < LOGMEL_FFT_SIZE - AUDIO_HOP_SIZE; i++) {
              history[i] = history[i + AUDIO_HOP_SIZE];
          }
          for (int i = 0; i < AUDIO_HOP_SIZE; i++) {
              history[LOGMEL_FFT_SIZE - AUDIO_HOP_SIZE + i] = hop[i];
          }

          // 2. The first hop doesn't fill the 512 samples yet
          hops_received++;
          if (hops_received < 2) {
              continue;
          }

          // 3. Compute the new column, it replaces the oldest one
          logmel_ComputeFrame(history, mel_db);
          for (int m = 0; m < LOGMEL_NUM_MELS; m++) {
              spectrogram[m][oldest_column] = logmel_Quantize(mel_db[m]);
          }
          oldest_column++;
          if (oldest_column == LOGMEL_NUM_FRAMES) {
              oldest_column = 0;
          }
          if (columns_ready < LOGMEL_NUM_FRAMES) {
              columns_ready++;
          }

          // 4. Every 200 ms, once there is 1 s of audio and the eyes are closed, classify it
          hops_since_inference++;
          if (awake || columns_ready < LOGMEL_NUM_FRAMES || hops_since_inference < INFERENCE_HOPS) {
              continue;
          }
          hops_since_inference = 0;

          CopySpectrogramToInput(oldest_column);
          RunNetwork();
          ComputeProbabilities(probabilities);

          float probability = probabilities[CLASS_WAKE_WORD];
          if (probability > max_probability) {
              max_probability = probability;
          }

          // 5. Detection
          if (probability >= DETECTION_THRESHOLD) {
              windows_above++;
              if (windows_above == WINDOWS_TO_DETECT) {
                  detections++;
                  windows_above = 0;
                  awake = true;
                  detection_time = delays_GetMillis();
                  eyes_SetExpression(EYES_NORMAL);

                  uart2_SendString("MARVIN detected #");
                  uart2_SendUInt(detections);
                  uart2_SendString(" | P ");
                  uart2_SendUInt((uint32_t)(probability * 100.0f + 0.5f));
                  uart2_SendString(" %\r\n");
              }
          } else {
              windows_above = 0;
          }

          // 6. Summary per minute
          windows_in_report++;
          if (windows_in_report == WINDOWS_PER_REPORT) {
              uart2_SendString("60 s | detections ");
              uart2_SendUInt(detections);
              uart2_SendString(" | max P(marvin) ");
              uart2_SendUInt((uint32_t)(max_probability * 100.0f + 0.5f));
              uart2_SendString(" % | overruns ");
              uart2_SendUInt(audio_GetOverruns());
              uart2_SendString("\r\n");

              windows_in_report = 0;
              max_probability = 0.0f;
          }
      }
  }

  int main(void) {
      clock_Init84MHz();
      fpu_Enable();
      delays_Init();
      uart2_Init();
      dwt_Init();
      i2c1_Init(I2C_SPEED_400KHZ);

      uart2_SendString("\r\nWake word detection, stage 6\r\n");

      if (!ssd1306_Init()) {
          uart2_SendString("OLED not found\r\n");
          while (1) {
          }
      }
      eyes_Init();

      if (!logmel_Init()) {
          uart2_SendString("logmel_Init failed: no CMSIS-DSP tables for this FFT size\r\n");
          while (1) {
          }
      }

      const ai_handle activation_buffers[] = { activations };
      ai_error error = ai_network_create_and_init(&network, activation_buffers, NULL);
      if (error.type != AI_ERROR_NONE) {
          ErrorHandler("Network init failed", error);
      }

      input = ai_network_inputs_get(network, NULL);
      output = ai_network_outputs_get(network, NULL);
      input_data = (int8_t *)input[0].data;
      output_data = (int8_t *)output[0].data;
      output_scale = AI_BUFFER_META_INFO_INTQ_GET_SCALE(output[0].meta_info, 0);

      TestNetworkAlone();
      TestWholePipeline();
      ListenLoop();
  }
