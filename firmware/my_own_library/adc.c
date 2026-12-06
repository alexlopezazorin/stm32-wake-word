/**
 ******************************************************************************
 * @file           : adc.c
 * @author         : Alejandro Lopez Azorin
 * @description    : ADC1 of the STM32F401RE: 12-bit single conversions by
 *                   polling (software start), one channel at a time,
 *                   or triggered by TIM3 TRGO with the EOC interrupt.
 *                   ADCCLK = 8 MHz (PCLK2 16 MHz / 2) or 21 MHz (PCLK2 84 MHz / 4),
 *                   sampling time 480 cycles, 84 cycles when triggered.
 *                   This module owns ADC_IRQHandler.
 ******************************************************************************
 */

#include <stddef.h>
#include <stdint.h>
#include "adc.h"
#include "gpio.h"
#include "delays.h"
#include "clock.h"

#define RCC_APB2ENR  (*(volatile uint32_t*)0x40023844)

// ADC1 registers (RM 11.12, register map p. 240)
#define ADC_SR       (*(volatile uint32_t*)0x40012000)   // status
#define ADC_CR1      (*(volatile uint32_t*)0x40012004)   // control 1
#define ADC_CR2      (*(volatile uint32_t*)0x40012008)   // control 2
#define ADC_SMPR1    (*(volatile uint32_t*)0x4001200C)   // sampling time, channels 10-18
#define ADC_SMPR2    (*(volatile uint32_t*)0x40012010)   // sampling time, channels 0-9
#define ADC_SQR1     (*(volatile uint32_t*)0x4001202C)   // regular sequence length
#define ADC_SQR3     (*(volatile uint32_t*)0x40012034)   // regular sequence 1st-6th conversion
#define ADC_DR       (*(volatile uint32_t*)0x4001204C)   // data (result)
#define ADC_CCR      (*(volatile uint32_t*)0x40012304)   // common control (prescaler)

#define NVIC_ISER0   (*(volatile uint32_t*)0xE000E100)   // set-enable IRQ 0-31 (PM0214 4.3.2)

#define ADC_SAMPLING_480_CYCLES  7U   // SMPx = 111 (RM 11.12.4-11.12.5, p. 234)
#define ADC_SAMPLING_84_CYCLES   4U   // SMPx = 100
#define ADC_IRQ                  18   // ADC global interrupt
#define ADC_EXTSEL_TIM3_TRGO     8U   // EXTSEL = 1000 (RM Table 43, p. 223)
#define ADC_CLK_MAX_HZ           36000000UL   // maximum ADCCLK at VDDA 2.4 - 3.6 V (datasheet Table 66)

// Function called with every triggered sample (NULL = none)
static void (*sample_callback)(uint16_t sample);

// Sampling time: 3 bits per channel
// channels 0-9 in SMPR2 (bits channel*3), 10-18 in SMPR1 (bits (channel-10)*3)
static void adc_SetSamplingTime(adc_channel_t channel, uint32_t smp) {
    if (channel <= 9) {
        ADC_SMPR2 &= ~(7U << (channel * 3));
        ADC_SMPR2 |=  (smp << (channel * 3));
    } else {
        ADC_SMPR1 &= ~(7U << ((channel - 10) * 3));
        ADC_SMPR1 |=  (smp << ((channel - 10) * 3));
    }
}

void adc_Init(void) {
    uint32_t pclk2_hz = clock_GetPclk2Hz();   // APB2 clock (ADC1 bus)
    uint32_t divider = 2;
    uint32_t adcpre = 0;

    /* 1. Enable the clock of ADC1 (RCC_APB2ENR bit 8, ADC1EN) */
    RCC_APB2ENR |= (1U << 8);
    (void)RCC_APB2ENR; // dummy read: delay until the clock is enabled (RCC errata)

    /* 2. ADC clock prescaler: smallest divider (2, 4, 6, 8) that keeps ADCCLK <= 36 MHz.
          16 MHz / 2 = 8 MHz, 84 MHz / 4 = 21 MHz. ADCPRE code: 00 = /2, 01 = /4, 10 = /6, 11 = /8 */
    while (pclk2_hz / divider > ADC_CLK_MAX_HZ && adcpre < 3) {
        divider = divider + 2;
        adcpre = adcpre + 1;
    }
    ADC_CCR &= ~(3U << 16);
    ADC_CCR |= (adcpre << 16);

    /* 3. CR1 = 0: 12-bit resolution */
    ADC_CR1 = 0;

    /* 4. CR2 = 0: Turn the ADC off */
    ADC_CR2 = 0;

    /* 5. Regular sequence of just 1 conversion */
    ADC_SQR1 &= ~(0xFU << 20);

    /* 6. Turn the ADC on and wait 1ms, for stabilization*/
    ADC_CR2 |= (1U << 0);
    wait(1);
}

void adc_EnableChannel(adc_channel_t channel) {
    /* 1. Put the channel's pin in analog mode
    channels 0-7 = PA0-PA7, 8-9 = PB0-PB1, 10-15 = PC0-PC5 */
    if (channel <= 7) {
        gpio_InitAnalog(GPIO_PORT_A, channel);
    } else if (channel <= 9) {
        gpio_InitAnalog(GPIO_PORT_B, channel - 8);
    } else {
        gpio_InitAnalog(GPIO_PORT_C, channel - 10);
    }

    /* 2. Sampling time 480 cycles */
    adc_SetSamplingTime(channel, ADC_SAMPLING_480_CYCLES);
}

uint16_t adc_Read(adc_channel_t channel) {
    /* 1. Select the channel: 1st (and only) conversion of the sequence (SQR3 SQ1 bits 4:0) */
    ADC_SQR3 = channel;

    /* 2. Start the conversion (SWSTART bit 30, cleared by hardware when it starts) */
    ADC_CR2 |= (1U << 30);

    /* 3. Wait for the end of conversion */
    while (!(ADC_SR & (1U << 1))) {
    }

    /* 4. Read the result (bits 11:0). Reading DR also clears EOC */
    return ADC_DR & 0xFFF;
}

uint16_t adc_ReadAverage(adc_channel_t channel, uint16_t samples) {
    uint32_t sum = 0;

    if (samples == 0) {
        return adc_Read(channel);
    }

    for (uint16_t i = 0; i < samples; i++) {
        sum = sum + adc_Read(channel);
    }

    return sum / samples;
}

void adc_StartTriggered(adc_channel_t channel, void (*callback)(uint16_t sample)) {
    sample_callback = callback;

    /* 1. Select the channel: 1st (and only) conversion of the sequence (SQR3 SQ1 bits 4:0) */
    ADC_SQR3 = channel;

    /* 2. Sampling time 84 cycles: (84 + 12) / ADCCLK = 12 us at 8 MHz, 4.6 us at 21 MHz */
    adc_SetSamplingTime(channel, ADC_SAMPLING_84_CYCLES);

    /* 3. CR2: EOCS (bit 10) = 1 -> EOC after every conversion and overrun detection on.
          EXTSEL (bits 27:24) = TIM3 TRGO, EXTEN (bits 29:28) = 01 -> start on the rising edge of the trigger */
    ADC_CR2 &= ~((0xFU << 24) | (3U << 28));
    ADC_CR2 |=  (1U << 10) | (ADC_EXTSEL_TIM3_TRGO << 24) | (1U << 28);

    /* 4. Clear old flags: EOC (bit 1) and OVR (bit 5). SR flags are cleared by writing 0 */
    ADC_SR = ~((1U << 1) | (1U << 5));

    /* 5. Enable the interrupts: EOCIE (CR1 bit 5) and OVRIE (CR1 bit 26) */
    ADC_CR1 |= (1U << 5) | (1U << 26);

    /* 6. Enable the IRQ in the NVIC */
    NVIC_ISER0 = (1U << ADC_IRQ);
}

// Called by hardware (vector table in the startup file)
void ADC_IRQHandler(void) {
    /* 1. Overrun (OVR bit 5): a sample was lost and the ADC ignores the triggers until OVR is cleared.
        Clear it so the next trigger starts a conversion again */
    if (ADC_SR & (1U << 5)) {
        ADC_SR = ~(1U << 5);
    }

    /* 2. End of conversion (EOC bit 1): reading DR clears EOC */
    if (ADC_SR & (1U << 1)) {
        uint16_t sample = ADC_DR & 0xFFF;

        if (sample_callback != NULL) {
            sample_callback(sample);
        }
    }
}
