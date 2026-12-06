/**
 ******************************************************************************
 * @file           : ssd1306.h
 * @author         : Alejandro Lopez Azorin
 * @description    : 0.96" 128x64 OLED with SSD1306 controller over I2C1.
 *                   Drawing functions only change a framebuffer in RAM,
 *                   ssd1306_Update() sends it to the screen.
 ******************************************************************************
 */

#ifndef SSD1306_H
#define SSD1306_H

#include <stdbool.h>
#include <stdint.h>

#define SSD1306_ADDRESS  0x3C
#define SSD1306_WIDTH    128
#define SSD1306_HEIGHT   64
#define SSD1306_TEXT_COLUMNS  21   // 128 / 6 (5 pixel character + 1 pixel space)
#define SSD1306_TEXT_LINES    8    // one line of text per page

// Sends the initialization commands and clears the screen. Returns false if the screen doesn't answer.
// Call it after delays_Init() and i2c1_Init().
bool ssd1306_Init(void);

// Sets every pixel of the framebuffer on or off (false = clear screen).
void ssd1306_Fill(bool on);

// Sets one pixel of the framebuffer on or off. x = 0-127, y = 0-63, outside is ignored.
void ssd1306_DrawPixel(uint8_t x, uint8_t y, bool on);

// Sets a filled rectangle on or off. x, y = top-left corner in pixels. The part outside the screen is ignored.
void ssd1306_FillRect(int16_t x, int16_t y, int16_t w, int16_t h, bool on);

// Same as ssd1306_FillRect with rounded corners of radius r (limited to half of the shortest side).
void ssd1306_FillRoundRect(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r, bool on);

// Sends the framebuffer to the screen (~93 ms at 100 kHz, ~24 ms at 400 kHz).
void ssd1306_Update(void);

// Set brightness of the whole screen, 0-255.
void ssd1306_SetContrast(uint8_t contrast);

// Inverted = pixels on are shown off and vice versa. The framebuffer is not changed.
void ssd1306_SetInverted(bool inverted);

// Turns the panel on or off (sleep). The screen memory is kept.
void ssd1306_SetDisplayOn(bool on);

// Moves the text cursor. column = 0-20, line = 0-7.
void ssd1306_SetCursor(uint8_t column, uint8_t line);

// Draws a character at the cursor and moves it right. '\n' goes to the next line, unknown characters are drawn as ' '.
void ssd1306_DrawChar(char c);

// Draws a string at the cursor.
void ssd1306_DrawString(const char *s);

// Draws a number at the cursor.
void ssd1306_DrawUInt(uint32_t n);

// Draws a big character: each pixel of the font becomes a scale x scale block. x, y = top-left corner in pixels.
// Doesn't use or move the text cursor. Size = 5*scale x 7*scale pixels.
void ssd1306_DrawCharScaled(uint8_t x, uint8_t y, char c, uint8_t scale);

#endif /* SSD1306_H */
