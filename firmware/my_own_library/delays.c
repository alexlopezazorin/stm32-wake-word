/**
 ******************************************************************************
 * @file           : delays.c
 * @author         : Alejandro Lopez Azorin
 * @description    : 1 ms time base with SysTick interrupt, blocking delay
 *                   and millisecond counter for non-blocking timing
 ******************************************************************************
 */

#include "delays.h"
#include "clock.h"

#define SYSTICK_CTRL    (*(volatile uint32_t*)0xE000E010)
#define SYSTICK_LOAD    (*(volatile uint32_t*)0xE000E014)
#define SYSTICK_VAL     (*(volatile uint32_t*)0xE000E018)

// Milliseconds since delays_Init(). Private to this file, written only by the SysTick interrupt
static volatile uint32_t ms_ticks = 0;


void delays_Init(void){
    /* 1. CTRL = 0 */
    SYSTICK_CTRL = 0;

    /* 2. LOAD = (HCLK / 1000) - 1 */
    SYSTICK_LOAD = (clock_GetHclkHz() / 1000) - 1;

    /* 3. VAL = 0 */
    SYSTICK_VAL = 0;

    /* 4. CTRL = CLKSOURCE | TICKINT | ENABLE */
    SYSTICK_CTRL = (1U << 0) | (1U << 1) | (1U << 2);
}

// Called by hardware every 1 ms (vector table in startup file).
void SysTick_Handler(void) {
    ms_ticks++;
}

uint32_t delays_GetMillis(void) {
    return ms_ticks;
}

void wait(uint16_t millis) {
    uint32_t start = delays_GetMillis();

    while ((delays_GetMillis() - start) < millis) { }
}
