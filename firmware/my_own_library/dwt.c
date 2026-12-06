/**
 ******************************************************************************
 * @file           : dwt.c
 * @author         : Alejandro Lopez Azorin
 * @description    : CPU cycle counter (DWT CYCCNT) of the Cortex-M4,
 *                   to measure execution time
 ******************************************************************************
 */

#include <stdint.h>
#include "dwt.h"

#define DEMCR       (*(volatile uint32_t*)0xE000EDFC)   // debug exception and monitor control
#define DWT_CTRL    (*(volatile uint32_t*)0xE0001000)   // DWT control
#define DWT_CYCCNT  (*(volatile uint32_t*)0xE0001004)   // cycle counter

void dwt_Init(void){
    /* 1. Enable the trace and debug blocks, DWT included (DEMCR TRCENA bit 24) */
    DEMCR |= (1U << 24);

    /* 2. Counter to 0: debug registers are not cleared by a system reset */
    DWT_CYCCNT = 0;

    /* 3. Start the counter (DWT_CTRL CYCCNTENA bit 0) */
    DWT_CTRL |= (1U << 0);
}

uint32_t dwt_GetCycles(void){
    return DWT_CYCCNT;
}
