/**
 ******************************************************************************
 * @file           : ssd1306.c
 * @author         : Alejandro Lopez Azorin
 * @description    : 0.96" 128x64 OLED with SSD1306 controller over I2C1.
 *                   Drawing functions only change a framebuffer in RAM,
 *                   ssd1306_Update() sends it to the screen.
 ******************************************************************************
 */

#include <stdbool.h>
#include <stdint.h>
#include "ssd1306.h"
#include "i2c.h"
#include "delays.h"
#include "font5x7.h"

#define CONTROL_COMMANDS  0x00   // control byte: the following bytes are commands
#define CONTROL_DATA      0x40   // control byte: the following bytes are pixels (GDDRAM)

#define FRAMEBUFFER_SIZE  (SSD1306_WIDTH * SSD1306_HEIGHT / 8)   // 1024 bytes, 1 bit per pixel

// frame[0] is the data control byte, frame[1..1024] the pixels: Update sends it in a single i2c1_Write
static uint8_t frame[1 + FRAMEBUFFER_SIZE];

// Text cursor position
static uint8_t cursor_column = 0;
static uint8_t cursor_line = 0;

static const uint8_t init_commands[] = {
    0xAE,         // display off
    0xD5, 0x80,   // clock divide ratio / oscillator frequency (default)
    0xA8, 0x3F,   // multiplex ratio: 64 rows
    0xD3, 0x00,   // display offset: 0
    0x40,         // start line: 0
    0x8D, 0x14,   // charge pump ON (panel voltage generated from 3.3 V)
    0x20, 0x00,   // horizontal addressing mode
    0xA1,         // segment remap: column 127 = SEG0 (not mirrored)
    0xC8,         // COM scan from bottom to top (not upside down)
    0xDA, 0x12,   // COM pins configuration for 128x64
    0x81, 0xCF,   // contrast
    0xD9, 0xF1,   // pre-charge period (charge pump)
    0xDB, 0x40,   // VCOMH deselect level
    0xA4,         // show the RAM content
    0xA6,         // normal (not inverted)
    0x2E          // scroll off
};


// Sends one command byte (control byte 0x00 + command)
static bool ssd1306_SendCommand(uint8_t command) {
    uint8_t data[2];

    data[0] = CONTROL_COMMANDS;
    data[1] = command;
    return i2c1_Write(SSD1306_ADDRESS, data, 2);
}


bool ssd1306_Init(void) {
    /* 1. Wait for the screen to power up */
    wait(100);

    /* 2. Check that the screen answers */
    if (!i2c1_IsDeviceReady(SSD1306_ADDRESS)) {
        return false;
    }

    /* 3. Configuration commands */
    for (uint16_t i = 0; i < sizeof(init_commands); i++) {
        if (!ssd1306_SendCommand(init_commands[i])) {
            return false;
        }
    }

    /* 4. Clear the screen memory before turning the panel on (no random pixels) */
    ssd1306_Fill(false);
    ssd1306_Update();

    /* 5. Display on */
    return ssd1306_SendCommand(0xAF);
}

void ssd1306_Fill(bool on) {
    uint8_t value;

    if (on) {
        value = 0xFF;
    } else {
        value = 0x00;
    }

    for (uint16_t i = 1; i <= FRAMEBUFFER_SIZE; i++) {
        frame[i] = value;
    }
}

void ssd1306_DrawPixel(uint8_t x, uint8_t y, bool on) {
    if (x >= SSD1306_WIDTH || y >= SSD1306_HEIGHT) {
        return;
    }

    /* Page = y / 8, byte = x + page * 128, bit = y % 8 (+1: frame[0] is the control byte) */
    uint16_t index = 1 + x + (y / 8) * SSD1306_WIDTH;

    if (on) {
        frame[index] |= (1U << (y % 8));
    } else {
        frame[index] &= ~(1U << (y % 8));
    }
}

void ssd1306_FillRect(int16_t x, int16_t y, int16_t w, int16_t h, bool on) {
    /* 1. Keep only the part inside the screen */
    int32_t x_start = x;
    int32_t y_start = y;
    int32_t x_end = (int32_t)x + w;
    int32_t y_end = (int32_t)y + h;

    if (x_start < 0) {
        x_start = 0;
    }
    if (y_start < 0) {
        y_start = 0;
    }
    if (x_end > SSD1306_WIDTH) {
        x_end = SSD1306_WIDTH;
    }
    if (y_end > SSD1306_HEIGHT) {
        y_end = SSD1306_HEIGHT;
    }

    /* 2. Draw it */
    for (int32_t py = y_start; py < y_end; py++) {
        for (int32_t px = x_start; px < x_end; px++) {
            ssd1306_DrawPixel((uint8_t)px, (uint8_t)py, on);
        }
    }
}

// Pixels removed from each side of a row in the corner area. row = 0 is the outer row of the corner.
// Counts the pixels whose center is inside the circle. Doubled coordinates: pixel centers become integers.
static int16_t ssd1306_CornerInset(int16_t r, int16_t row) {
    int32_t d = 2 * (r - row) - 1;
    int32_t limit = 4 * (int32_t)r * r - d * d;
    int16_t pixels = 0;

    while ((2 * pixels + 1) * (2 * pixels + 1) <= limit) {
        pixels++;
    }

    return r - pixels;
}

void ssd1306_FillRoundRect(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r, bool on) {
    if (w <= 0 || h <= 0) {
        return;
    }

    /* 1. Limit the radius */
    if (r < 0) {
        r = 0;
    }
    if (r > w / 2) {
        r = w / 2;
    }
    if (r > h / 2) {
        r = h / 2;
    }

    /* 2. Draw row by row: rows in the corners are shorter, top and bottom are symmetric */
    for (int16_t row = 0; row < h; row++) {
        int16_t edge_row = row;
        int16_t inset = 0;

        if (h - 1 - row < edge_row) {
            edge_row = h - 1 - row;
        }
        if (edge_row < r) {
            inset = ssd1306_CornerInset(r, edge_row);
        }

        ssd1306_FillRect(x + inset, y + row, w - 2 * inset, 1, on);
    }
}

void ssd1306_Update(void) {
    /* 1. Write area = whole screen: columns 0-127, pages 0-7 (resets the write position) */
    ssd1306_SendCommand(0x21);
    ssd1306_SendCommand(0);
    ssd1306_SendCommand(SSD1306_WIDTH - 1);
    ssd1306_SendCommand(0x22);
    ssd1306_SendCommand(0);
    ssd1306_SendCommand(SSD1306_HEIGHT / 8 - 1);

    /* 2. Control byte 0x40 + 1024 pixel bytes in one transfer */
    frame[0] = CONTROL_DATA;
    i2c1_Write(SSD1306_ADDRESS, frame, sizeof(frame));
}

void ssd1306_SetContrast(uint8_t contrast) {
    ssd1306_SendCommand(0x81);
    ssd1306_SendCommand(contrast);
}

void ssd1306_SetInverted(bool inverted) {
    if (inverted) {
        ssd1306_SendCommand(0xA7);
    } else {
        ssd1306_SendCommand(0xA6);
    }
}

void ssd1306_SetDisplayOn(bool on) {
    if (on) {
        ssd1306_SendCommand(0xAF);
    } else {
        ssd1306_SendCommand(0xAE);
    }
}

void ssd1306_SetCursor(uint8_t column, uint8_t line) {
    cursor_column = column;
    cursor_line = line;
}

void ssd1306_DrawChar(char c) {
    /* 1. New line */
    if (c == '\n') {
        cursor_column = 0;
        cursor_line++;
        return;
    }

    /* 2. End of the line reached: continue on the next one. Below the last line nothing is drawn */
    if (cursor_column >= SSD1306_TEXT_COLUMNS) {
        cursor_column = 0;
        cursor_line++;
    }
    if (cursor_line >= SSD1306_TEXT_LINES) {
        return;
    }

    /* 3. Characters not in the font are drawn as a space */
    if (c < FONT_FIRST_CHAR || c > FONT_LAST_CHAR) {
        c = ' ';
    }

    /* 4. Copy the 5 columns of the character + 1 empty column into the page of the line */
    uint16_t index = 1 + cursor_line * SSD1306_WIDTH + cursor_column * (FONT_WIDTH + 1);
    uint16_t font_index = (c - FONT_FIRST_CHAR) * FONT_WIDTH;

    for (uint8_t i = 0; i < FONT_WIDTH; i++) {
        frame[index + i] = font5x7[font_index + i];
    }
    frame[index + FONT_WIDTH] = 0x00;

    /* 5. Move the cursor */
    cursor_column++;
}

void ssd1306_DrawString(const char *s) {
    while (*s != '\0') {
        ssd1306_DrawChar(*s);
        s++;
    }
}

void ssd1306_DrawUInt(uint32_t n) {
    char digits[10]; // the biggest uint32_t (4294967295) has 10 digits
    int count = 0;

    /* Special case: the number 0 */
    if (n == 0) {
        ssd1306_DrawChar('0');
        return;
    }

    /* 1. Extract the digits, from the last one to the first one */
    while (n != 0) {
        digits[count] = '0' + (n % 10);
        n = n / 10;
        count++;
    }

    /* 2. Draw the digits in reverse order (first digit first) */
    for (int i = count - 1; i >= 0; i--) {
        ssd1306_DrawChar(digits[i]);
    }
}

void ssd1306_DrawCharScaled(uint8_t x, uint8_t y, char c, uint8_t scale) {
    /* 1. Characters not in the font are drawn as a space */
    if (c < FONT_FIRST_CHAR || c > FONT_LAST_CHAR) {
        c = ' ';
    }
    uint16_t font_index = (c - FONT_FIRST_CHAR) * FONT_WIDTH;

    /* 2. Every pixel of the 5x7 character (bit row of column col) becomes a block, on or off */
    for (uint8_t col = 0; col < FONT_WIDTH; col++) {
        uint8_t bits = font5x7[font_index + col];

        for (uint8_t row = 0; row < 7; row++) {
            bool on = (bits & (1U << row)) != 0;

            for (uint8_t dy = 0; dy < scale; dy++) {
                for (uint8_t dx = 0; dx < scale; dx++) {
                    uint16_t px = x + col * scale + dx;
                    uint16_t py = y + row * scale + dy;
                    if (px < SSD1306_WIDTH && py < SSD1306_HEIGHT) {
                        ssd1306_DrawPixel(px, py, on);
                    }
                }
            }
        }
    }
}
