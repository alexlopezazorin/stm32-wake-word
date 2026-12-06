/**
 ******************************************************************************
 * @file           : fpu.h
 * @author         : Alejandro Lopez Azorin
 * @description    : enables the floating point unit (FPU) of the Cortex-M4
 ******************************************************************************
 */

#ifndef FPU_H
#define FPU_H

/* Enables the FPU. Call it at the start of main, before any float operation */
void fpu_Enable(void);

#endif /* FPU_H */
