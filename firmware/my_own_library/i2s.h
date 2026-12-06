/**
 ******************************************************************************
 * @file           : i2s.h
 * @author         : Alejandro Lopez Azorin
 * @description    : I2S2 (SPI2) as master receiver for an I2S MEMS microphone
 *                   (ICS-43434): Philips standard, 24-bit data in 32-bit slots,
 *                   16 kHz from the PLLI2S. Pins: CK PB10 (D6), WS PB12, SD PB15
 ******************************************************************************
 */

#ifndef I2S_H
#define I2S_H

#include <stdint.h>

#define I2S_SAMPLE_RATE_HZ  16000

// Starts the PLLI2S and I2S2: from now on SCK and WS run continuously
void i2s2_Init(void);

// Blocking: waits for the start of a left slot and reads 'count' consecutive left-channel samples
// (24-bit signed, -8388608 to 8388607). The right slot is ignored
void i2s2_ReadSamples(int32_t *samples, uint32_t count);

#define I2S_DMA_BLOCK_SAMPLES  160 // samples per callback = 10 ms

// Continuous capture with DMA (DMA1 stream 3). Every 10 ms, from the interrupt, 'callback' receives
// I2S_DMA_BLOCK_SAMPLES left-channel samples (24-bit signed). Call after i2s2_Init, instead of ReadSamples
void i2s2_StartDma(void (*callback)(const int32_t *samples, uint32_t count));

#endif
