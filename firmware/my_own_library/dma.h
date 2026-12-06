/**
 ******************************************************************************
 * @file           : dma.h
 * @author         : Alejandro Lopez Azorin
 * @description    : DMA1 of the STM32F401RE: circular transfers from a peripheral
 *                   register to a buffer in RAM, 16 bits per item, with a callback
 *                   every time one half of the buffer is full (ping-pong).
 *                   This module owns the DMA1 stream interrupt handlers.
 ******************************************************************************
 */

#ifndef DMA_H
#define DMA_H

#include <stdint.h>

typedef enum {
    DMA1_STREAM_0 = 0,
    DMA1_STREAM_1 = 1,
    DMA1_STREAM_2 = 2,
    DMA1_STREAM_3 = 3,
    DMA1_STREAM_4 = 4,
    DMA1_STREAM_5 = 5,
    DMA1_STREAM_6 = 6,
    DMA1_STREAM_7 = 7
} dma_stream_t;

// Called from the interrupt with the half of the buffer that has just been filled
typedef void (*dma_callback_t)(const uint16_t *data, uint32_t count);

// Starts a circular transfer peripheral -> memory. 'channel' (0-7) = request line of the peripheral
// 'count' = number of 16-bit items of the whole buffer (even, max 65535)
void dma1_StartCircular16(dma_stream_t stream, uint8_t channel, uint32_t peripheral_address,
                          uint16_t *buffer, uint16_t count, dma_callback_t callback);

// Number of transfer errors of the stream since it was started
uint32_t dma1_GetErrors(dma_stream_t stream);

#endif
