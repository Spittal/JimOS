#include "jim/gfx.h"

#include "list.h"

#include <stddef.h>

/* The font by character, ' ' to '_' (E389: a glyph is found by its place, not by a search): capitals, digits and
 * some signs; a character it lacks is a box. Proportional (issue #113, E463; the owner, 2026-12-20): each glyph's rows
 * are left-aligned in the 5 bits, its width the columns to its rightmost lit one (a space 3), and the digits all 4
 * wide, so a value doesn't shift as it changes. */
#define AT(ch) [(ch) - ' ']
#define BOX { 0x1F, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1F }
static const uint8_t font[64][JIM_GLYPH_H] = {
    AT('0') = { 0x0C, 0x12, 0x16, 0x1A, 0x12, 0x12, 0x0C }, AT('1') = { 0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E },
    AT('2') = { 0x0C, 0x12, 0x02, 0x04, 0x08, 0x10, 0x1E }, AT('3') = { 0x1C, 0x02, 0x02, 0x0C, 0x02, 0x02, 0x1C },
    AT('4') = { 0x04, 0x0C, 0x14, 0x14, 0x1E, 0x04, 0x04 }, AT('5') = { 0x1E, 0x10, 0x1C, 0x02, 0x02, 0x12, 0x0C },
    AT('6') = { 0x0C, 0x10, 0x10, 0x1C, 0x12, 0x12, 0x0C }, AT('7') = { 0x1E, 0x02, 0x02, 0x04, 0x08, 0x08, 0x08 },
    AT('8') = { 0x0C, 0x12, 0x12, 0x0C, 0x12, 0x12, 0x0C }, AT('9') = { 0x0C, 0x12, 0x12, 0x0E, 0x02, 0x02, 0x0C },
    AT('A') = { 0x0C, 0x12, 0x12, 0x1E, 0x12, 0x12, 0x12 }, AT('B') = { 0x1C, 0x12, 0x12, 0x1C, 0x12, 0x12, 0x1C },
    AT('C') = { 0x0C, 0x12, 0x10, 0x10, 0x10, 0x12, 0x0C }, AT('D') = { 0x1C, 0x12, 0x12, 0x12, 0x12, 0x12, 0x1C },
    AT('E') = { 0x1E, 0x10, 0x10, 0x1C, 0x10, 0x10, 0x1E }, AT('F') = { 0x1E, 0x10, 0x10, 0x1C, 0x10, 0x10, 0x10 },
    AT('G') = { 0x0C, 0x12, 0x10, 0x16, 0x12, 0x12, 0x0E }, AT('H') = { 0x12, 0x12, 0x12, 0x1E, 0x12, 0x12, 0x12 },
    AT('I') = { 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10 }, AT('J') = { 0x02, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C },
    AT('K') = { 0x12, 0x12, 0x14, 0x18, 0x14, 0x12, 0x12 }, AT('L') = { 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1E },
    AT('M') = { 0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11 }, AT('N') = { 0x12, 0x12, 0x1A, 0x16, 0x12, 0x12, 0x12 },
    AT('O') = { 0x0C, 0x12, 0x12, 0x12, 0x12, 0x12, 0x0C }, AT('P') = { 0x1C, 0x12, 0x12, 0x1C, 0x10, 0x10, 0x10 },
    AT('Q') = { 0x0C, 0x12, 0x12, 0x12, 0x12, 0x14, 0x0A }, AT('R') = { 0x1C, 0x12, 0x12, 0x1C, 0x14, 0x12, 0x12 },
    AT('S') = { 0x0E, 0x10, 0x10, 0x0C, 0x02, 0x02, 0x1C }, AT('T') = { 0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04 },
    AT('U') = { 0x12, 0x12, 0x12, 0x12, 0x12, 0x12, 0x0C }, AT('V') = { 0x11, 0x11, 0x11, 0x11, 0x0A, 0x0A, 0x04 },
    AT('W') = { 0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0A }, AT('X') = { 0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11 },
    AT('Y') = { 0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04 }, AT('Z') = { 0x1E, 0x02, 0x04, 0x08, 0x10, 0x10, 0x1E },
    AT(' ') = { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 }, AT('-') = { 0x00, 0x00, 0x00, 0x1C, 0x00, 0x00, 0x00 },
    AT(':') = { 0x00, 0x00, 0x10, 0x00, 0x00, 0x10, 0x00 }, AT('.') = { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10 },
    AT('?') = { 0x0C, 0x12, 0x02, 0x04, 0x08, 0x00, 0x08 }, AT('/') = { 0x04, 0x04, 0x08, 0x08, 0x08, 0x10, 0x10 },
    AT('=') = { 0x00, 0x00, 0x1C, 0x00, 0x1C, 0x00, 0x00 }, AT('+') = { 0x00, 0x00, 0x08, 0x1C, 0x08, 0x00, 0x00 },
    AT('<') = { 0x00, 0x04, 0x08, 0x10, 0x08, 0x04, 0x00 }, AT('>') = { 0x00, 0x10, 0x08, 0x04, 0x08, 0x10, 0x00 },
    AT('%') = { 0x18, 0x19, 0x02, 0x04, 0x08, 0x13, 0x03 }, AT('(') = { 0x08, 0x10, 0x10, 0x10, 0x10, 0x10, 0x08 },
    AT(')') = { 0x10, 0x08, 0x08, 0x08, 0x08, 0x08, 0x10 }, AT('!') = { 0x10, 0x10, 0x10, 0x10, 0x10, 0x00, 0x10 },
    AT(',') = { 0x00, 0x00, 0x00, 0x00, 0x00, 0x08, 0x10 }, AT('\'') = { 0x10, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00 },
    AT('_') = { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1E }, AT('#') = { 0x00, 0x0A, 0x1F, 0x0A, 0x1F, 0x0A, 0x00 },
    AT('&') = { 0x08, 0x14, 0x14, 0x08, 0x15, 0x12, 0x0D },
    AT('"') = BOX, AT('$') = BOX, AT('*') = BOX, AT(';') = BOX, AT('@') = BOX,
    AT('[') = BOX, AT('\\') = BOX, AT(']') = BOX, AT('^') = BOX,
};
static const uint8_t unknown[JIM_GLYPH_H] = BOX;
/* Each glyph's width in pixels, ' ' to '_' (tests/test_gfx_text.c checks them against the rows). */
static const uint8_t font_width[64] = {
    3, 1, 5, 5, 5, 5, 5, 1, 2, 2, 5, 3, 2, 3, 1, 3, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 1, 5, 3, 3, 3, 4,
    5, 4, 4, 4, 4, 4, 4, 4, 4, 1, 4, 4, 4, 5, 4, 4, 4, 4, 4, 4, 5, 4, 5, 5, 5, 5, 4, 5, 5, 5, 5, 4,
};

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

static unsigned glyph_at(char ch)
{
    unsigned at = (unsigned char)ch;
    if (at >= 'a' && at <= 'z') {
        at -= 'a' - 'A';
    }
    return at - ' ';
}

const uint8_t *jim_glyph(char ch)
{
    const unsigned at = glyph_at(ch);
    return at < sizeof font / sizeof font[0] ? font[at] : unknown;
}

int jim_glyph_width(char ch)
{
    const unsigned at = glyph_at(ch);
    return at < sizeof font_width ? font_width[at] : JIM_GLYPH_W;
}

/* A character's advance at scale 1: its width and a column of space. */
static int advance(char ch)
{
    return jim_glyph_width(ch) + 1;
}

/* E389: a glyph at scale 1, some of it on the canvas: the rows and columns the canvas has, a pixel stored for each
 * lit one (it was a jim_fill a pixel, clipped each time). */
static void glyph_small(const jim_canvas *c, int x, int y, const uint8_t *rows, jim_rgb565 colour)
{
    const int left = c->x0 - x, right = x + JIM_GLYPH_W - (c->x0 + c->width); /* columns off the canvas, if > 0 */
    unsigned on = 0x1Fu;
    if (left > 0) {
        on >>= left;
    }
    if (right > 0) {
        on = (on >> right) << right;
    }
    int r0 = c->y0 - y, r1 = c->y0 + c->height - y;
    r0 = r0 < 0 ? 0 : r0;
    r1 = r1 > JIM_GLYPH_H ? JIM_GLYPH_H : r1;
    jim_rgb565 *p = c->pixels + (y + r0 - c->y0) * c->stride + (x - c->x0);
    for (int r = r0; r < r1; r++, p += c->stride) {
        const unsigned bits = rows[r] & on;
        if (bits & 0x10u) p[0] = colour;
        if (bits & 0x08u) p[1] = colour;
        if (bits & 0x04u) p[2] = colour;
        if (bits & 0x02u) p[3] = colour;
        if (bits & 0x01u) p[4] = colour;
    }
}

/* Larger: each run of lit squares in a row of the glyph is one rectangle, clipped and stored here. Not inlined:
 * in jim_text's loop with the small one it ran out of registers (7 % slower). */
static __attribute__((noinline)) void glyph_large(const jim_canvas *c, int x, int y, int scale, const uint8_t *rows,
                                                  jim_rgb565 colour)
{
    const int cx0 = c->x0, cx1 = c->x0 + c->width, stride = c->stride;
    for (int row = 0; row < JIM_GLYPH_H; row++, y += scale) {
        unsigned bits = rows[row];
        const int ya = y < c->y0 ? c->y0 : y, yb = y + scale > c->y0 + c->height ? c->y0 + c->height : y + scale;
        if (ya >= yb) {
            continue;
        }
        jim_rgb565 *const top = c->pixels + (ya - c->y0) * stride;
        for (int col = 0; bits;) {
            for (; !(bits & 0x10u); bits <<= 1) {
                col++;
            }
            int xa = x + col * scale;
            for (; bits & 0x10u; bits = (bits << 1) & 0x1Fu) {
                col++;
            }
            int xb = x + col * scale;
            xa = xa < cx0 ? cx0 : xa;
            xb = xb > cx1 ? cx1 : xb;
            if (xa >= xb) {
                continue;
            }
            /* a column at a time: its few rows are a loop of plain stores */
            for (jim_rgb565 *at = top + (xa - cx0), *const end = at + (xb - xa); at < end; at++) {
                jim_rgb565 *p = at;
                for (int n = yb - ya; n > 0; n--, p += stride) {
                    *p = colour;
                }
            }
        }
    }
}

int jim_text(const jim_canvas *c, int x, int y, int scale, const char *s, jim_rgb565 colour)
{
    /* E87: on the unit the scene is drawn once per 32 x 32 tile, so most text lies outside the canvas: skip what
     * can't touch it, a line or a character at a time, before testing pixels. */
    const int outside_rows = y >= c->y0 + c->height || y + JIM_GLYPH_H * scale <= c->y0;
    if (c->list) {
        return jim_list_text(c, x, y, scale, s, colour, outside_rows);
    }
    for (; *s; x += advance(*s) * scale, s++) {
        if (outside_rows || x >= c->x0 + c->width || x + JIM_GLYPH_W * scale <= c->x0) {
            continue;
        }
        if (scale == 1) {
            glyph_small(c, x, y, jim_glyph(*s), colour);
        } else {
            glyph_large(c, x, y, scale, jim_glyph(*s), colour);
        }
    }
    return x;
}

int jim_text_width(int scale, const char *s)
{
    int w = 0;
    for (; *s; s++) {
        w += advance(*s);
    }
    return w ? (w - 1) * scale : 0;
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
    /* The size by a mask, not by `value < 0 ? -value : value`: the compiler makes the Blackfin's ABS of that, which
     * stops at 2147483647 (E389: it began to when the division below changed; test_ui's -2147483648 caught it). */
    const uint32_t bits = (uint32_t)value, minus = 0u - (bits >> 31);
    uint32_t magnitude = (bits ^ minus) + (minus & 1u);
    do {
        /* E389: a tenth by a multiply where that is exact (under 81,920: a page's numbers), not libgcc's division
         * twice a digit (the Blackfin has no divider: about 200 cycles each) */
        const uint32_t tenth = magnitude < 81920u ? (magnitude * 52429u) >> 19 : magnitude / 10u;
        digits[n++] = (char)('0' + (magnitude - tenth * 10u));
        magnitude = tenth;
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
