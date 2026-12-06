/**
 ******************************************************************************
 * @file           : i2s.c
 * @author         : Alejandro Lopez Azorin
 * @description    : I2S2 (SPI2) as master receiver for an I2S MEMS microphone
 *                   (ICS-43434): Philips standard, 24-bit data in 32-bit slots,
 *                   16 kHz from the PLLI2S. Reception by polling or by DMA
 ******************************************************************************
 */

#include <stdint.h>
#include "i2s.h"
#include "gpio.h"
#include "dma.h"

#define RCC_CR           (*(volatile uint32_t*)0x40023800)
#define RCC_CFGR         (*(volatile uint32_t*)0x40023808)
#define RCC_APB1ENR      (*(volatile uint32_t*)0x40023840)
#define RCC_PLLI2SCFGR   (*(volatile uint32_t*)0x40023884)

// SPI2 / I2S2 registers, base 0x40003800
#define SPI2_CR2         (*(volatile uint32_t*)0x40003804)
#define SPI2_SR          (*(volatile uint32_t*)0x40003808)
#define SPI2_DR          (*(volatile uint32_t*)0x4000380C)
#define SPI2_I2SCFGR     (*(volatile uint32_t*)0x4000381C)
#define SPI2_I2SPR       (*(volatile uint32_t*)0x40003820)

// 16 kHz with 32-bit slots, exact (RM Table 91, p. 594):
// PLLI2S input 1 MHz (HSI / PLLM 16) x 256 = 256 MHz VCO, / 2 = 128 MHz I2SCLK,
// fs = 128 MHz / (64 * (2 * 62 + 1)) = 16000 Hz
#define PLLI2S_N         256U
#define PLLI2S_R         2U
#define I2S_DIV          62U
#define I2S_ODD          1U

#define I2S_PINS_AF      5U


static void i2s2_InitPllI2S(void) {
    /* 1. I2S clock source = PLLI2S (I2SSRC = 0) */
    RCC_CFGR &= ~(1U << 23);

    /* 2. PLLI2S off, factors N and R (only written while the PLLI2S is off) */
    RCC_CR &= ~(1U << 26); // PLLI2SON
    while (RCC_CR & (1U << 27)) {} // PLLI2SRDY

    RCC_PLLI2SCFGR &= ~((0x1FFU << 6) | (7U << 28));
    RCC_PLLI2SCFGR |= (PLLI2S_N << 6) | (PLLI2S_R << 28);

    /* 3. PLLI2S on and wait until it is locked */
    RCC_CR |= (1U << 26);
    while ((RCC_CR & (1U << 27)) == 0) {}
}

void i2s2_Init(void) {
    /* 1. Clock of the I2S */
    i2s2_InitPllI2S();

    /* 2. Pins: CK PB10, WS PB12, SD PB15, all AF5 */
    gpio_InitAlternate(GPIO_PORT_B, 10, I2S_PINS_AF);
    gpio_InitAlternate(GPIO_PORT_B, 12, I2S_PINS_AF);
    gpio_InitAlternate(GPIO_PORT_B, 15, I2S_PINS_AF);

    /* 3. SPI2 bus clock */
    RCC_APB1ENR |= (1U << 14); // SPI2EN
    (void)RCC_APB1ENR;

    /* 4. Prescaler: I2SDIV, ODD, no master clock output (MCKOE = 0) */
    SPI2_I2SCFGR = 0;
    SPI2_I2SPR = (I2S_DIV << 0) | (I2S_ODD << 8);

    /* 5. I2S mode, master receive (11), Philips (00), clock low at rest (CKPOL 0),
          24-bit data (01) -> channel length forced to 32 bits */
    SPI2_I2SCFGR = (1U << 11) | (3U << 8) | (1U << 1);

    /* 6. Enable: SCK and WS start running */
    SPI2_I2SCFGR |= (1U << 10); // I2SE
}

// Waits for RXNE and returns the 16 bits received. 'right' = CHSIDE (which slot they belong to)
static uint16_t i2s2_ReadHalfWord(uint32_t *right) {
    while ((SPI2_SR & (1U << 0)) == 0) {} // RXNE
    *right = (SPI2_SR >> 2) & 1U; // CHSIDE, read before DR
    return (uint16_t)SPI2_DR;
}

// Each frame = 4 half-words: left high (bits 23..8), left low (bits 7..0 + 8 meaningless bits), right high, right low
void i2s2_ReadSamples(int32_t *samples, uint32_t count) {
    uint32_t right;
    uint16_t high;
    uint16_t low;

    /* 1. Clear a possible overrun from the time nobody was reading: read DR, then SR */
    (void)SPI2_DR;
    (void)SPI2_SR;

    /* 2. Synchronize: wait until a right half-word arrives, then the first left one is the high part of a sample */
    do {
        (void)i2s2_ReadHalfWord(&right);
    } while (right == 0);
    do {
        high = i2s2_ReadHalfWord(&right);
    } while (right == 1);

    for (uint32_t i = 0; i < count; i++) {
        /* 3. Rest of the frame: left low, then the right slot (discarded) */
        low = i2s2_ReadHalfWord(&right);
        (void)i2s2_ReadHalfWord(&right);
        (void)i2s2_ReadHalfWord(&right);

        /* 4. Join both parts: bit 23 of the sample ends in bit 31, so the arithmetic shift keeps the sign */
        samples[i] = (int32_t)(((uint32_t)high << 16) | low) >> 8;

        /* 5. High part of the next sample */
        if (i + 1 < count) {
            high = i2s2_ReadHalfWord(&right);
        }
    }
}

// Raw DMA buffer: 2 halves of I2S_DMA_BLOCK_SAMPLES frames, 4 half-words per frame
#define DMA_HALF_WORDS   (I2S_DMA_BLOCK_SAMPLES * 4)
static uint16_t dma_buffer[2 * DMA_HALF_WORDS];
static int32_t block[I2S_DMA_BLOCK_SAMPLES];
static void (*block_callback)(const int32_t *samples, uint32_t count);

// Called by the DMA interrupt with the half of the buffer just filled: keep the left samples only
static void i2s2_OnDmaHalf(const uint16_t *data, uint32_t count) {
    for (uint32_t i = 0; i < count / 4; i++) {
        uint16_t high = data[4 * i];
        uint16_t low = data[4 * i + 1];
        block[i] = (int32_t)(((uint32_t)high << 16) | low) >> 8;
    }
    block_callback(block, count / 4);
}

void i2s2_StartDma(void (*callback)(const int32_t *samples, uint32_t count)) {
    uint32_t right;

    block_callback = callback;

    /* 1. DMA ready and waiting for requests: SPI2_RX = DMA1 stream 3, channel 0 */
    dma1_StartCircular16(DMA1_STREAM_3, 0, (uint32_t)&SPI2_DR, dma_buffer, 2 * DMA_HALF_WORDS, i2s2_OnDmaHalf);

    /* 2. Synchronize by polling, like ReadSamples: the DMA must start exactly at a left high half-word.
          Wait for a left half-word, then the first right one (right high), then read the right low */
    (void)SPI2_DR;
    (void)SPI2_SR;
    do {
        (void)i2s2_ReadHalfWord(&right);
    } while (right == 1);
    do {
        (void)i2s2_ReadHalfWord(&right);
    } while (right == 0);
    (void)i2s2_ReadHalfWord(&right);

    /* 3. Now, before the next half-word (left high) arrives (~15 us), the SPI2 requests go to the DMA */
    SPI2_CR2 |= (1U << 0); // RXDMAEN
}
