#include "jim/gfx.h"

#include "list.h"

#include <stddef.h>

static const struct {
    char c;
    uint8_t rows[JIM_GLYPH_H];
} font[] = {
    { '0', { 0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E } }, { '1', { 0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E } },
    { '2', { 0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F } }, { '3', { 0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E } },
    { '4', { 0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02 } }, { '5', { 0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E } },
    { '6', { 0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E } }, { '7', { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08 } },
    { '8', { 0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E } }, { '9', { 0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C } },
    { 'A', { 0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11 } }, { 'B', { 0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E } },
    { 'C', { 0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E } }, { 'D', { 0x1C, 0x12, 0x11, 0x11, 0x11, 0x12, 0x1C } },
    { 'E', { 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F } }, { 'F', { 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10 } },
    { 'G', { 0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F } }, { 'H', { 0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11 } },
    { 'I', { 0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E } }, { 'J', { 0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C } },
    { 'K', { 0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11 } }, { 'L', { 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F } },
    { 'M', { 0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11 } }, { 'N', { 0x11, 0x11, 0x19, 0x15, 0x13, 0x11, 0x11 } },
    { 'O', { 0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E } }, { 'P', { 0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10 } },
    { 'Q', { 0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D } }, { 'R', { 0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11 } },
    { 'S', { 0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E } }, { 'T', { 0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04 } },
    { 'U', { 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E } }, { 'V', { 0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04 } },
    { 'W', { 0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0A } }, { 'X', { 0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11 } },
    { 'Y', { 0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04 } }, { 'Z', { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F } },
    { ' ', { 0, 0, 0, 0, 0, 0, 0 } },                     { '-', { 0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00 } },
    { ':', { 0x00, 0x0C, 0x0C, 0x00, 0x0C, 0x0C, 0x00 } }, { '.', { 0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C } },
    { '?', { 0x0E, 0x11, 0x01, 0x02, 0x04, 0x00, 0x04 } }, { '/', { 0x01, 0x01, 0x02, 0x04, 0x08, 0x10, 0x10 } },
    { '=', { 0x00, 0x00, 0x1F, 0x00, 0x1F, 0x00, 0x00 } }, { '+', { 0x00, 0x04, 0x04, 0x1F, 0x04, 0x04, 0x00 } },
    { '<', { 0x02, 0x04, 0x08, 0x10, 0x08, 0x04, 0x02 } }, { '>', { 0x08, 0x04, 0x02, 0x01, 0x02, 0x04, 0x08 } },
    { '%', { 0x18, 0x19, 0x02, 0x04, 0x08, 0x13, 0x03 } }, { '(', { 0x02, 0x04, 0x08, 0x08, 0x08, 0x04, 0x02 } },
    { ')', { 0x08, 0x04, 0x02, 0x02, 0x02, 0x04, 0x08 } }, { '!', { 0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x04 } },
    { ',', { 0x00, 0x00, 0x00, 0x00, 0x0C, 0x04, 0x08 } }, { '\'', { 0x04, 0x04, 0x08, 0x00, 0x00, 0x00, 0x00 } },
    { '_', { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1F } }, { '#', { 0x0A, 0x0A, 0x1F, 0x0A, 0x1F, 0x0A, 0x0A } },
    { '&', { 0x0C, 0x12, 0x14, 0x08, 0x15, 0x12, 0x0D } },
};
static const uint8_t unknown[JIM_GLYPH_H] = { 0x1F, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1F };

/* RGB565 split so one 32-bit multiply blends all three channels: green high, red and blue low. */
static uint32_t spread(jim_rgb565 c)
{
    return ((uint32_t)c | ((uint32_t)c << 16)) & 0x07E0F81Fu;
}

void jim_blend(jim_rgb565 *pixel, jim_rgb565 colour, int alpha)
{
    if (alpha <= 0) {
        return;
    }
    if (alpha >= 256) {
        *pixel = colour;
        return;
    }
    /* 0..32: each channel times it stays in its lane (green, 6 bits at bit 21, reaches bit 31) */
    const uint32_t a = (uint32_t)alpha >> 3;
    const uint32_t mixed = ((spread(colour) * a + spread(*pixel) * (32u - a)) >> 5) & 0x07E0F81Fu;
    *pixel = (jim_rgb565)(mixed | (mixed >> 16));
}

void jim_fill(const jim_canvas *c, int x0, int y0, int x1, int y1, jim_rgb565 colour)
{
    if (x0 < c->x0) x0 = c->x0;
    if (y0 < c->y0) y0 = c->y0;
    if (x1 > c->x0 + c->width) x1 = c->x0 + c->width;
    if (y1 > c->y0 + c->height) y1 = c->y0 + c->height;
    if (c->list) {
        jim_list_fill(c, x0, y0, x1, y1, colour);
        return;
    }
    if (x0 >= x1 || y0 >= y1) {
        return; /* outside the canvas */
    }
    if (x1 - x0 == 1) { /* E201: a column (Gears' walls under a slanted edge): a pixel a row, no row set up */
        jim_rgb565 *p = c->pixels + (y0 - c->y0) * c->stride + (x0 - c->x0);
        for (int y = y0; y < y1; y++, p += c->stride) {
            *p = colour;
        }
        return;
    }
    const uint32_t two = (uint32_t)colour | (uint32_t)colour << 16;
    for (int y = y0; y < y1; y++) {
        jim_rgb565 *p = c->pixels + (y - c->y0) * c->stride + (x0 - c->x0);
        int n = x1 - x0;
        if (n > 0 && ((uintptr_t)p & 2u)) { /* to a word boundary */
            *p++ = colour;
            n--;
        }
        uint32_t *w = (uint32_t *)(void *)p; /* E171: two pixels a store (the strips' clears, a frame's most) */
        for (; n >= 2; n -= 2) {
            *w++ = two;
        }
        if (n) {
            *(jim_rgb565 *)(void *)w = colour;
        }
    }
}

void jim_frame(const jim_canvas *c, int x0, int y0, int x1, int y1, jim_rgb565 colour)
{
    jim_fill(c, x0, y0, x1, y0 + 1, colour);
    jim_fill(c, x0, y1 - 1, x1, y1, colour);
    jim_fill(c, x0, y0, x0 + 1, y1, colour);
    jim_fill(c, x1 - 1, y0, x1, y1, colour);
}

const uint8_t *jim_glyph(char ch)
{
    if (ch >= 'a' && ch <= 'z') {
        ch = (char)(ch - 'a' + 'A');
    }
    for (size_t g = 0; g < sizeof font / sizeof font[0]; g++) {
        if (font[g].c == ch) {
            return font[g].rows;
        }
    }
    return unknown;
}

int jim_text(const jim_canvas *c, int x, int y, int scale, const char *s, jim_rgb565 colour)
{
    /* E87: on the unit the scene is drawn once per 32 x 32 tile, so most text lies outside the canvas: skip what
     * can't touch it, a line or a character at a time, before testing pixels. */
    const int outside_rows = y >= c->y0 + c->height || y + JIM_GLYPH_H * scale <= c->y0;
    if (c->list) {
        return jim_list_text(c, x, y, scale, s, colour, outside_rows);
    }
    for (; *s; s++, x += JIM_GLYPH_ADVANCE * scale) {
        if (outside_rows || x >= c->x0 + c->width || x + JIM_GLYPH_W * scale <= c->x0) {
            continue;
        }
        const uint8_t *rows = jim_glyph(*s);
        for (int row = 0; row < JIM_GLYPH_H; row++) {
            for (int col = 0; col < JIM_GLYPH_W; col++) {
                if (rows[row] & (0x10 >> col)) {
                    jim_fill(c, x + col * scale, y + row * scale, x + (col + 1) * scale, y + (row + 1) * scale,
                             colour);
                }
            }
        }
    }
    return x;
}

int jim_text_width(int scale, const char *s)
{
    int n = 0;
    while (s[n]) {
        n++;
    }
    return n ? (n * JIM_GLYPH_ADVANCE - 1) * scale : 0;
}

void jim_hex(char *out, uint32_t value, int digits)
{
    for (int i = digits - 1; i >= 0; i--, value >>= 4) {
        out[i] = "0123456789ABCDEF"[value & 15u];
    }
    out[digits] = 0;
}

int jim_decimal(char *out, int32_t value)
{
    char digits[11];
    int n = 0, len = 0;
    uint32_t magnitude = value < 0 ? 0u - (uint32_t)value : (uint32_t)value;
    do {
        digits[n++] = (char)('0' + magnitude % 10u);
        magnitude /= 10u;
    } while (magnitude);
    if (value < 0) {
        out[len++] = '-';
    }
    while (n) {
        out[len++] = digits[--n];
    }
    out[len] = 0;
    return len;
}

int jim_str_copy(char *out, int max, const char *s)
{
    int n = 0;
    while (s[n] && n < max - 1) {
        out[n] = s[n];
        n++;
    }
    out[n] = 0;
    return n;
}

int jim_str_append(char *out, int max, const char *s)
{
    int n = 0;
    while (out[n]) {
        n++;
    }
    return n + jim_str_copy(out + n, max - n, s);
}

int jim_str_equal(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}
