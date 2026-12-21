/*
 * Drawing for JimOS: a landscape RGB565 canvas (x to the right, y down, as the
 * user sees the screen), rectangles and 5x7 text. Portable: the simulator
 * shows the canvas as it is, the device copies it into the panel's frame.
 */
#ifndef JIM_GFX_H
#define JIM_GFX_H

#include <stdint.h>

typedef uint16_t jim_rgb565;

#define JIM_RGB(r, g, b) ((jim_rgb565)((((r) & 0xF8u) << 8) | (((g) & 0xFCu) << 3) | ((b) >> 3)))

#define JIM_WHITE 0xFFFFu
#define JIM_BLACK 0x0000u
#define JIM_GREY 0x8410u
#define JIM_DARK 0x2104u
#define JIM_RED 0xF800u
#define JIM_GREEN 0x07E0u
#define JIM_BLUE 0x001Fu
#define JIM_YELLOW 0xFFE0u
#define JIM_CYAN 0x07FFu
#define JIM_MAGENTA 0xF81Fu
#define JIM_ORANGE 0xFD20u

/* A rectangle: x0..x1-1, y0..y1-1. */
typedef struct jim_rect {
    int x0, y0, x1, y1;
} jim_rect;

/*
 * A canvas: `width` x `height` pixels of the screen starting at screen position (x0, y0); row y (in screen
 * coordinates) starts at pixels + (y - y0) * stride. Drawing always takes screen coordinates and is clipped to
 * the canvas. A module's draw() gets the whole screen once a frame; the core may hand it a canvas that writes the
 * calls down (`list`, below) and play them into strips in fast memory (E164): so draw through these calls only.
 */
typedef struct jim_canvas {
    jim_rgb565 *pixels;
    int width, height, stride;
    int x0, y0;
    struct jim_list *list; /* or 0. Set: nothing is drawn, the calls are written down (jim_list below); no pixels */
} jim_canvas;

/* Whether the canvas holds any of rows y0..y1-1. No longer needed by a module's draw() (it gets the whole screen,
 * E164); kept for code that draws into a canvas of its own. */
static inline int jim_canvas_rows(const jim_canvas *c, int y0, int y1)
{
    return y1 > c->y0 && y0 < c->y0 + c->height;
}

/* x0..x1-1, y0..y1-1 (screen coordinates), clipped to the canvas. */
void jim_fill(const jim_canvas *c, int x0, int y0, int x1, int y1, jim_rgb565 colour);
/* A one-pixel outline of the same rectangle. */
void jim_frame(const jim_canvas *c, int x0, int y0, int x1, int y1, jim_rgb565 colour);

/* Points in JIM_SUB units, 1/16 pixel, where pixel (x, y) covers x..x+1 and its centre is x + 1/2. Lines, curves and
 * shapes are paths: jim/path.h (stroke and fill, anti-aliased by exact area). */
#define JIM_SUB 16
typedef struct jim_point {
    int16_t x, y; /* JIM_SUB units */
} jim_point;

/* `colour` over the pixel at alpha 0..256 (256 replaces it): a colour mix. */
void jim_blend(jim_rgb565 *pixel, jim_rgb565 colour, int alpha);

/* `w` x `h` pixels from `pixels` (rows `stride` apart) to (x, y), clipped: a picture a screen keeps. With a list
 * the pixels are read when the list is played, so they stay as they are until the frame is presented. */
void jim_image(const jim_canvas *c, const jim_rgb565 *pixels, int stride, int x, int y, int w, int h);

/*
 * A frame written down once and played into any number of canvases (issue #31, E164): a screen is drawn
 * in one call into jim_list_canvas()'s canvas, which holds no pixels; the unit then plays the list into each of its
 * strips (a small canvas in fast memory), where a call costs its pixels in that strip and little else. Played into a
 * canvas, a list leaves the pixels the calls themselves would have. When the words run out `overflow` is set and the
 * list isn't a frame: draw the scene into each canvas instead.
 */
typedef struct jim_list {
    uint16_t *words;
    uint32_t max, used; /* in words */
    int overflow;
    uint32_t calls;
    jim_rect clip; /* the canvas of the last call written */
    uint32_t open; /* a call still growing (a thin stroke's runs), in words from the start */
} jim_list;

jim_canvas jim_list_canvas(jim_list *list, uint16_t *words, uint32_t max_words, int width, int height);
void jim_list_play(const jim_list *list, const jim_canvas *c);
/* 1 when `a` and `b` are the same frame: both whole (neither overflowed), their words equal, and nothing in them read
 * from outside the list when played (an image's pixels may have changed behind its pointer), so either played gives
 * the other's pixels. E199: a screen redrawn with nothing changed (a module animating while still) is then not played
 * again. Stops at the first word that differs. */
int jim_list_same(const jim_list *a, const jim_list *b);
/* jim_list_same for every strip of a screen at once, cheaply: 1 when `a` and `b` give the same pixels in a band's rows
 * (only the calls a canvas of those rows plays, and every clip, compared in order). E201: a strip of a moving screen
 * whose part didn't move (the blocks under FWFFT's picture, the bar under Gears') is then not played again. A list's
 * calls are indexed by the bands of `band_h` rows from row 0 that they touch (one walk of the list), then a band of two
 * indexed lists compared call by call, each in its clip, stopping at the first difference (tests/test_gfx_path.c
 * holds the plain walk it must agree with). A band with more calls than the index holds is never the same. */
#define JIM_LIST_BANDS 10       /* 200 rows of 20 */
#define JIM_LIST_BAND_CALLS 400 /* Gears' frame: 387 calls in all */
typedef struct jim_list_bands {
    int band_h, bands;
    uint16_t count[JIM_LIST_BANDS];
    uint16_t call[JIM_LIST_BANDS][JIM_LIST_BAND_CALLS]; /* where each call is, in words */
    uint16_t clip[JIM_LIST_BANDS][JIM_LIST_BAND_CALLS]; /* where its clip is (0xFFFF: none, the canvas's own) */
} jim_list_bands;
void jim_list_bands_make(const jim_list *list, jim_list_bands *out, int band_h, int bands);
int jim_list_band_same(const jim_list *a, const jim_list_bands *ab, const jim_list *b, const jim_list_bands *bb,
                       int band);
/* jim_list_play for a canvas whose rows lie in band `band` of the list's index (`bands`: made from this list as it
 * is now): the same pixels, from the band's calls alone, where jim_list_play passes over every call of the frame
 * (E389). A band with more calls than the index holds, or a canvas with rows outside the band, is played by
 * jim_list_play. */
void jim_list_play_band(const jim_list *list, const jim_list_bands *bands, int band, const jim_canvas *c);

/* The font (issue #113): 7 pixels high, capitals, proportional. A glyph is 1 to 5 pixels wide (the digits all 4, so a
 * value keeps its place as it changes), a column of space after each. Measure text with jim_text_width, never by its
 * length. */
#define JIM_GLYPH_W 5       /* the widest glyph */
#define JIM_GLYPH_H 7
#define JIM_GLYPH_ADVANCE 6 /* the widest glyph and its space, at scale 1: room for any one character */

/* The glyph for `ch`: seven rows, bit 4 the leftmost column, left-aligned (its width: jim_glyph_width). Lower case
 * draws as upper case (the font's look); characters outside the font as a box. */
const uint8_t *jim_glyph(char ch);
int jim_glyph_width(char ch);
/* Text at scale `scale`, each character its glyph's width and a column, times the scale. Returns the x after the last
 * character (its space included). */
int jim_text(const jim_canvas *c, int x, int y, int scale, const char *s, jim_rgb565 colour);
/* The width jim_text would draw (without the last character's space). */
int jim_text_width(int scale, const char *s);

/* Formatting into caller buffers, NUL-terminated. */
void jim_hex(char *out, uint32_t value, int digits);  /* `digits` hex digits */
int jim_decimal(char *out, int32_t value);            /* returns the length; at most 11 characters */

/* Strings, for code with no libc. jim_str_copy copies at most max - 1 characters and terminates; returns the
 * length copied. jim_str_append appends to the string already in `out`. */
int jim_str_copy(char *out, int max, const char *s);
int jim_str_append(char *out, int max, const char *s);
int jim_str_equal(const char *a, const char *b);

#endif
