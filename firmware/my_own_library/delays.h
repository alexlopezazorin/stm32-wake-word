/**
 ******************************************************************************
 * @file           : delays.h
 * @author         : Alejandro Lopez Azorin
 * @description    : 1 ms time base with SysTick interrupt, blocking delay
 *                   and millisecond counter for non-blocking timing
 ******************************************************************************
 */

#ifndef DELAYS_H
#define DELAYS_H

#include <stdint.h>

/* Configures SysTick to interrupt every 1 ms. Call it once before using the other functions */
void delays_Init(void);

/* Blocks the CPU for 'millis' milliseconds */
void wait(uint16_t millis);

/* Returns the milliseconds elapsed since delays_Init() (wraps after ~49.7 days) */
uint32_t delays_GetMillis(void);

#endif /* DELAYS_H */
