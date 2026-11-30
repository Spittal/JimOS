#include "screen_text.h"

#include <stddef.h>

void jim_op1_fill(const jim_op1_canvas *c, int x0, int y0, int x1, int y1, jim_rgb565 colour)
{
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > c->screen.width) x1 = c->screen.width;
    if (y1 > c->screen.height) y1 = c->screen.height;
    for (int x = x0; x < x1; x++) {
        for (int y = y0; y < y1; y++) {
            *jim_op1_display_pixel(c->frame, c->screen, x, y) = colour;
        }
    }
}

void jim_op1_text(const jim_op1_canvas *c, int x, int y, int scale, const char *s, jim_rgb565 colour)
{
    for (; *s; s++, x += 6 * scale) {
        const uint8_t *rows = jim_glyph(*s);
        for (int row = 0; row < 7; row++) {
            for (int col = 0; col < 5; col++) {
                if (rows[row] & (0x10 >> col)) {
                    jim_op1_fill(c, x + col * scale, y + row * scale, x + (col + 1) * scale, y + (row + 1) * scale, colour);
                }
            }
        }
    }
}

void jim_op1_bars(const jim_op1_canvas *c, int y0, int y1)
{
    static const jim_rgb565 bars[8] = { JIM_WHITE, JIM_YELLOW, JIM_CYAN, JIM_GREEN,
                                        JIM_MAGENTA, JIM_RED, JIM_BLUE, JIM_BLACK };
    const int w = c->screen.width;
    for (int i = 0; i < 8; i++) {
        jim_op1_fill(c, i * w / 8, y0, (i + 1) * w / 8, y1, bars[i]);
    }
}
