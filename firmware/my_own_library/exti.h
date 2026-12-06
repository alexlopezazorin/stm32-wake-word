/**
 ******************************************************************************
 * @file           : exti.h
 * @author         : Alejandro Lopez Azorin
 * @description    : generic external interrupt (EXTI lines 0-15) of any GPIO
 *                   pin, with debounce inside the ISR. Each line counts its
 *                   presses (debounced falling edges: active-low buttons).
 *                   This module owns ALL the EXTI handlers (EXTI0..EXTI4,
 *                   EXTI9_5, EXTI15_10): no other file may define them.
 ******************************************************************************
 */

#ifndef EXTI_H
#define EXTI_H

#include <stdint.h>
#include "gpio.h"

#define EXTI_DEBOUNCE_MS  50   // a press only counts if the line had no edge during this time

// Before calling: delays_Init() (the debounce uses delays_GetMillis())
// and gpio_InitInput() on the same pin. pin must be 0-15.
// Only one port per line: PA5 and PB5 can not both use line 5.
// The first call starts TIMER_5 (resync every 10 ms): TIMER_5 is reserved, don't use it elsewhere.
void exti_Enable(gpio_port_t port, uint8_t pin);

// Number of presses (debounced) on EXTI line 'pin' since exti_Enable().
// NOT the number of interrupts: every edge and bounce fires the ISR, only real presses count.
// It can be called at any time (or rarely): no press is lost.
uint32_t exti_GetCount(uint8_t pin);

#endif
