/**
 ******************************************************************************
 * @file           : clock.c
 * @author         : Alejandro Lopez Azorin
 * @description    : system clock configuration (HSI 16 MHz or PLL 84 MHz)
 *                   and current bus frequencies for the other modules
 ******************************************************************************
 */

#include <stdint.h>
#include "clock.h"

#define RCC_CR         (*(volatile uint32_t*)0x40023800)
#define RCC_PLLCFGR    (*(volatile uint32_t*)0x40023804)
#define RCC_CFGR       (*(volatile uint32_t*)0x40023808)
#define FLASH_ACR      (*(volatile uint32_t*)0x40023C00)

// PLL factors: 16 MHz / 16 = 1 MHz, x 336 = 336 MHz (VCO), / 4 = 84 MHz (SYSCLK), / 7 = 48 MHz
#define PLL_M          16U
#define PLL_N          336U
#define PLL_P_DIV4     1U    // PLLP code: 00 = /2, 01 = /4, 10 = /6, 11 = /8
#define PLL_Q          7U

#define FLASH_LATENCY  2U    // we need 2 wait states for 60 < HCLK <= 84 MHz at 2.7 - 3.6 V, so the reading from FLASH operations can be done

// Current frequencies. After reset everything runs from the HSI at 16 MHz
static uint32_t hclk_hz  = 16000000UL;
static uint32_t pclk1_hz = 16000000UL;
static uint32_t pclk2_hz = 16000000UL;


void clock_Init84MHz(void){
    /* 1. HSI on and ready (it is already the clock source after reset) */
    RCC_CR |= (1U << 0); // HSION
    while ((RCC_CR & (1U << 1)) == 0) {} // HSIRDY

    /* 2. PLL factors and source HSI. Only the fields are changed, the reserved bits keep their reset value */
    RCC_PLLCFGR &= ~((0x3FU << 0) | (0x1FFU << 6) | (3U << 16) | (1U << 22) | (0xFU << 24));
    RCC_PLLCFGR |= (PLL_M << 0) | (PLL_N << 6) | (PLL_P_DIV4 << 16) | (PLL_Q << 24);

    /* 3. PLL on and wait until it is locked */
    RCC_CR |= (1U << 24); // PLLON
    while ((RCC_CR & (1U << 25)) == 0) {} // PLLRDY

    /* 4. Bus prescalers: AHB /1 (0000), APB1 /2 (100), APB2 /1 (000) */
    RCC_CFGR &= ~((0xFU << 4) | (7U << 10) | (7U << 13));
    RCC_CFGR |= (4U << 10);

    /* 5. Flash: wait states, prefetch, instruction and data cache. Must be done BEFORE raising the clock */
    FLASH_ACR = (FLASH_LATENCY << 0) | (1U << 8) | (1U << 9) | (1U << 10);
    while ((FLASH_ACR & 0xFU) != FLASH_LATENCY) {}

    /* 6. SYSCLK = PLL (SW = 10) and wait until the switch is done (SWS = 10) */
    RCC_CFGR &= ~(3U << 0);
    RCC_CFGR |= (2U << 0);
    while (((RCC_CFGR >> 2) & 3U) != 2U) {}

    /* 7. Save the new frequencies for the other modules */
    hclk_hz  = 84000000UL;
    pclk1_hz = 42000000UL;
    pclk2_hz = 84000000UL;
}

uint32_t clock_GetHclkHz(void){
    return hclk_hz;
}

uint32_t clock_GetPclk1Hz(void){
    return pclk1_hz;
}

uint32_t clock_GetPclk2Hz(void){
    return pclk2_hz;
}

// If the APB prescaler is not 1, the timers of that bus run at twice the APB clock
uint32_t clock_GetApb1TimerHz(void){
    if (pclk1_hz == hclk_hz) {
        return pclk1_hz;
    }
    return pclk1_hz * 2U;
}

uint32_t clock_GetApb2TimerHz(void){
    if (pclk2_hz == hclk_hz) {
        return pclk2_hz;
    }
    return pclk2_hz * 2U;
}
