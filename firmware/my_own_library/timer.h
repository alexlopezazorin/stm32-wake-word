/**
 ******************************************************************************
 * @file           : timer.h
 * @author         : Alejandro Lopez Azorin
 * @description    : general-purpose timers TIM2-TIM5 of the STM32F401RE.
 *                   In the STM32F401RE, there are also TIM9, TIM10 and TIM11,
 *                   but we don't include them for simplicity.
 *                   This module owns the handlers from TIM2_IRQHandler to
 *                   TIM5_IRQHandler: no other file may define them.
 ******************************************************************************
 */

#ifndef TIMER_H
#define TIMER_H

#include <stdint.h>
#include "gpio.h"

// The 4 timers on APB1. The value is the index used to compute their registers:
// base address = 0x40000000 + index * 0x400, RCC_APB1ENR bit = index
typedef enum {
    TIMER_2 = 0,   // 32 bits
    TIMER_3 = 1,   // 16 bits
    TIMER_4 = 2,   // 16 bits
    TIMER_5 = 3    // 32 bits
} timer_id_t;

// Starts 'timer' with an interrupt every 'period_us' microseconds.
// In every interrupt 'callback' is called (pass the function name without ()).
// period_us is 1-65536 for TIMER_3/TIMER_4 (16 bits), and 1-4294967295 for TIMER_2/TIMER_5 (32 bits).
// If we set period_us out of range, the timer doesn't start.
void timer_InitPeriodic(timer_id_t timer, uint32_t period_us, void (*callback)(void));

// Stops the timer and its interrupt.
void timer_Stop(timer_id_t timer);

typedef enum {
    TIMER_CHANNEL_1 = 0,
    TIMER_CHANNEL_2 = 1,
    TIMER_CHANNEL_3 = 2,
    TIMER_CHANNEL_4 = 3
} timer_channel_t;

// Starts PWM on 'channel' of 'timer', output on port/pin (it must be a pin of that channel), duty starts at 0.
// frequency_hz is 16-1000000 for TIMER_3/TIMER_4, and 1-1000000 for TIMER_2/TIMER_5.
// All the channels of a timer share the same frequency.
void timer_InitPwm(timer_id_t timer, timer_channel_t channel, gpio_port_t port, uint8_t pin, uint32_t frequency_hz);

// Changes the duty of a channel of a timer in per mil: 0 = always low, 500 = 50 %, 1000 = always high.
void timer_SetDuty(timer_id_t timer, timer_channel_t channel, uint16_t duty_permille);

// Changes the frequency of the timer (all its channels), keeping the duty of each channel.
void timer_SetFrequency(timer_id_t timer, uint32_t frequency_hz);

// Starts 'timer' sending a trigger pulse (TRGO) every 1/frequency_hz seconds, with no interrupt and no pin.
// Used to start ADC conversions at an exact rate (the ADC accepts TRGO only from TIMER_2 and TIMER_3).
// frequency_hz is 1-1000000 for TIMER_2/TIMER_5. For TIMER_3/TIMER_4 (16 bits) the minimum is
// timer clock / 65536: 245 Hz at 16 MHz, 1282 Hz at 84 MHz.
void timer_InitTrigger(timer_id_t timer, uint32_t frequency_hz);

#endif /* TIMER_H */
