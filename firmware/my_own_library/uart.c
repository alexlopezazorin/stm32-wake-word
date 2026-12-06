/**
 ******************************************************************************
 * @file           : uart.c
 * @author         : Alejandro Lopez Azorin
 * @description    : control of the USART2 (PA2 TX / PA3 RX) of the NUCLEO-F401RE, connected to the ST-LINK virtual COM port. 115200 8N1.
 ******************************************************************************
 */

#include <stdint.h>
#include "uart.h"
#include "clock.h"

#define RCC_AHB1ENR    (*(volatile uint32_t*)0x40023830)
#define GPIOA_MODER    (*(volatile uint32_t*)0x40020000)
#define GPIOA_OTYPER   (*(volatile uint32_t*)0x40020004)
#define GPIOA_OSPEEDR  (*(volatile uint32_t*)0x40020008)
#define GPIOA_PUPDR    (*(volatile uint32_t*)0x4002000C)
#define GPIOA_AFRL     (*(volatile uint32_t*)0x40020020)

#define RCC_APB1ENR    (*(volatile uint32_t*)0x40023840)
#define USART2_SR      (*(volatile uint32_t*)0x40004400)
#define USART2_DR      (*(volatile uint32_t*)0x40004404)
#define USART2_BRR     (*(volatile uint32_t*)0x40004408)
#define USART2_CR1     (*(volatile uint32_t*)0x4000440C)
#define USART2_CR2     (*(volatile uint32_t*)0x40004410)

#define NVIC_ISER1     (*(volatile uint32_t*)0xE000E104)

#define TX_PIN 2U // TX is connected to PA2
#define RX_PIN 3U // RX is connected to PA3

// Ring buffer for the received characters (only used after uart2_EnableRxInterrupt()).
// One position is always left empty to tell "full" from "empty", so it stores RX_BUFFER_SIZE - 1 characters.
#define RX_BUFFER_SIZE 64U

static volatile char rx_buffer[RX_BUFFER_SIZE];
static volatile uint32_t rx_head = 0; // next position to write. Written only by the interrupt
static volatile uint32_t rx_tail = 0; // next position to read. Written only by main (receive functions)
static bool rx_interrupt_enabled = false;

#define UART2_BAUD     115200UL

void uart2_Init(void){
    /* 1. Enable the clock of GPIOA */
    RCC_AHB1ENR |= (1U << 0);
    (void)RCC_AHB1ENR; // dummy read: delay until the clock is enabled (RCC errata)

    /* 2. Alternate function AF7 on PA2 and PA3, before switching the pins to AF mode */
    GPIOA_AFRL &= ~((0xFU << (TX_PIN * 4)) | (0xFU << (RX_PIN * 4)));
    GPIOA_AFRL |=  (7U << (TX_PIN * 4)) | (7U << (RX_PIN * 4)); // AF7 = USART1/USART2

    /* 3. TX output type: push-pull (0) */
    GPIOA_OTYPER &= ~(1U << TX_PIN);

    /* 4. TX speed: low (00), more than enough for 115200 baud */
    GPIOA_OSPEEDR &= ~(3U << (TX_PIN * 2));

    /* 5. Pull-up (01) on TX and RX*/
    GPIOA_PUPDR &= ~((3U << (TX_PIN * 2)) | (3U << (RX_PIN * 2)));
    GPIOA_PUPDR |=  (1U << (TX_PIN * 2)) | (1U << (RX_PIN * 2));

    /* 6. Mode: alternate function (AF) (10) on PA2 and PA3 */
    GPIOA_MODER &= ~((3U << (TX_PIN * 2)) | (3U << (RX_PIN * 2)));
    GPIOA_MODER |=  (2U << (TX_PIN * 2)) | (2U << (RX_PIN * 2));

    /* 7. Enable the clock of USART2 (APB1, bit 17) */
    RCC_APB1ENR |= (1U << 17);
    (void)RCC_APB1ENR; // dummy read: delay until the clock is enabled (RCC errata)

    /* 8. USART disabled while configuring */
    USART2_CR1 = 0;

    /* 9. 1 stop bit */
    USART2_CR2 &= ~(3U << 12);

    /* 10. Baud rate from the APB1 clock (USART2 bus) */
    USART2_BRR = (clock_GetPclk1Hz() + UART2_BAUD / 2U) / UART2_BAUD;

    /* 11. Enable receiver, transmitter and finally the USART */
    USART2_CR1 = (1U << 2) | (1U << 3) | (1U << 13);
}


void uart2_SendChar(char c){
    while (!(USART2_SR & (1U << 7))) {
        // wait until the data register is empty = wait until the last character has been sent
    }
    USART2_DR = (uint8_t)c; // writing DR
}

void uart2_SendUInt(uint32_t n){
    char digits[10]; // the biggest uint32_t (4294967295) has 10 digits
    int count = 0;   // number of digits stored in the array

    /* Special case: the number 0 */
    if (n == 0) {
        uart2_SendChar('0');
        return;
    }

    /* 1. Extract the digits, from the last one to the first one */
    while (n != 0) {
        digits[count] = '0' + (n % 10); // converted to ASCII the last digit
        n = n / 10;                     // remove the last digit
        count++;
    }

    /* 2. Send the digits in reverse order (first digit first) */
    for (int i = count - 1; i >= 0; i--) {
        uart2_SendChar(digits[i]);
    }
}

void uart2_SendInt(int32_t n){
    /* 1. Positive numbers: same as uart2_SendUInt */
    if (n >= 0) {
        uart2_SendUInt(n);
        return;
    }

    /* 2. Negative numbers: send the sign, then the absolute value.
          -(n + 1) instead of -n, because -(-2147483648) does not fit in an int32_t */
    uart2_SendChar('-');
    uint32_t magnitude = -(n + 1);
    magnitude = magnitude + 1;
    uart2_SendUInt(magnitude);
}

void uart2_SendFloat(float value, uint8_t decimals){
    /* 1. Sign. Done apart from the integer part, so -0.5 is sent as "-0.5" and not "0.5" */
    if (value < 0.0f) {
        uart2_SendChar('-');
        value = -value;
    }

    /* 2. Integer part, same as uart2_SendUInt */
    uint32_t integer_part = (uint32_t)value;
    float fraction = value - (float)integer_part;
    uart2_SendUInt(integer_part);

    /* 3. Decimals, one by one: multiply by 10 and take the integer part (truncated, not rounded) */
    if (decimals == 0) {
        return;
    }
    uart2_SendChar('.');
    for (uint8_t i = 0; i < decimals; i++) {
        fraction = fraction * 10.0f;
        uint32_t digit = (uint32_t)fraction;
        uart2_SendChar('0' + digit);
        fraction = fraction - (float)digit;
    }
}


void uart2_SendString(const char *s){
    while (*s != '\0') {
        uart2_SendChar(*s);
        s++;
    }
}


char uart2_ReceiveChar(void){
    if (rx_interrupt_enabled) {
        while (rx_head == rx_tail) {
            // wait until the interrupt puts a character in the buffer
        }

        char c = rx_buffer[rx_tail]; // 1. first read the character...

        uint32_t next = rx_tail + 1; // 2. ...then free its position
        if (next == RX_BUFFER_SIZE) {
            next = 0; // back to the beginning of the array
        }
        rx_tail = next;

        return c;
    } else { // for uart usage without interrupts
        while (!(USART2_SR & (1U << 5))) {
            // wait until a character has been received
        }
        return (char)(USART2_DR & 0xFFU); // reading DR
    }
}

void uart2_ReceiveLine(char *buffer, int size){
    int count = 0;

    /* 1. Store the received characters until Enter ('\r') is pressed */
    while (1) {
        char c = uart2_ReceiveChar();

        if (c == '\r') {
            break; // end of the line
        }

        if (c == '\n') {
            continue; // to avoid those terminals which send "\r\n" when Enter is pressed
        }

        if (count < size - 1) {
            buffer[count] = c;
            count++;
            uart2_SendChar(c);
        }
        // if a line bigger than size is sent, the extra characters are discarded
    }

    buffer[count] = '\0'; //End of the string
}

bool uart2_IsDataAvailable(void){
    if (rx_interrupt_enabled) {
        if (rx_head != rx_tail) { // buffer not empty
            return true;
        } else {
            return false;
        }
    }

    if (USART2_SR & (1U << 5)){
        return true;
    }else{
        return false;
    }
}


void uart2_EnableRxInterrupt(void){
    /* 1. Empty ring buffer */
    rx_head = 0;
    rx_tail = 0;

    /* 2. From now on the receive functions read from the buffer, not from DR */
    rx_interrupt_enabled = true;

    /* 3. Enable the RXNE interrupt in the USART (CR1 bit 5: RXNEIE) */
    USART2_CR1 |= (1U << 5);

    /* 4. Enable USART2 in the NVIC (IRQ38 -> ISER1 bit 6) */
    NVIC_ISER1 = (1U << 6);
}

// Called by hardware when a character has been received (vector table in startup file).
// All USART2 events share this handler; only RXNEIE is enabled, so it is RXNE (or ORE, which also uses RXNEIE).
void USART2_IRQHandler(void){
    uint32_t status = USART2_SR; // read SR first: SR then DR is the sequence that clears ORE

    if (status & ((1U << 5) | (1U << 3))) { // RXNE (bit 5) or ORE (bit 3)
        char c = (char)(USART2_DR & 0xFFU); // reading DR clears RXNE (and ORE)

        uint32_t next = rx_head + 1;
        if (next == RX_BUFFER_SIZE) {
            next = 0; // back to the beginning of the array
        }

        if (next != rx_tail) {  // buffer not full
            rx_buffer[rx_head] = c; // 1. first store the character...
            rx_head = next;         // 2. ...then tell main that it is there
        }
        // if the buffer is full, the character is discarded
    }
}