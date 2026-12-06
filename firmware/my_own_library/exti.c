/**
 ******************************************************************************
 * @file           : exti.c
 * @author         : Alejandro Lopez Azorin
 * @description    : generic external interrupt (EXTI lines 0-15) of any GPIO
 *                   pin, with debounce inside the ISR.
 *                   This module owns ALL the EXTI handlers (EXTI0..EXTI4,
 *                   EXTI9_5, EXTI15_10): no other file may define them.
 ******************************************************************************
 */

#include <stdbool.h>
#include <stdint.h>
#include "exti.h"
#include "gpio.h"
#include "delays.h"
#include "timer.h"

#define RCC_APB2ENR          (*(volatile uint32_t*)0x40023844)

#define SYSCFG_EXTICR(index) (*(volatile uint32_t*)(0x40013808U + ((index) * 4U))) // SYSCFG_EXTICR1..4 at 0x40013808, 0x4001380C, 0x40013810, 0x40013814 (RM 7.2.3 - 7.2.6)

#define EXTI_IMR             (*(volatile uint32_t*)0x40013C00)
#define EXTI_RTSR            (*(volatile uint32_t*)0x40013C08)
#define EXTI_FTSR            (*(volatile uint32_t*)0x40013C0C)
#define EXTI_PR              (*(volatile uint32_t*)0x40013C14)

#define NVIC_ISER(index)     (*(volatile uint32_t*)(0xE000E100U + ((index) * 4U))) // NVIC_ISER0 at 0xE000E100 (IRQ 0-31), NVIC_ISER1 at 0xE000E104 (IRQ 32-63) (PM0214 4.3.2)

#define EXTI_LINES 16

#define EXTI_RESYNC_TIMER      TIMER_5   // timer reserved by this module for the periodic resync
#define EXTI_RESYNC_PERIOD_US  10000     // resync every 10 ms

// One entry per EXTI line. Written by the ISR -> volatile
static volatile uint32_t press_count[EXTI_LINES]; // number of time there is a pressed
static volatile uint32_t last_edge_ms[EXTI_LINES]; // time of the last edge (rising or falling)
static volatile bool pressed[EXTI_LINES]; // state of each line: true = pressed (LOW)
static gpio_port_t line_port[EXTI_LINES]; // port connected to each line (set in exti_Enable)
static volatile bool line_enabled[EXTI_LINES]; // true after exti_Enable(): only these lines are resynced

static bool resync_timer_started = false; // the timer is started only once, by the first exti_Enable()

static void exti_Resync(void);


// IRQ number of the NVIC for each EXTI line (RM Table 38)
static uint8_t exti_GetIrqNumber(uint8_t pin) {
    if (pin <= 4) {
        return 6 + pin; // EXTI0..EXTI4 -> IRQ 6..10, one IRQ per line
    } else if (pin <= 9) {
        return 23;// EXTI9_5   -> IRQ 23, shared by lines 5-9
    } else {
        return 40; // EXTI15_10 -> IRQ 40, shared by lines 10-15
    }
}

void exti_Enable(gpio_port_t port, uint8_t pin) {
    if (pin >= EXTI_LINES) {
        return;
    }

    line_port[pin] = port;
    press_count[pin] = 0;
    last_edge_ms[pin] = delays_GetMillis() - EXTI_DEBOUNCE_MS; // so the first press is accepted at once
    pressed[pin] = (gpio_Read(port, pin) == false);           // start from the real level of the pin

    /* 1. Enable the clock of SYSCFG (APB2ENR bit 14: SYSCFGEN) */
    RCC_APB2ENR |= (1U << 14);
    (void)RCC_APB2ENR; // dummy read: delay until the clock is enabled (RCC errata)

    /* 2. Connect the pin to its EXTI line: register pin/4, field of 4 bits at (pin%4)*4,
          value = port index (A=0, B=1, C=2, D=3, H=7, same as gpio_port_t) */
    SYSCFG_EXTICR(pin / 4) &= ~(0xFU << ((pin % 4) * 4));
    SYSCFG_EXTICR(pin / 4) |=  ((uint32_t)port << ((pin % 4) * 4));

    /* 3. Trigger on BOTH edges: the debounce needs to see the release too */
    EXTI_FTSR |= (1U << pin);
    EXTI_RTSR |= (1U << pin);

    /* 4. Clear an old pending flag, if any (write 1 to clear) */
    EXTI_PR = (1U << pin);

    /* 5. Unmask the EXTI line */
    EXTI_IMR |= (1U << pin);

    /* 6. Enable the IRQ in the NVIC: ISER index = irq/32, bit = irq%32 */
    uint8_t irq = exti_GetIrqNumber(pin);
    NVIC_ISER(irq / 32) = (1U << (irq % 32));

    /* 7. The line is ready: from now on the timer resyncs it */
    line_enabled[pin] = true;

    /* 8. Start the resync timer (only the first time) */
    if (resync_timer_started == false) {
        timer_InitPeriodic(EXTI_RESYNC_TIMER, EXTI_RESYNC_PERIOD_US, exti_Resync);
        resync_timer_started = true;
    }
}

uint32_t exti_GetCount(uint8_t pin) {
    if (pin >= EXTI_LINES) {
        return 0;
    }

    return press_count[pin]; // 32-bit read: atomic, no critical section needed
}

// Called by the timer ISR every EXTI_RESYNC_PERIOD_US.
// The EXTI ISR only runs on edges, so if a release edge was ignored (it came during the
// debounce time), pressed[] would stay wrong. Here, when a line has been quiet for
// EXTI_DEBOUNCE_MS, the pin is stable: read it and correct pressed[].
// The timer and EXTI IRQs have the same priority, so they can't interrupt each other.
static void exti_Resync(void) {
    uint32_t now = delays_GetMillis();

    for (uint8_t line = 0; line < EXTI_LINES; line++) {
        if (line_enabled[line] == false) {
            continue;
        }

        if ((now - last_edge_ms[line]) >= EXTI_DEBOUNCE_MS) { // if the line has been quiet for EXTI_DEBOUNCE_MS, the pin is stable and its level is reliable
            bool pin_low = (gpio_Read(line_port[line], line) == false);

            if ((EXTI_PR & (1U << line)) == 0) { // if an edge came after the read, don't touch it: the EXTI ISR will handle it
                pressed[line] = pin_low;
            }
        }
    }
}


// exti_Handler is called by the IRQHandlers every time an interruption happens.
// It is called in every edge of an interruption.
// It  avoides bounces by comparting how much time has passed since the last edge
// When the interruption comes from a pressed line -> increase press_count
static void exti_HandleLine(uint8_t line) {
    if (EXTI_PR & (1U << line)) { // if line 'line' doesn't have a pending register, no need to do anything.
        EXTI_PR = (1U << line); // clear the flag by writing 1

        // anti-bounce
        uint32_t now = delays_GetMillis();
        if ((now - last_edge_ms[line]) >= EXTI_DEBOUNCE_MS) { // if this is the first edge after EXTI_DEBOUNCE_MS -> change the state
            if (pressed[line] == false) { // if it's pressed -> count int
                pressed[line] = true;      
                press_count[line]++;
            } else {
                pressed[line] = false;     
            }
        }

        last_edge_ms[line] = now; // update last_edge_ms
    }
}

// Called by hardware (vector table in the startup file). Lines 0-4 have their own handler,
// lines 5-9 and 10-15 share one: check every line of the group, more than one can be pending.
void EXTI0_IRQHandler(void) {
    exti_HandleLine(0);
}

void EXTI1_IRQHandler(void) {
    exti_HandleLine(1);
}

void EXTI2_IRQHandler(void) {
    exti_HandleLine(2);
}

void EXTI3_IRQHandler(void) {
    exti_HandleLine(3);
}

void EXTI4_IRQHandler(void) {
    exti_HandleLine(4);
}

void EXTI9_5_IRQHandler(void) {
    for (uint8_t line = 5; line <= 9; line++) {
        exti_HandleLine(line);
    }
}

void EXTI15_10_IRQHandler(void) {
    for (uint8_t line = 10; line <= 15; line++) {
        exti_HandleLine(line);
    }
}
