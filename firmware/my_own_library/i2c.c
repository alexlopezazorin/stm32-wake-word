/**
 ******************************************************************************
 * @file           : i2c.c
 * @author         : Alejandro Lopez Azorin
 * @description    : I2C1 of the STM32F401RE in master mode by polling.
 *                   PB8 = SCL (Nucleo D15), PB9 = SDA (Nucleo D14), AF4.
 ******************************************************************************
 */

#include <stdbool.h>
#include <stdint.h>
#include "i2c.h"
#include "gpio.h"
#include "delays.h"
#include "clock.h"

#define RCC_APB1ENR  (*(volatile uint32_t*)0x40023840)

// I2C1 registers
#define I2C1_CR1     (*(volatile uint32_t*)0x40005400)   // control 1
#define I2C1_CR2     (*(volatile uint32_t*)0x40005404)   // control 2
#define I2C1_DR      (*(volatile uint32_t*)0x40005410)   // data
#define I2C1_SR1     (*(volatile uint32_t*)0x40005414)   // status 1 (events)
#define I2C1_SR2     (*(volatile uint32_t*)0x40005418)   // status 2
#define I2C1_CCR     (*(volatile uint32_t*)0x4000541C)   // clock control
#define I2C1_TRISE   (*(volatile uint32_t*)0x40005420)   // maximum rise time

#define I2C_TIMEOUT_MS  10   // maximum wait for any flag


// Waits for a SR1 flag. Returns false on NACK or timeout
static bool i2c1_WaitFlag(uint32_t flag) {
    uint32_t start = delays_GetMillis();

    while (!(I2C1_SR1 & flag)) {
        if (I2C1_SR1 & (1U << 10)) {   // AF: NACK received
            I2C1_SR1 = ~(1U << 10);   // clear AF (write 0)
            return false;
        }
        if (delays_GetMillis() - start > I2C_TIMEOUT_MS) {
            return false;
        }
    }
    return true;
}

// Sends START + address + R/W bit and waits for the ACK. ADDR is NOT cleared here
static bool i2c1_Start(uint8_t address, bool read) {
    uint32_t start = delays_GetMillis();

    /* 1. Wait until the bus is free (previous STOP finished) */
    while (I2C1_SR2 & (1U << 1)) {   // BUSY
        if (delays_GetMillis() - start > I2C_TIMEOUT_MS) {
            return false;
        }
    }

    /* 2. Generate START and wait for SB */
    I2C1_CR1 |= (1U << 8);
    if (!i2c1_WaitFlag(1U << 0)) {
        return false;
    }

    /* 3. Send the address: 7 bits shifted left + R/W bit (1 = read). Clears SB */
    if (read) {
        I2C1_DR = (address << 1) | 1U;
    } else {
        I2C1_DR = (address << 1);
    }

    /* 4. Wait for ADDR (device answered ACK). NACK = no device on that address */
    return i2c1_WaitFlag(1U << 1);
}

// ADDR is cleared by reading SR1 and then SR2
static void i2c1_ClearAddr(void) {
    (void)I2C1_SR1;
    (void)I2C1_SR2;
}

static void i2c1_Stop(void) {
    I2C1_CR1 |= (1U << 9);   // STOP
}


void i2c1_Init(i2c_speed_t speed) {
    uint32_t pclk1_hz = clock_GetPclk1Hz();   // APB1 clock (I2C1 bus)

    /* 1. Enable the clock of I2C1 (RCC_APB1ENR bit 21, I2C1EN) */
    RCC_APB1ENR |= (1U << 21);
    (void)RCC_APB1ENR; // dummy read: delay until the clock is enabled (RCC errata)

    /* 2. Pins PB8 (SCL) and PB9 (SDA): AF4, open-drain (pull-ups are on the module) */
    gpio_InitAlternateOpenDrain(GPIO_PORT_B, 8, 4);
    gpio_InitAlternateOpenDrain(GPIO_PORT_B, 9, 4);

    /* 3. Software reset: clears a BUSY flag stuck from a transfer cut by a reset */
    I2C1_CR1 = (1U << 15);   // SWRST
    I2C1_CR1 = 0;

    /* 4. FREQ = APB1 clock in MHz */
    I2C1_CR2 = pclk1_hz / 1000000;

    /* 5. SCL speed (CCR) and maximum rise time (TRISE = max rise time / Tpclk1 + 1) */
    if (speed == I2C_SPEED_400KHZ) { // FastMode
        I2C1_CCR   = (1U << 15) | (pclk1_hz / (3 * 400000) + 1);
        I2C1_TRISE = (pclk1_hz / 1000000) * 300 / 1000 + 1;
    } else { // StandardMode
        I2C1_CCR   = pclk1_hz / (2 * 100000);
        I2C1_TRISE = (pclk1_hz / 1000000) + 1;
    }

    /* 6. Enable the peripheral */
    I2C1_CR1 |= (1U << 0);   // PE
}

bool i2c1_IsDeviceReady(uint8_t address) {
    bool ack = i2c1_Start(address, false);

    if (ack) {
        i2c1_ClearAddr();
    }
    i2c1_Stop();
    return ack;
}

bool i2c1_Write(uint8_t address, const uint8_t *data, uint16_t length) {
    /* 1. START + address (write) */
    if (!i2c1_Start(address, false)) {
        i2c1_Stop();
        return false;
    }
    i2c1_ClearAddr();

    /* 2. Send the bytes: write each one when DR is empty */
    for (uint16_t i = 0; i < length; i++) {
        if (!i2c1_WaitFlag(1U << 7)) {   // TXE: DR empty
            i2c1_Stop();
            return false;
        }
        I2C1_DR = data[i];
    }

    /* 3. Wait until the last byte has completely left (BTF), then STOP */
    if (length > 0) {
        if (!i2c1_WaitFlag(1U << 2)) {   // BTF: byte transfer finished
            i2c1_Stop();
            return false;
        }
    }
    i2c1_Stop();
    return true;
}

bool i2c1_Read(uint8_t address, uint8_t *buffer, uint16_t length) {
    uint16_t i = 0;

    if (length == 0) {
        return false;
    }

    /* 1. ACK on: the master answers ACK to every byte except the last one */
    I2C1_CR1 |= (1U << 10);   // ACK

    /* 2. START + address (read) */
    if (!i2c1_Start(address, true)) {
        i2c1_Stop();
        return false;
    }

    /* 3. The NACK of the last byte has to be prepared before it arrives */
    if (length == 1) {
        // NACK and STOP right after the address
        I2C1_CR1 &= ~(1U << 10);   // ACK off: NACK
        i2c1_ClearAddr();
        i2c1_Stop();
        if (!i2c1_WaitFlag(1U << 6)) {   // RXNE: byte received
            return false;
        }
        buffer[0] = I2C1_DR;

    } else if (length == 2) {
        // POS: the NACK applies to the next byte (the 2nd), not to the one being received
        I2C1_CR1 &= ~(1U << 10);   // ACK off
        I2C1_CR1 |= (1U << 11);   // POS
        i2c1_ClearAddr();
        if (!i2c1_WaitFlag(1U << 2)) {   // byte 1 in DR, byte 2 in the shift register
            I2C1_CR1 &= ~(1U << 11);
            i2c1_Stop();
            return false;
        }
        i2c1_Stop();
        buffer[0] = I2C1_DR;
        buffer[1] = I2C1_DR;
        I2C1_CR1 &= ~(1U << 11);   // POS off

    } else { // more than 2 bytes left to receive
        i2c1_ClearAddr();

        // all bytes except the last 3: read each one when it arrives
        while (length - i > 3) {
            if (!i2c1_WaitFlag(1U << 6)) {   // RXNE
                i2c1_Stop();
                return false;
            }
            buffer[i] = I2C1_DR;
            i++;
        }

        // last 3 bytes: byte N-2 in DR, N-1 in the shift register
        if (!i2c1_WaitFlag(1U << 2)) {   // BTF
            i2c1_Stop();
            return false;
        }
        I2C1_CR1 &= ~(1U << 10);    // NACK for byte N
        buffer[i] = I2C1_DR;     // byte N-2
        i++;

        // byte N-1 in DR, N in the shift register
        if (!i2c1_WaitFlag(1U << 2)) {   // BTF
            i2c1_Stop();
            return false;
        }
        i2c1_Stop();
        buffer[i] = I2C1_DR;     // byte N-1
        buffer[i + 1] = I2C1_DR; // byte N
    }
    return true;
}
