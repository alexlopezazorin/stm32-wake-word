/**
 ******************************************************************************
 * @file           : i2c.h
 * @author         : Alejandro Lopez Azorin
 * @description    : I2C1 of the STM32F401RE in master mode by polling.
 *                   PB8 = SCL (Nucleo D15), PB9 = SDA (Nucleo D14), AF4.
 ******************************************************************************
 */

#ifndef I2C_H
#define I2C_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    I2C_SPEED_100KHZ = 0,   // standard mode
    I2C_SPEED_400KHZ = 1    // fast mode
} i2c_speed_t;

// Configures PB8(Nucleo D15)/PB9(Nucleo D14) as AF4 open-drain and turns on I2C1 at the given speed.
void i2c1_Init(i2c_speed_t speed);

// Sends START + address + STOP to the device on address. Returns true if the device answers with ACK.
bool i2c1_IsDeviceReady(uint8_t address);

// Writes 'length' bytes to the device. Returns false on NACK.
bool i2c1_Write(uint8_t address, const uint8_t *data, uint16_t length);

// Reads 'length' bytes from the device into 'buffer'. Returns false on NACK.
bool i2c1_Read(uint8_t address, uint8_t *buffer, uint16_t length);

#endif /* I2C_H */
