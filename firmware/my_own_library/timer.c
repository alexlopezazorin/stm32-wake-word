/**
 ******************************************************************************
 * @file           : timer.c
 * @author         : Alejandro Lopez Azorin
 * @description    : general-purpose timers TIM2-TIM5 of the STM32F401RE.
 *                   In the STM32F401RE, there are also TIM9, TIM10 and TIM11,
 *                   but we don't include them for simplicity.
 *                   This module owns the handlers from TIM2_IRQHandler to
 *                   TIM5_IRQHandler: no other file may define them.
 ******************************************************************************
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "timer.h"
#include "clock.h"

#define RCC_APB1ENR          (*(volatile uint32_t*)0x40023840)

// TIM2..TIM5 are 0x400 apart: TIM2 0x40000000, TIM3 0x40000400, TIM4 0x40000800, TIM5 0x40000C00 (RM Table 1)
#define TIM_BASE(timer)      (0x40000000U + ((timer) * 0x400U))

// Timer registers (RM 13.4, register map p. 374)
#define TIM_CR1(timer)       (*(volatile uint32_t*)(TIM_BASE(timer) + 0x00U))   // control 1
#define TIM_CR2(timer)       (*(volatile uint32_t*)(TIM_BASE(timer) + 0x04U))   // control 2
#define TIM_DIER(timer)      (*(volatile uint32_t*)(TIM_BASE(timer) + 0x0CU))   // interrupt enable
#define TIM_SR(timer)        (*(volatile uint32_t*)(TIM_BASE(timer) + 0x10U))   // status (flags)
#define TIM_EGR(timer)       (*(volatile uint32_t*)(TIM_BASE(timer) + 0x14U))   // event generation
#define TIM_CCMR(timer, index) (*(volatile uint32_t*)(TIM_BASE(timer) + 0x18U + ((index) * 4U))) // CCMR1 (channels 1-2) at 0x18, CCMR2 (channels 3-4) at 0x1C
#define TIM_CCER(timer)      (*(volatile uint32_t*)(TIM_BASE(timer) + 0x20U))   // capture/compare enable
#define TIM_CNT(timer)       (*(volatile uint32_t*)(TIM_BASE(timer) + 0x24U))   // counter
#define TIM_PSC(timer)       (*(volatile uint32_t*)(TIM_BASE(timer) + 0x28U))   // prescaler
#define TIM_ARR(timer)       (*(volatile uint32_t*)(TIM_BASE(timer) + 0x2CU))   // auto-reload
#define TIM_CCR(timer, channel) (*(volatile uint32_t*)(TIM_BASE(timer) + 0x34U + ((channel) * 4U))) // CCR1..CCR4 at 0x34, 0x38, 0x3C, 0x40

#define NVIC_ISER(index)     (*(volatile uint32_t*)(0xE000E100U + ((index) * 4U))) // set-enable   (PM0214 4.3.2)
#define NVIC_ICER(index)     (*(volatile uint32_t*)(0xE000E180U + ((index) * 4U))) // clear-enable (PM0214 4.3.3)

#define TIMER_TICK_HZ        1000000   // counter tick of 1 us
#define TIMER_16BIT_MAX_US   65536     // ARR is 16 bits in TIM3/TIM4: max ARR = 65535
#define TIMER_16BIT_MAX_TICKS 65536    // same limit, counting ticks of the timer clock (PSC = 0)
#define TIMER_TRIGGER_MAX_HZ 1000000

#define TIMERS 4
#define CHANNELS 4
#define DUTY_MAX 1000                  // duty in per mil

// Function called in every update interrupt of each timer (NULL = none)
static void (*callbacks[TIMERS])(void);

// Duty of each channel, to keep it when the frequency changes
static uint16_t duty_permille[TIMERS][CHANNELS];


// IRQ number of the NVIC for each timer
static uint8_t timer_GetIrqNumber(timer_id_t timer) {
    if (timer == TIMER_2) {
        return 28;
    } else if (timer == TIMER_3) {
        return 29;
    } else if (timer == TIMER_4) {
        return 30;
    } else {
        return 50; // TIM5
    }
}

void timer_InitPeriodic(timer_id_t timer, uint32_t period_us, void (*callback)(void)) {
    if (timer >= TIMERS) {
        return;
    }
    if (period_us == 0) {
        return;
    }
    if ((timer == TIMER_3 || timer == TIMER_4) && period_us > TIMER_16BIT_MAX_US) {
        return;
    }

    callbacks[timer] = callback;

    /* 1. Enable the clock of the timer (RCC_APB1ENR bit 0..3 = TIM2EN..TIM5EN) */
    RCC_APB1ENR |= (1U << timer);
    (void)RCC_APB1ENR; // dummy read: delay until the clock is enabled (RCC errata)

    /* 2. CR1 = 0: counter stopped, up-counting, no ARR preload */
    TIM_CR1(timer) = 0;

    /* 3. Prescaler: timer clock / (PSC + 1) = 1 MHz -> 1 tick = 1 us (16 MHz: PSC = 15, 84 MHz: PSC = 83).
          the counter goes 0 .. period_us - 1 -> update every period_us */
    TIM_PSC(timer) = (clock_GetApb1TimerHz() / TIMER_TICK_HZ) - 1;
    TIM_ARR(timer) = period_us - 1;
    TIM_CNT(timer) = 0;

    /* 4. Force an update event with EGR UG bit 0
          UG also sets UIF -> clear it, or the interrupt fires at once.
          SR flags are cleared by writing 0 */
    TIM_EGR(timer) = (1U << 0);
    TIM_SR(timer) = ~(1U << 0);

    /* 5. Enable the update interrupt (DIER UIE bit 0) */
    TIM_DIER(timer) |= (1U << 0);

    /* 6. Enable the IRQ in the NVIC */
    uint8_t irq = timer_GetIrqNumber(timer);
    NVIC_ISER(irq / 32) = (1U << (irq % 32));

    /* 7. Start the counter */
    TIM_CR1(timer) |= (1U << 0);
}

void timer_Stop(timer_id_t timer) {
    if (timer >= TIMERS) {
        return;
    }

    /* 1. Stop the counter (CR1 CEN bit 0) */
    TIM_CR1(timer) &= ~(1U << 0);

    /* 2. Disable the update interrupt (DIER UIE bit 0) and the IRQ in the NVIC */
    TIM_DIER(timer) &= ~(1U << 0);
    uint8_t irq = timer_GetIrqNumber(timer);
    NVIC_ICER(irq / 32) = (1U << (irq % 32));

    /* 3. Clear a pending update flag, if any */
    TIM_SR(timer) = ~(1U << 0);
}

// true if the period of frequency_hz fits in the ARR of the timer
static bool timer_IsFrequencyValid(timer_id_t timer, uint32_t frequency_hz) {
    if (frequency_hz == 0 || frequency_hz > TIMER_TICK_HZ) {
        return false;
    }
    if ((timer == TIMER_3 || timer == TIMER_4) && (TIMER_TICK_HZ / frequency_hz) > TIMER_16BIT_MAX_US) {
        return false;
    }
    return true;
}

// CCR = (ARR + 1) * duty / 1000
static void timer_UpdateCcr(timer_id_t timer, timer_channel_t channel) {
    TIM_CCR(timer, channel) = ((TIM_ARR(timer) + 1) * duty_permille[timer][channel]) / DUTY_MAX;
}

void timer_InitPwm(timer_id_t timer, timer_channel_t channel, gpio_port_t port, uint8_t pin, uint32_t frequency_hz) {
    if (timer >= TIMERS || channel >= CHANNELS) {
        return;
    }
    if (timer_IsFrequencyValid(timer, frequency_hz) == false) {
        return;
    }

    duty_permille[timer][channel] = 0;

    /* 1. Enable the clock of the timer (RCC_APB1ENR bit 0..3 = TIM2EN..TIM5EN) */
    RCC_APB1ENR |= (1U << timer);
    (void)RCC_APB1ENR; // dummy read: delay until the clock is enabled (RCC errata)

    /* 2. CR1 = 0: counter stopped */
    TIM_CR1(timer) = 0;

    /* 3. Prescaler: 1 tick = 1 us. Auto-reload: period = 1000000 / frequency_hz ticks. Duty 0 */
    TIM_PSC(timer) = (clock_GetApb1TimerHz() / TIMER_TICK_HZ) - 1;
    TIM_ARR(timer) = (TIMER_TICK_HZ / frequency_hz) - 1;
    TIM_CNT(timer) = 0;
    TIM_CCR(timer, channel) = 0;

    /* 4. CCMR1 (channels 1-2) or CCMR2 (channels 3-4), 8 bits per channel:
          CCxS = 00 (output), OCxPE = 1 (bit 3, CCR preload), OCxM = 110 (bits 6:4, PWM mode 1) */
    TIM_CCMR(timer, channel / 2) &= ~(0xFFU << ((channel % 2) * 8));
    TIM_CCMR(timer, channel / 2) |=  (((6U << 4) | (1U << 3)) << ((channel % 2) * 8));

    /* 5. ARR preload (CR1 ARPE bit 7): a new frequency is applied at the next period */
    TIM_CR1(timer) |= (1U << 7);

    /* 6. CCER, 4 bits per channel: CCxP = 0 (bit 1, active high), CCxE = 1 (bit 0, output enabled) */
    TIM_CCER(timer) &= ~(1U << ((channel * 4) + 1));
    TIM_CCER(timer) |=  (1U << (channel * 4));

    /* 7. Force an update event to load PSC, ARR and CCR, then clear UIF */
    TIM_EGR(timer) = (1U << 0);
    TIM_SR(timer) = ~(1U << 0);

    /* 8. Start the counter (CR1 CEN bit 0) */
    TIM_CR1(timer) |= (1U << 0);

    /* 9. Connect the pin to the timer: AF1 for TIM2, AF2 for TIM3-TIM5 */
    if (timer == TIMER_2) {
        gpio_InitAlternate(port, pin, 1);
    } else {
        gpio_InitAlternate(port, pin, 2);
    }
}

void timer_SetDuty(timer_id_t timer, timer_channel_t channel, uint16_t duty) {
    if (timer >= TIMERS || channel >= CHANNELS) {
        return;
    }
    if (duty > DUTY_MAX) {
        duty = DUTY_MAX;
    }

    duty_permille[timer][channel] = duty;
    timer_UpdateCcr(timer, channel);
}

void timer_SetFrequency(timer_id_t timer, uint32_t frequency_hz) {
    if (timer >= TIMERS) {
        return;
    }
    if (timer_IsFrequencyValid(timer, frequency_hz) == false) {
        return;
    }

    /* 1. New period */
    TIM_ARR(timer) = (TIMER_TICK_HZ / frequency_hz) - 1;

    /* 2. Recompute CCR of every channel with the new ARR, so the duty doesn't change */
    for (uint8_t channel = 0; channel < CHANNELS; channel++) {
        timer_UpdateCcr(timer, channel);
    }
}

void timer_InitTrigger(timer_id_t timer, uint32_t frequency_hz) {
    uint32_t timer_clk_hz = clock_GetApb1TimerHz();

    if (timer >= TIMERS) {
        return;
    }
    if (frequency_hz == 0 || frequency_hz > TIMER_TRIGGER_MAX_HZ) {
        return;
    }
    if ((timer == TIMER_3 || timer == TIMER_4) && (timer_clk_hz / frequency_hz) > TIMER_16BIT_MAX_TICKS) {
        return;
    }

    /* 1. Enable the clock of the timer (RCC_APB1ENR bit 0..3 = TIM2EN..TIM5EN) */
    RCC_APB1ENR |= (1U << timer);
    (void)RCC_APB1ENR; // dummy read: delay until the clock is enabled (RCC errata)

    /* 2. CR1 = 0: counter stopped */
    TIM_CR1(timer) = 0;

    /* 3. No prescaler: 1 tick = 1 / timer clock. Period = timer clock / frequency_hz ticks
          e.g: 16 kHz -> ARR = 999 at 16 MHz, ARR = 5249 at 84 MHz. This is done because a 1 us tick can't give a count of 62.5 us */
    TIM_PSC(timer) = 0;
    TIM_ARR(timer) = (timer_clk_hz / frequency_hz) - 1;
    TIM_CNT(timer) = 0;

    /* 4. No update interrupt (DIER UIE bit 0): only the pulse to the ADC is needed */
    TIM_DIER(timer) &= ~(1U << 0);

    /* 5. Force an update event to load PSC and ARR, then clear UIF.
          UG also sends one TRGO pulse: at most one extra ADC conversion at start, harmless */
    TIM_EGR(timer) = (1U << 0);
    TIM_SR(timer) = ~(1U << 0);

    /* 6. CR2 MMS bits 6:4 = 010: every update event is sent as TRGO (RM 13.4.2, p. 355) */
    TIM_CR2(timer) &= ~(7U << 4);
    TIM_CR2(timer) |=  (2U << 4);

    /* 7. Start the counter (CR1 CEN bit 0) */
    TIM_CR1(timer) |= (1U << 0);
}


// Called by every TIMx_IRQHandler: clears the update flag and calls the user function.
// The flag is cleared first, so the IRQ doesn't fire again when the handler returns.
static void timer_HandleUpdate(timer_id_t timer) {
    if (TIM_SR(timer) & (1U << 0)) { // UIF: update interrupt flag
        TIM_SR(timer) = ~(1U << 0);  // clear UIF by writing 0, the other flags untouched

        if (callbacks[timer] != NULL) {
            callbacks[timer]();
        }
    }
}

// Called by hardware (vector table in the startup file)
void TIM2_IRQHandler(void) {
    timer_HandleUpdate(TIMER_2);
}

void TIM3_IRQHandler(void) {
    timer_HandleUpdate(TIMER_3);
}

void TIM4_IRQHandler(void) {
    timer_HandleUpdate(TIMER_4);
}

void TIM5_IRQHandler(void) {
    timer_HandleUpdate(TIMER_5);
}
