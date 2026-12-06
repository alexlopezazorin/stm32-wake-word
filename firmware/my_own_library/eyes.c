/**
 ******************************************************************************
 * @file           : eyes.c
 * @author         : Alejandro Lopez Azorin
 * @description    : Animated robot eyes on the SSD1306 OLED: expressions,
 *                   smooth transitions and automatic blinking.
 *                   Shapes and timings inspired by RobotEye (fonzu, MIT).
 ******************************************************************************
 */

#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "eyes.h"
#include "delays.h"
#include "ssd1306.h"

#define LEFT_EYE_CENTER_X   44
#define RIGHT_EYE_CENTER_X  84

#define FRAME_PERIOD_MS      50U   // 20 FPS at most
#define TRANSITION_MS        500U
#define BLINK_CLOSE_MS       200U
#define BLINK_HOLD_MS        45U
#define BLINK_OPEN_MS        100U
#define BLINK_INTERVAL_MIN   2000U
#define BLINK_INTERVAL_MAX   6000U
#define BLINK_EXPAND_PX      4

#define PROGRESS_MAX         1000   // animation progress goes from 0 to 1000

// Both eyes share the shape. The slope is mirrored in the right eye.
typedef struct {
    int16_t y; // top row. x doesn't need to be declared as we draw the eyes always simetrically in the x-axis
    int16_t w;
    int16_t h;
    int16_t r; // corner radius
    int16_t top_cut; // rows erased at the top
    int16_t bottom_cut; // rows erased at the bottom
    int16_t slope; // height of the triangle erased under top_cut, on the outer side. Used for sad animation
} eye_shape_t;

// Same order as eyes_expression_t
static const eye_shape_t shapes[] = {
    { 30, 32,  4,  2,  0,  0, 0 }, // closed
    { 16, 32, 32, 10,  0,  0, 0 }, // normal
    { 16, 32, 32, 10,  0, 20, 0 }, // happy
    { 24, 32, 16,  5,  0,  0, 0 }, // focused
    { 28, 32, 32, 10, 16,  0, 8 }  // sad
};

static eyes_expression_t expression;
static eye_shape_t from_shape; // shape where the transition started
static eye_shape_t drawn_shape; // shape on the screen

static bool transition_active;
static bool transition_pending; // the first eyes_Update() of the transition starts its time
static uint32_t transition_start;

static bool blink_active;
static uint32_t blink_start;
static uint32_t next_blink;

static uint32_t last_frame;
static uint32_t random_state = 0x2545F491U;


// xorshift32 pseudo-random generator
static uint32_t eyes_Random(uint32_t min, uint32_t max) {
    random_state ^= random_state << 13;
    random_state ^= random_state >> 17;
    random_state ^= random_state << 5;

    return min + random_state % (max - min + 1U);
}

static void eyes_ScheduleBlink(uint32_t now) {
    next_blink = now + eyes_Random(BLINK_INTERVAL_MIN, BLINK_INTERVAL_MAX);
}

// Receives the % of time transcurred. Returns the % of movement that the animation should have.
// Input and output go from 0 to PROGRESS_MAX.
static int32_t eyes_Ease(int32_t t) {
    if (t < PROGRESS_MAX / 2) {
        return 2 * t * t / PROGRESS_MAX; // first half of transitions: accelerate the animation
    }

    int32_t remaining = PROGRESS_MAX - t;
    return PROGRESS_MAX - 2 * remaining * remaining / PROGRESS_MAX; // second half of transitions: decelerate
}

static int16_t eyes_Lerp(int16_t a, int16_t b, int32_t t) {
    return (int16_t)(a + ((int32_t)b - a) * t / PROGRESS_MAX);
}

static eye_shape_t eyes_LerpShape(const eye_shape_t *a, const eye_shape_t *b, int32_t t) {
    eye_shape_t shape;

    shape.y = eyes_Lerp(a->y, b->y, t);
    shape.w = eyes_Lerp(a->w, b->w, t);
    shape.h = eyes_Lerp(a->h, b->h, t);
    shape.r = eyes_Lerp(a->r, b->r, t);
    shape.top_cut = eyes_Lerp(a->top_cut, b->top_cut, t);
    shape.bottom_cut = eyes_Lerp(a->bottom_cut, b->bottom_cut, t);
    shape.slope = eyes_Lerp(a->slope, b->slope, t);

    return shape;
}

// Applies the blink to a shape: it becomes a line, a bit wider, around its own center.
static eye_shape_t eyes_ApplyBlink(const eye_shape_t *shape, int32_t amount) {
    eye_shape_t line = { 0 };

    line.y = (int16_t)(shape->y + shape->h / 2 - 2);
    line.w = (int16_t)(shape->w + 2 * BLINK_EXPAND_PX);
    line.h = 4;
    line.r = 2;

    return eyes_LerpShape(shape, &line, amount);
}

// Returns how closed the eyes are at this point of the blink, or -1 if the blink has finished.
static int32_t eyes_BlinkAmount(uint32_t elapsed) {
    if (elapsed < BLINK_CLOSE_MS) {
        return eyes_Ease((int32_t)(elapsed * PROGRESS_MAX / BLINK_CLOSE_MS));
    }
    elapsed -= BLINK_CLOSE_MS;

    if (elapsed < BLINK_HOLD_MS) {
        return PROGRESS_MAX;
    }
    elapsed -= BLINK_HOLD_MS;

    if (elapsed < BLINK_OPEN_MS) {
        return PROGRESS_MAX - eyes_Ease((int32_t)(elapsed * PROGRESS_MAX / BLINK_OPEN_MS));
    }

    return -1;
}

static void eyes_DrawEye(const eye_shape_t *shape, int16_t center_x, bool outer_is_left) {
    int16_t x = (int16_t)(center_x - shape->w / 2);
    int16_t slope_y = (int16_t)(shape->y + shape->top_cut);

    /* 1. Base shape */
    ssd1306_FillRoundRect(x, shape->y, shape->w, shape->h, shape->r, true);

    /* 2. Horizontal cuts */
    ssd1306_FillRect(x, shape->y, shape->w, shape->top_cut, false);
    ssd1306_FillRect(x, (int16_t)(shape->y + shape->h - shape->bottom_cut), shape->w, shape->bottom_cut, false);

    /* 3. Slope: every row erases a shorter part, starting from the outer side */
    for (int16_t row = 0; row < shape->slope; row++) {
        int16_t erased = (int16_t)((int32_t)shape->w * (shape->slope - row) / shape->slope);

        if (outer_is_left) {
            ssd1306_FillRect(x, (int16_t)(slope_y + row), erased, 1, false);
        } else {
            ssd1306_FillRect((int16_t)(x + shape->w - erased), (int16_t)(slope_y + row), erased, 1, false);
        }
    }
}

static void eyes_Draw(const eye_shape_t *shape) {
    ssd1306_Fill(false);
    eyes_DrawEye(shape, LEFT_EYE_CENTER_X, true);
    eyes_DrawEye(shape, RIGHT_EYE_CENTER_X, false);
    ssd1306_Update();

    drawn_shape = *shape;
}

void eyes_Init(void) {
    expression = EYES_CLOSED;
    transition_active = false;
    transition_pending = false;
    blink_active = false;
    last_frame = delays_GetMillis();

    eyes_Draw(&shapes[EYES_CLOSED]);
}

void eyes_SetExpression(eyes_expression_t new_expression) {
    if (new_expression == expression) {
        return;
    }

    /* Starts from what is on the screen, so an interrupted animation doesn't jump */
    expression = new_expression;
    from_shape = drawn_shape;
    transition_active = true;
    transition_pending = true;
    blink_active = false;
}

void eyes_Update(void) {
    uint32_t now = delays_GetMillis();

    /* 1. Limit the frame rate */
    if (now - last_frame < FRAME_PERIOD_MS) {
        return;
    }
    last_frame = now;

    /* 2. Shape of the expression or of the transition */
    eye_shape_t shape = shapes[expression];

    if (transition_active) {
        if (transition_pending) {
            transition_start = now;
            transition_pending = false;
        }

        uint32_t elapsed = now - transition_start;

        if (elapsed < TRANSITION_MS) {
            int32_t t = eyes_Ease((int32_t)(elapsed * PROGRESS_MAX / TRANSITION_MS));
            shape = eyes_LerpShape(&from_shape, &shapes[expression], t);
        } else {
            // after TRANSITION_MS time, the transition is finished and program a blink in the future.
            transition_active = false;
            eyes_ScheduleBlink(now);
        }
    }

    /* 3. Blink: only with the eyes open and not during a transition */
    if (!transition_active && expression != EYES_CLOSED) {
        if (!blink_active && (int32_t)(now - next_blink) >= 0) {
            blink_active = true;
            blink_start = now;
        }

        if (blink_active) {
            int32_t amount = eyes_BlinkAmount(now - blink_start);

            if (amount >= 0) {
                shape = eyes_ApplyBlink(&shape, amount);
            } else {
                // after one blink if finished, program a new one.
                blink_active = false;
                eyes_ScheduleBlink(now);
            }
        }
    }

    /* 4. Send the frame only if the eyes have changed */
    if (memcmp(&shape, &drawn_shape, sizeof(shape)) != 0) {
        eyes_Draw(&shape);
    }
}
