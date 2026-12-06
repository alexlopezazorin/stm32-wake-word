/**
 ******************************************************************************
 * @file           : gpio.h
 * @author         : Alejandro Lopez Azorin
 * @description    : generic control of any GPIO pin (port A-D, H; pin 0-15)
 *                   of the STM32F401RE
 ******************************************************************************
 */

#ifndef GPIO_H
#define GPIO_H

#include <stdbool.h>
#include <stdint.h>

// Port index: base address = 0x40020000 + index * 0x400, RCC_AHB1ENR clock bit = index
// STM32F401RE (LQFP64) pins: PA0-15, PB0-15, PC0-15, only PD2, only PH0-1 (no port E)
typedef enum {
    GPIO_PORT_A = 0,
    GPIO_PORT_B = 1,
    GPIO_PORT_C = 2,
    GPIO_PORT_D = 3,   // only PD2
    GPIO_PORT_H = 7    // only PH0, PH1 (HSE oscillator pins)
} gpio_port_t;

// Values match the PUPDR encoding (00, 01, 10)
typedef enum {
    GPIO_NO_PULL   = 0,
    GPIO_PULL_UP   = 1,
    GPIO_PULL_DOWN = 2
} gpio_pull_t;

void gpio_InitOutput(gpio_port_t port, uint8_t pin);
void gpio_InitInput(gpio_port_t port, uint8_t pin, gpio_pull_t pull);
void gpio_InitAnalog(gpio_port_t port, uint8_t pin);   // for the ADC: IDR reads 0, NOT 5 V tolerant
void gpio_InitAlternate(gpio_port_t port, uint8_t pin, uint8_t af); // pin controlled by a peripheral, af = 0-15
void gpio_InitAlternateOpenDrain(gpio_port_t port, uint8_t pin, uint8_t af); // same, open-drain output (I2C)
void gpio_SetHigh(gpio_port_t port, uint8_t pin);
void gpio_SetLow(gpio_port_t port, uint8_t pin);
void gpio_Toggle(gpio_port_t port, uint8_t pin);
bool gpio_Read(gpio_port_t port, uint8_t pin);   // true = pin HIGH

#endif
