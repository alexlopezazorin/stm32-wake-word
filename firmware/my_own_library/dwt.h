/**
 ******************************************************************************
 * @file           : dwt.h
 * @author         : Alejandro Lopez Azorin
 * @description    : CPU cycle counter (DWT CYCCNT) of the Cortex-M4,
 *                   to measure execution time
 ******************************************************************************
 */

#ifndef DWT_H
#define DWT_H

#include <stdint.h>

/* Enables the cycle counter and starts it from 0 */
void dwt_Init(void);

/* Returns the CPU cycles since dwt_Init() (wraps after 2^32 cycles, ~51 s at 84 MHz) */
uint32_t dwt_GetCycles(void);

#endif /* DWT_H */
