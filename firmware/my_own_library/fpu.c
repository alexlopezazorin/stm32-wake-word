/**
 ******************************************************************************
 * @file           : fpu.c
 * @author         : Alejandro Lopez Azorin
 * @description    : enables the floating point unit (FPU) of the Cortex-M4
 ******************************************************************************
 */

#include <stdint.h>
#include "fpu.h"

#define SCB_CPACR (*(volatile uint32_t*)0xE000ED88)

void fpu_Enable(void){
    /* 1. Full access to coprocessors CP10 and CP11 (bits 23:20 = 1111), which are the FPU */
    SCB_CPACR |= (0xFU << 20);

    /* 2. Wait until the write is done and restart the pipeline, so the next instructions see the FPU enabled */
    __asm volatile ("dsb");
    __asm volatile ("isb");
}
