/*
 * Drawing for the OP-1 images (hello, diagnostics): rectangles and 5x7 text
 * into a rotated frame (op1_display.h). Private to platform/op1/src.
 */
#ifndef JIM_OP1_SCREEN_TEXT_H
#define JIM_OP1_SCREEN_TEXT_H

#include <stdint.h>

#include "jim/platform/op1_display.h"

#define JIM_WHITE 0xFFFFu
#define JIM_BLACK 0x0000u
#define JIM_RED 0xF800u
#define JIM_GREEN 0x07E0u
#define JIM_BLUE 0x001Fu
#define JIM_YELLOW 0xFFE0u
#define JIM_CYAN 0x07FFu
#define JIM_MAGENTA 0xF81Fu

typedef struct jim_canvas {
    jim_rgb565 *frame;
    jim_op1_screen screen;
} jim_canvas;

/* x0..x1-1, y0..y1-1, clipped to the screen. */
void jim_fill(const jim_canvas *c, int x0, int y0, int x1, int y1, jim_rgb565 colour);
/* Upper-case letters, digits, space and - : . ? / = ; others draw as a box. Each character is 6*scale wide. */
void jim_text(const jim_canvas *c, int x, int y, int scale, const char *s, jim_rgb565 colour);
/* The eight colour bars, left to right: white, yellow, cyan, green, magenta, red, blue, black. */
void jim_bars(const jim_canvas *c, int y0, int y1);
/* `digits` hex digits of value, then NUL. */
void jim_hex(char *out, uint32_t value, int digits);
/* Decimal, then NUL (at most 10 digits). */
void jim_decimal(char *out, uint32_t value);

#endif
