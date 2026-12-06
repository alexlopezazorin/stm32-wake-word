/**
 ******************************************************************************
 * @file           : adc.h
 * @author         : Alejandro Lopez Azorin
 * @description    : ADC1 of the STM32F401RE: 12-bit single conversions by
 *                   polling (software start), one channel at a time.
 *                   ADCCLK = PCLK2 / 2 = 8 MHz, sampling time 480 cycles
 *                   (~61.5 us per conversion)
 ******************************************************************************
 */

#ifndef ADC_H
#define ADC_H

#include <stdint.h>

#define ADC_MAX_VALUE  4095   // 12 bits: 0 .. 4095
#define ADC_VREF_MV    3300   // VREF = 3.3 V on the Nucleo

// ADC1 has 16 channels (0-15). 16 different pins that could be connected to the ADC.
typedef enum {
    ADC_CHANNEL_0  = 0,    // PA0 (Nucleo A0)
    ADC_CHANNEL_1  = 1,    // PA1 (Nucleo A1)
    ADC_CHANNEL_2  = 2,    // PA2 (Nucleo D1, used by USART2 TX, do not use)
    ADC_CHANNEL_3  = 3,    // PA3 (Nucleo D0, used by USART2 RX, do not use)
    ADC_CHANNEL_4  = 4,    // PA4 (Nucleo A2)
    ADC_CHANNEL_5  = 5,    // PA5 (Nucleo D13, LD2 LED, better not to use)
    ADC_CHANNEL_6  = 6,    // PA6 (Nucleo D12)
    ADC_CHANNEL_7  = 7,    // PA7 (Nucleo D11)
    ADC_CHANNEL_8  = 8,    // PB0 (Nucleo A3)
    ADC_CHANNEL_9  = 9,    // PB1 (Nucleo morpho CN10 pin 24)
    ADC_CHANNEL_10 = 10,   // PC0 (Nucleo A5)
    ADC_CHANNEL_11 = 11,   // PC1 (Nucleo A4)
    ADC_CHANNEL_12 = 12,   // PC2 (Nucleo morpho CN7 pin 35)
    ADC_CHANNEL_13 = 13,   // PC3 (Nucleo morpho CN7 pin 37)
    ADC_CHANNEL_14 = 14,   // PC4 (Nucleo morpho CN10 pin 34)
    ADC_CHANNEL_15 = 15    // PC5 (Nucleo morpho CN10 pin 6)
} adc_channel_t;

// Turns on ADC1.
// Call it once, after delays_Init() (the delay is need for the ADC to stabilize).
void adc_Init(void);

// Puts the channel's pin in analog mode and sets its sampling time (480 cycles).
// Call it once per channel, after adc_Init().
void adc_EnableChannel(adc_channel_t channel);

// Converts the channel from analog to digital and returns the result (0 - ADC_MAX_VALUE). Blocking (~61.5 us)
uint16_t adc_Read(adc_channel_t channel);

// Calls adc_Read 'samples' time and returns the average of readings of the channel (reduces noise)
uint16_t adc_ReadAverage(adc_channel_t channel, uint16_t samples);

// Converts the channel on every TRGO pulse of TIMER_3 and calls 'callback' with each sample (0 - ADC_MAX_VALUE).
// The callback runs inside the ADC interrupt: keep it short.
// Sets the sampling time of the channel to 84 cycles (12 us per conversion). Don't use adc_Read after this.
// Call it after adc_EnableChannel() and before timer_InitTrigger(TIMER_3, frequency_hz).
void adc_StartTriggered(adc_channel_t channel, void (*callback)(uint16_t sample));

#endif /* ADC_H */
