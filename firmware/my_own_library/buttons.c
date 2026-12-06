/**
 ******************************************************************************
 * @file           : buttons.c
 * @author         : Alejandro Lopez Azorin
 * @description    : control of the user Button B1 (blue) of the NUCLEO-F401RE
 *                   (PC13, active-low) by polling or by external interrupt.
 *                   Built on top of the gpio and exti modules.
 ******************************************************************************
 */

#include <stdint.h>
#include "buttons.h"
#include "gpio.h"
#include "exti.h"

#define B1_PORT GPIO_PORT_C
#define B1_PIN  13U // B1 is connected to PC13


void button1_Init(void){
    // No pull-up / pull-down: B1 already has an external pull-up on the Nucleo board
    gpio_InitInput(B1_PORT, B1_PIN, GPIO_NO_PULL);
}

bool button1_IsPressed(void){
    if (gpio_Read(B1_PORT, B1_PIN)) { // active-low: pin HIGH = released
        return false;
    } else {
        return true;
    }
}

void button1_EnableInterrupt(void){
    exti_Enable(B1_PORT, B1_PIN); // EXTI line 13, falling edge = press
}

uint32_t button1_GetPressCount(void){
    return exti_GetCount(B1_PIN);
}
