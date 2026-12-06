/**
 ******************************************************************************
 * @file           : eyes.h
 * @author         : Alejandro Lopez Azorin
 * @description    : Animated robot eyes on the SSD1306 OLED: expressions,
 *                   smooth transitions and automatic blinking.
 *                   Shapes and timings inspired by RobotEye (fonzu, MIT).
 ******************************************************************************
 */

#ifndef EYES_H
#define EYES_H

typedef enum {
    EYES_CLOSED = 0, // thin horizontal lines, no automatic blinking
    EYES_NORMAL,
    EYES_HAPPY,
    EYES_FOCUSED,
    EYES_SAD
} eyes_expression_t;

// Starts with the eyes closed. Call it after delays_Init() and ssd1306_Init().
void eyes_Init(void);

// Starts a smooth transition from the current shape of the eyes to the expression.
void eyes_SetExpression(eyes_expression_t expression);

// Advances the animation. Call it often from the main loop.
// It only blocks when the eyes have changed, while it sends the frame (~24 ms at 400 kHz).
void eyes_Update(void);

#endif /* EYES_H */
