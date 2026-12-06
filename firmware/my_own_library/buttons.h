/**
 ******************************************************************************
 * @file           : buttons.h
 * @author         : Alejandro Lopez Azorin
 * @description    : control of the user Button B1 (blue) of the NUCLEO-F401RE
 *                   (PC13, active-low) by polling or by external interrupt.
 *                   Built on top of the gpio and exti modules.
 ******************************************************************************
 */

#ifndef BUTTONS_H
#define BUTTONS_H

#include <stdbool.h>
#include <stdint.h>


void button1_Init(void);
bool button1_IsPressed(void);

// button1_Init() and delays_Init() must be called before (the EXTI debounce uses millis)
void button1_EnableInterrupt(void);
uint32_t button1_GetPressCount(void);

#endif
