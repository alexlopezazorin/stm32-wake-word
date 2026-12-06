/**
 ******************************************************************************
 * @file           : gpio.c
 * @author         : Alejandro Lopez Azorin
 * @description    : generic control of any GPIO pin (port A-D, H; pin 0-15)
 *                   of the STM32F401RE
 ******************************************************************************
 */

#include <stdint.h>
#include "gpio.h"

#define RCC_AHB1ENR        (*(volatile uint32_t*)0x40023830)

// GPIO ports are 0x400 apart (RM Table 1), registers at the same offset in every port (RM 8.4)
#define GPIO_BASE(port)    (0x40020000U + ((port) * 0x400U))
#define GPIO_MODER(port)   (*(volatile uint32_t*)(GPIO_BASE(port) + 0x00U))
#define GPIO_OTYPER(port)  (*(volatile uint32_t*)(GPIO_BASE(port) + 0x04U))
#define GPIO_OSPEEDR(port) (*(volatile uint32_t*)(GPIO_BASE(port) + 0x08U))
#define GPIO_PUPDR(port)   (*(volatile uint32_t*)(GPIO_BASE(port) + 0x0CU))
#define GPIO_IDR(port)     (*(volatile uint32_t*)(GPIO_BASE(port) + 0x10U))
#define GPIO_ODR(port)     (*(volatile uint32_t*)(GPIO_BASE(port) + 0x14U))
#define GPIO_BSRR(port)    (*(volatile uint32_t*)(GPIO_BASE(port) + 0x18U))
#define GPIO_AFR(port, index) (*(volatile uint32_t*)(GPIO_BASE(port) + 0x20U + ((index) * 4U))) // AFRL (index 0, pins 0-7) at 0x20, AFRH (index 1, pins 8-15) at 0x24


void gpio_InitOutput(gpio_port_t port, uint8_t pin) {
    /* 1. Enable the clock of the port (AHB1ENR bit = port index) */
    RCC_AHB1ENR |= (1U << port);
    (void)RCC_AHB1ENR; // dummy read: delay until the clock is enabled (RCC errata)

    /* 2. Set the pin low, before it becomes an output */
    GPIO_BSRR(port) = (1U << (pin + 16));

    /* 3. Output type: push-pull (0) */
    GPIO_OTYPER(port) &= ~(1U << pin);

    /* 4. Speed: low (00) */
    GPIO_OSPEEDR(port) &= ~(3U << (pin * 2));

    /* 5. No pull-up / pull-down (00) */
    GPIO_PUPDR(port) &= ~(3U << (pin * 2));

    /* 6. Mode: general purpose output (01) */
    GPIO_MODER(port) &= ~(3U << (pin * 2));
    GPIO_MODER(port) |=  (1U << (pin * 2));
}

void gpio_InitInput(gpio_port_t port, uint8_t pin, gpio_pull_t pull) {
    /* 1. Enable the clock of the port (AHB1ENR bit = port index) */
    RCC_AHB1ENR |= (1U << port);
    (void)RCC_AHB1ENR; // dummy read: delay until the clock is enabled (RCC errata)

    /* 2. Pull-up / pull-down: clear the 2 bits, then write the gpio_pull_t value */
    GPIO_PUPDR(port) &= ~(3U << (pin * 2));
    GPIO_PUPDR(port) |=  ((uint32_t)pull << (pin * 2));

    /* 3. Mode: general purpose input (00) */
    GPIO_MODER(port) &= ~(3U << (pin * 2));
}

void gpio_InitAnalog(gpio_port_t port, uint8_t pin) {
    /* 1. Enable the clock of the port (AHB1ENR bit = port index) */
    RCC_AHB1ENR |= (1U << port);
    (void)RCC_AHB1ENR; // dummy read: delay until the clock is enabled (RCC errata)

    /* 2. No pull-up / pull-down (00): required for analog pins (RM 8.3.12) */
    GPIO_PUPDR(port) &= ~(3U << (pin * 2));

    /* 3. Mode: analog (11). Disables output buffer, Schmitt trigger and pulls */
    GPIO_MODER(port) |= (3U << (pin * 2));
}

static void gpio_InitAlternateType(gpio_port_t port, uint8_t pin, uint8_t af, bool open_drain) {
    /* 1. Enable the clock of the port (AHB1ENR bit = port index) */
    RCC_AHB1ENR |= (1U << port);
    (void)RCC_AHB1ENR; // dummy read: delay until the clock is enabled (RCC errata)

    /* 2. Alternate function number: register pin/8 (AFRL or AFRH), field of 4 bits at (pin%8)*4.
        Set before MODER, so the pin isn't connected at any moment to the wrong AF*/
    GPIO_AFR(port, pin / 8) &= ~(0xFU << ((pin % 8) * 4));
    GPIO_AFR(port, pin / 8) |=  ((uint32_t)(af & 0xFU) << ((pin % 8) * 4));

    /* 3. Output type: open-drain (1) or push-pull (0) */
    if (open_drain) {
        GPIO_OTYPER(port) |= (1U << pin);
    } else {
        GPIO_OTYPER(port) &= ~(1U << pin);
    }

    /* 4. Speed: low (00) */
    GPIO_OSPEEDR(port) &= ~(3U << (pin * 2));

    /* 5. No pull-up / pull-down (00) */
    GPIO_PUPDR(port) &= ~(3U << (pin * 2));

    /* 6. Mode: alternate function (10) */
    GPIO_MODER(port) &= ~(3U << (pin * 2));
    GPIO_MODER(port) |=  (2U << (pin * 2));
}

void gpio_InitAlternate(gpio_port_t port, uint8_t pin, uint8_t af) {
    gpio_InitAlternateType(port, pin, af, false);
}

void gpio_InitAlternateOpenDrain(gpio_port_t port, uint8_t pin, uint8_t af) {
    gpio_InitAlternateType(port, pin, af, true);
}

void gpio_SetHigh(gpio_port_t port, uint8_t pin) {
    GPIO_BSRR(port) = (1U << pin);          // ATOMIC set
}

void gpio_SetLow(gpio_port_t port, uint8_t pin) {
    GPIO_BSRR(port) = (1U << (pin + 16));   // ATOMIC reset
}

void gpio_Toggle(gpio_port_t port, uint8_t pin) {
    if (GPIO_ODR(port) & (1U << pin)) {
        gpio_SetLow(port, pin);
    } else {
        gpio_SetHigh(port, pin);
    }
}

bool gpio_Read(gpio_port_t port, uint8_t pin) {
    if (GPIO_IDR(port) & (1U << pin)) {
        return true;
    } else {
        return false;
    }
}
