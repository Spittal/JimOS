/*
 * Drawing for the OP-1 images (hello, diagnostics): rectangles and 5x7 text
 * into a rotated frame (op1_display.h), with core/gfx's font. Private to
 * platform/op1/src. JimOS itself draws with core/gfx and core/ui; these
 * serve the diagnostic images and the hello image.
 */
#ifndef JIM_OP1_SCREEN_TEXT_H
#define JIM_OP1_SCREEN_TEXT_H

#include <stdint.h>

#include "jim/gfx.h" /* colours, jim_glyph, jim_hex, jim_decimal */
#include "jim/platform/op1_display.h"

typedef struct jim_op1_canvas {
    jim_rgb565 *frame;
    jim_op1_screen screen;
} jim_op1_canvas;

/* x0..x1-1, y0..y1-1, clipped to the screen. */
void jim_op1_fill(const jim_op1_canvas *c, int x0, int y0, int x1, int y1, jim_rgb565 colour);
/* Upper-case letters, digits, space and - : . ? / = ; others draw as a box. Each character is 6*scale wide. */
void jim_op1_text(const jim_op1_canvas *c, int x, int y, int scale, const char *s, jim_rgb565 colour);
/* The eight colour bars, left to right: white, yellow, cyan, green, magenta, red, blue, black. */
void jim_op1_bars(const jim_op1_canvas *c, int y0, int y1);

#endif
