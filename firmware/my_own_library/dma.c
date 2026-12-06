/**
 ******************************************************************************
 * @file           : dma.c
 * @author         : Alejandro Lopez Azorin
 * @description    : DMA1 of the STM32F401RE: circular transfers from a peripheral
 *                   register to a buffer in RAM, 16 bits per item, with a callback
 *                   every time one half of the buffer is full (ping-pong).
 *                   This module owns the DMA1 stream interrupt handlers.
 ******************************************************************************
 */

#include <stddef.h>
#include <stdint.h>
#include "dma.h"

#define RCC_AHB1ENR      (*(volatile uint32_t*)0x40023830)

// DMA1 registers, base 0x40026000
#define DMA1_BASE        0x40026000UL
#define DMA1_LISR        (*(volatile uint32_t*)(DMA1_BASE + 0x00))   // flags of streams 0-3
#define DMA1_HISR        (*(volatile uint32_t*)(DMA1_BASE + 0x04))   // flags of streams 4-7
#define DMA1_LIFCR       (*(volatile uint32_t*)(DMA1_BASE + 0x08))   // clear flags of streams 0-3
#define DMA1_HIFCR       (*(volatile uint32_t*)(DMA1_BASE + 0x0C))   // clear flags of streams 4-7

// Registers of one stream: 0x18 bytes apart
#define DMA1_SxCR(s)     (*(volatile uint32_t*)(DMA1_BASE + 0x10 + 0x18 * (s)))   // configuration
#define DMA1_SxNDTR(s)   (*(volatile uint32_t*)(DMA1_BASE + 0x14 + 0x18 * (s)))   // number of items
#define DMA1_SxPAR(s)    (*(volatile uint32_t*)(DMA1_BASE + 0x18 + 0x18 * (s)))   // peripheral address
#define DMA1_SxM0AR(s)   (*(volatile uint32_t*)(DMA1_BASE + 0x1C + 0x18 * (s)))   // memory address

#define NVIC_ISER(n)     (*(volatile uint32_t*)(0xE000E100 + 4 * (n)))

// Flags of a stream inside LISR/HISR (and LIFCR/HIFCR): streams 0/4 at bit 0, 1/5 at 6, 2/6 at 16, 3/7 at 22.
// From that position: FEIF +0, DMEIF +2, TEIF +3, HTIF +4, TCIF +5
static const uint8_t flag_shift[4] = {0, 6, 16, 22};
#define FLAGS_MASK       0x3DU   // the 5 flags of one stream (bit 1 is reserved)
#define FLAG_TE          (1U << 3)
#define FLAG_HT          (1U << 4)
#define FLAG_TC          (1U << 5)

// IRQ numbers of DMA1 streams 0-7 (RM Table 38)
static const uint8_t stream_irq[8] = {11, 12, 13, 14, 15, 16, 17, 47};

static dma_callback_t callbacks[8];
static uint16_t *buffers[8];
static uint32_t half_counts[8];
static volatile uint32_t errors[8];


static uint32_t dma1_ReadFlags(dma_stream_t stream) {
    uint32_t shift = flag_shift[stream % 4];
    if (stream < 4) {
        return (DMA1_LISR >> shift) & FLAGS_MASK;
    }
    return (DMA1_HISR >> shift) & FLAGS_MASK;
}

static void dma1_ClearFlags(dma_stream_t stream, uint32_t flags) {
    uint32_t shift = flag_shift[stream % 4];
    if (stream < 4) {
        DMA1_LIFCR = flags << shift;
    } else {
        DMA1_HIFCR = flags << shift;
    }
}

void dma1_StartCircular16(dma_stream_t stream, uint8_t channel, uint32_t peripheral_address,
                          uint16_t *buffer, uint16_t count, dma_callback_t callback) {
    /* 1. DMA1 clock */
    RCC_AHB1ENR |= (1U << 21); // DMA1EN
    (void)RCC_AHB1ENR;

    /* 2. The stream can only be configured while it is disabled */
    DMA1_SxCR(stream) &= ~(1U << 0); // EN
    while (DMA1_SxCR(stream) & (1U << 0)) {}
    dma1_ClearFlags(stream, FLAGS_MASK);

    /* 3. Save what the interrupt needs */
    callbacks[stream] = callback;
    buffers[stream] = buffer;
    half_counts[stream] = count / 2;
    errors[stream] = 0;

    /* 4. Addresses and number of items */
    DMA1_SxPAR(stream) = peripheral_address;
    DMA1_SxM0AR(stream) = (uint32_t)buffer;
    DMA1_SxNDTR(stream) = count;

    /* 5. Channel, 16-bit peripheral and memory (01), memory increment, circular,
          peripheral -> memory (DIR 00), interrupts transfer complete, half transfer and error.
          FIFO left in direct mode (reset value of SxFCR) */
    DMA1_SxCR(stream) = ((uint32_t)(channel & 7U) << 25)
                      | (1U << 13) | (1U << 11)
                      | (1U << 10)
                      | (1U << 8)
                      | (1U << 4) | (1U << 3) | (1U << 2);

    /* 6. NVIC, then start: from now on every request of the peripheral moves one item */
    uint8_t irq = stream_irq[stream];
    NVIC_ISER(irq / 32) = (1U << (irq % 32));
    DMA1_SxCR(stream) |= (1U << 0);
}

uint32_t dma1_GetErrors(dma_stream_t stream) {
    return errors[stream];
}

// Common part of the 8 handlers. HT = first half full, TC = second half full (and the DMA goes back to the start)
static void dma1_HandleStream(dma_stream_t stream) {
    uint32_t flags = dma1_ReadFlags(stream);
    dma1_ClearFlags(stream, flags);

    if (flags & FLAG_TE) {
        errors[stream]++;
    }
    if (callbacks[stream] == NULL) {
        return;
    }
    if (flags & FLAG_HT) {
        callbacks[stream](buffers[stream], half_counts[stream]);
    }
    if (flags & FLAG_TC) {
        callbacks[stream](buffers[stream] + half_counts[stream], half_counts[stream]);
    }
}

void DMA1_Stream0_IRQHandler(void) { dma1_HandleStream(DMA1_STREAM_0); }
void DMA1_Stream1_IRQHandler(void) { dma1_HandleStream(DMA1_STREAM_1); }
void DMA1_Stream2_IRQHandler(void) { dma1_HandleStream(DMA1_STREAM_2); }
void DMA1_Stream3_IRQHandler(void) { dma1_HandleStream(DMA1_STREAM_3); }
void DMA1_Stream4_IRQHandler(void) { dma1_HandleStream(DMA1_STREAM_4); }
void DMA1_Stream5_IRQHandler(void) { dma1_HandleStream(DMA1_STREAM_5); }
void DMA1_Stream6_IRQHandler(void) { dma1_HandleStream(DMA1_STREAM_6); }
void DMA1_Stream7_IRQHandler(void) { dma1_HandleStream(DMA1_STREAM_7); }
