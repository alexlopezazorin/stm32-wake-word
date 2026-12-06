/**
 ******************************************************************************
 * @file           : uart.h
 * @author         : Alejandro Lopez Azorin
 * @description    : control of the USART2 (PA2 TX / PA3 RX) of the NUCLEO-F401RE, connected to the ST-LINK virtual COM port. 115200 8N1.
 ******************************************************************************
 */

#ifndef UART_H
#define UART_H

#include <stdbool.h>
#include <stdint.h>

void uart2_Init(void);
void uart2_SendChar(char c);
void uart2_SendUInt(uint32_t n);
void uart2_SendInt(int32_t n);
void uart2_SendFloat(float value, uint8_t decimals);
void uart2_SendString(const char *s);
char uart2_ReceiveChar(void);
void uart2_ReceiveLine(char *buffer, int size);
bool uart2_IsDataAvailable(void);

/* Optional: receive by interrupt into a ring buffer instead of polling. Call it after uart2_Init(). The receive functions above then read from the buffer */
void uart2_EnableRxInterrupt(void);

#endif
