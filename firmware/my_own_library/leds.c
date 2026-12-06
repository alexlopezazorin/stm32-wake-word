/**
 ******************************************************************************
 * @file           : leds.c
 * @author         : Alejandro Lopez Azorin
 * @description    : control of the user LED LD2 (green) of the NUCLEO-F401RE
 ******************************************************************************
 */

#include <stdint.h>
#include "leds.h"

#define RCC_AHB1ENR    (*(volatile uint32_t*)0x40023830)
#define GPIOA_MODER    (*(volatile uint32_t*)0x40020000)
#define GPIOA_OTYPER   (*(volatile uint32_t*)0x40020004)
#define GPIOA_OSPEEDR  (*(volatile uint32_t*)0x40020008)
#define GPIOA_PUPDR    (*(volatile uint32_t*)0x4002000C)
#define GPIOA_ODR      (*(volatile uint32_t*)0x40020014)
#define GPIOA_BSRR     (*(volatile uint32_t*)0x40020018)

#define LED2_PIN 5U // LD2 is connected to PA5

void led2_Init(void) {
    /* 1. Enable the clock of GPIOA */
    RCC_AHB1ENR |= (1U << 0);
    (void)RCC_AHB1ENR; // dummy read: delay until the clock is enabled (RCC errata)

    /* 2. Set the LED off, before the pin becomes an output */
    GPIOA_BSRR = (1U << (LED2_PIN + 16));

    /* 3. Output type: push-pull (0) */
    GPIOA_OTYPER &= ~(1U << LED2_PIN);

    /* 4. Speed: low (00) */
    GPIOA_OSPEEDR &= ~(3U << (LED2_PIN * 2));

    /* 5. No pull-up / pull-down (00) */
    GPIOA_PUPDR &= ~(3U << (LED2_PIN * 2));

    /* 6. Mode: general purpose output (01) */
    GPIOA_MODER &= ~(3U << (LED2_PIN * 2));
    GPIOA_MODER |=  (1U << (LED2_PIN * 2));
}

void led2_On(void) {
    GPIOA_BSRR = (1U << LED2_PIN);          // BS5: ATOMIC set PA5
}

void led2_Off(void) {
    GPIOA_BSRR = (1U << (LED2_PIN + 16));   // BR5: ATOMIC reset PA5
}

void led2_Toggle(void) {
    if (GPIOA_ODR & (1U << LED2_PIN)) {
        led2_Off();
    } else {
        led2_On();
    }
}
