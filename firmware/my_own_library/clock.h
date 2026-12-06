/**
 ******************************************************************************
 * @file           : clock.h
 * @author         : Alejandro Lopez Azorin
 * @description    : system clock configuration (HSI 16 MHz or PLL 84 MHz)
 *                   and current bus frequencies for the other modules
 ******************************************************************************
 */

#ifndef CLOCK_H
#define CLOCK_H

#include <stdint.h>

/* Switches SYSCLK to the PLL: HSI 16 MHz -> 84 MHz, AHB 84 MHz, APB1 42 MHz, APB2 84 MHz.
   Call it at the start of main, before initializing any other module */
void clock_Init84MHz(void);

/* Current frequencies in Hz. Without clock_Init84MHz() all of them are 16 MHz */
uint32_t clock_GetHclkHz(void);       // CPU, SysTick, AHB (GPIO, DMA)
uint32_t clock_GetPclk1Hz(void);      // APB1: USART2, I2C1
uint32_t clock_GetPclk2Hz(void);      // APB2: ADC1
uint32_t clock_GetApb1TimerHz(void);  // timers on APB1: TIM2-5
uint32_t clock_GetApb2TimerHz(void);  // timers on APB2: TIM1, TIM9-11

#endif /* CLOCK_H */
