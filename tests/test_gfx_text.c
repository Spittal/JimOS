/*
 * Text (jim_text, jim_glyph: core/gfx/src/gfx.c), on the host and on the Blackfin, pixel for pixel against a
 * reference kept here (E389): the font as it was written down first, found by a search, and each lit square of a
 * glyph set a pixel at a time inside the canvas. The library may find a glyph and store its pixels any way it likes;
 * the pixels, and the x it returns, are these. The font is proportional (issue #113): a glyph's width here is worked
 * out from its rows (to its rightmost lit column; a space 3), so the library's table of widths is checked too.
 */
#include "jim/gfx.h"
#include "support/test.h"

#include <limits.h>

/* ---- the reference ---- */

static const struct {
    char c;
    uint8_t rows[JIM_GLYPH_H];
} ref_font[] = {
    { '0', { 0x0C, 0x12, 0x16, 0x1A, 0x12, 0x12, 0x0C } }, { '1', { 0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E } },
    { '2', { 0x0C, 0x12, 0x02, 0x04, 0x08, 0x10, 0x1E } }, { '3', { 0x1C, 0x02, 0x02, 0x0C, 0x02, 0x02, 0x1C } },
    { '4', { 0x04, 0x0C, 0x14, 0x14, 0x1E, 0x04, 0x04 } }, { '5', { 0x1E, 0x10, 0x1C, 0x02, 0x02, 0x12, 0x0C } },
    { '6', { 0x0C, 0x10, 0x10, 0x1C, 0x12, 0x12, 0x0C } }, { '7', { 0x1E, 0x02, 0x02, 0x04, 0x08, 0x08, 0x08 } },
    { '8', { 0x0C, 0x12, 0x12, 0x0C, 0x12, 0x12, 0x0C } }, { '9', { 0x0C, 0x12, 0x12, 0x0E, 0x02, 0x02, 0x0C } },
    { 'A', { 0x0C, 0x12, 0x12, 0x1E, 0x12, 0x12, 0x12 } }, { 'B', { 0x1C, 0x12, 0x12, 0x1C, 0x12, 0x12, 0x1C } },
    { 'C', { 0x0C, 0x12, 0x10, 0x10, 0x10, 0x12, 0x0C } }, { 'D', { 0x1C, 0x12, 0x12, 0x12, 0x12, 0x12, 0x1C } },
    { 'E', { 0x1E, 0x10, 0x10, 0x1C, 0x10, 0x10, 0x1E } }, { 'F', { 0x1E, 0x10, 0x10, 0x1C, 0x10, 0x10, 0x10 } },
    { 'G', { 0x0C, 0x12, 0x10, 0x16, 0x12, 0x12, 0x0E } }, { 'H', { 0x12, 0x12, 0x12, 0x1E, 0x12, 0x12, 0x12 } },
    { 'I', { 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10 } }, { 'J', { 0x02, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C } },
    { 'K', { 0x12, 0x12, 0x14, 0x18, 0x14, 0x12, 0x12 } }, { 'L', { 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1E } },
    { 'M', { 0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11 } }, { 'N', { 0x12, 0x12, 0x1A, 0x16, 0x12, 0x12, 0x12 } },
    { 'O', { 0x0C, 0x12, 0x12, 0x12, 0x12, 0x12, 0x0C } }, { 'P', { 0x1C, 0x12, 0x12, 0x1C, 0x10, 0x10, 0x10 } },
    { 'Q', { 0x0C, 0x12, 0x12, 0x12, 0x12, 0x14, 0x0A } }, { 'R', { 0x1C, 0x12, 0x12, 0x1C, 0x14, 0x12, 0x12 } },
    { 'S', { 0x0E, 0x10, 0x10, 0x0C, 0x02, 0x02, 0x1C } }, { 'T', { 0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04 } },
    { 'U', { 0x12, 0x12, 0x12, 0x12, 0x12, 0x12, 0x0C } }, { 'V', { 0x11, 0x11, 0x11, 0x11, 0x0A, 0x0A, 0x04 } },
    { 'W', { 0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0A } }, { 'X', { 0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11 } },
    { 'Y', { 0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04 } }, { 'Z', { 0x1E, 0x02, 0x04, 0x08, 0x10, 0x10, 0x1E } },
    { ' ', { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 } }, { '-', { 0x00, 0x00, 0x00, 0x1C, 0x00, 0x00, 0x00 } },
    { ':', { 0x00, 0x00, 0x10, 0x00, 0x00, 0x10, 0x00 } }, { '.', { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10 } },
    { '?', { 0x0C, 0x12, 0x02, 0x04, 0x08, 0x00, 0x08 } }, { '/', { 0x04, 0x04, 0x08, 0x08, 0x08, 0x10, 0x10 } },
    { '=', { 0x00, 0x00, 0x1C, 0x00, 0x1C, 0x00, 0x00 } }, { '+', { 0x00, 0x00, 0x08, 0x1C, 0x08, 0x00, 0x00 } },
    { '<', { 0x00, 0x04, 0x08, 0x10, 0x08, 0x04, 0x00 } }, { '>', { 0x00, 0x10, 0x08, 0x04, 0x08, 0x10, 0x00 } },
    { '%', { 0x18, 0x19, 0x02, 0x04, 0x08, 0x13, 0x03 } }, { '(', { 0x08, 0x10, 0x10, 0x10, 0x10, 0x10, 0x08 } },
    { ')', { 0x10, 0x08, 0x08, 0x08, 0x08, 0x08, 0x10 } }, { '!', { 0x10, 0x10, 0x10, 0x10, 0x10, 0x00, 0x10 } },
    { ',', { 0x00, 0x00, 0x00, 0x00, 0x00, 0x08, 0x10 } }, { '\'', { 0x10, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00 } },
    { '_', { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1E } }, { '#', { 0x00, 0x0A, 0x1F, 0x0A, 0x1F, 0x0A, 0x00 } },
    { '&', { 0x08, 0x14, 0x14, 0x08, 0x15, 0x12, 0x0D } },
};
static const uint8_t ref_unknown[JIM_GLYPH_H] = { 0x1F, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1F };

static const uint8_t *ref_glyph(char ch)
{
    if (ch >= 'a' && ch <= 'z') {
        ch = (char)(ch - 'a' + 'A');
    }
    for (unsigned g = 0; g < sizeof ref_font / sizeof ref_font[0]; g++) {
        if (ref_font[g].c == ch) {
            return ref_font[g].rows;
        }
    }
    return ref_unknown;
}

/* A glyph's width: to its rightmost lit column; a space 3. */
static int ref_width(char ch)
{
    if (ch == ' ') {
        return 3;
    }
    const uint8_t *rows = ref_glyph(ch);
    unsigned bits = 0;
    for (int r = 0; r < JIM_GLYPH_H; r++) {
        bits |= rows[r];
    }
    int w = 0;
    for (int col = 0; col < JIM_GLYPH_W; col++) {
        if (bits & (0x10u >> col)) {
            w = col + 1;
        }
    }
    return w;
}

/* The canvas's pixel at (x, y), if it has one. */
static void ref_set(const jim_canvas *c, int x, int y, jim_rgb565 colour)
{
    if (x >= c->x0 && x < c->x0 + c->width && y >= c->y0 && y < c->y0 + c->height) {
        c->pixels[(y - c->y0) * c->stride + (x - c->x0)] = colour;
    }
}

static int ref_text(const jim_canvas *c, int x, int y, int scale, const char *s, jim_rgb565 colour)
{
    for (; *s; x += (ref_width(*s) + 1) * scale, s++) {
        const uint8_t *rows = ref_glyph(*s);
        for (int row = 0; row < JIM_GLYPH_H * scale; row++) {
            for (int col = 0; col < JIM_GLYPH_W * scale; col++) {
                if (rows[row / scale] & (0x10 >> (col / scale))) {
                    ref_set(c, x + col, y + row, colour);
                }
            }
        }
    }
    return x;
}

/* ---- the tests ---- */

static void test_glyphs(void)
{
    int same = 1;
    for (int ch = -128; ch < 128; ch++) { /* every value a char can hold, signed or not */
        const uint8_t *got = jim_glyph((char)ch), *want = ref_glyph((char)ch);
        for (int r = 0; r < JIM_GLYPH_H; r++) {
            same &= got[r] == want[r];
        }
    }
    CHECK(same);
    CHECK(jim_glyph('a') == jim_glyph('A'));
    CHECK(jim_glyph('~')[0] == 0x1F && jim_glyph(' ')[0] == 0); /* one the font lacks: a box; a space: nothing */
}

static void test_widths(void)
{
    int same = 1;
    for (int ch = -128; ch < 128; ch++) {
        same &= jim_glyph_width((char)ch) == ref_width((char)ch);
    }
    CHECK(same);
    CHECK_EQ_I(jim_glyph_width('I'), 1);
    CHECK_EQ_I(jim_glyph_width('M'), 5);
    for (char d = '0'; d <= '9'; d++) { /* the digits one width: a value keeps its place as it changes */
        CHECK_EQ_I(jim_glyph_width(d), 4);
    }
    CHECK_EQ_I(jim_text_width(1, ""), 0);
    CHECK_EQ_I(jim_text_width(1, "I"), 1);
    CHECK_EQ_I(jim_text_width(1, "MI"), 7);          /* 5, a space, 1 */
    CHECK_EQ_I(jim_text_width(3, "MI"), 21);
    CHECK_EQ_I(jim_text_width(1, "mi"), 7);          /* small letters as capitals */
}

/* Two pictures W x H with a border of GUARD pixels all round: a canvas is a part of one, so a pixel stored outside
 * the canvas shows as a difference. */
#define W 96
#define H 44
#define GUARD 8
#define FULL_W (W + 2 * GUARD)
#define FULL_H (H + 2 * GUARD)
static jim_rgb565 got[FULL_W * FULL_H] __attribute__((aligned(4)));
static jim_rgb565 want[FULL_W * FULL_H] __attribute__((aligned(4)));
static uint16_t list_words[2048];

static uint32_t next_random(uint32_t *seed)
{
    *seed = *seed * 1664525u + 1013904223u;
    return *seed >> 8;
}

static int range(uint32_t *seed, int lo, int hi) /* lo..hi */
{
    return lo + (int)(next_random(seed) % (uint32_t)(hi - lo + 1));
}

/* A canvas of `from`: the part x0..x0+w-1, y0..y0+h-1 of the picture, whose corner is at (ox, oy) on the screen. */
static jim_canvas part(jim_rgb565 *from, int x0, int y0, int w, int h, int ox, int oy)
{
    return (jim_canvas){ from + (GUARD + y0) * FULL_W + GUARD + x0, w, h, FULL_W, ox + x0, oy + y0, 0 };
}

static void paint(jim_rgb565 *px)
{
    for (int i = 0; i < FULL_W * FULL_H; i++) {
        px[i] = (jim_rgb565)(0x2104u + (uint32_t)i * 7u);
    }
}

static int equal(void)
{
    int same = 1;
    for (int i = 0; i < FULL_W * FULL_H; i++) {
        same &= got[i] == want[i];
    }
    return same;
}

static const char *const lines[] = {
    "CUTOFF 12.5 KHZ", "tape 1 00:12", "A#3 -3DB (50%)", "?!,'_&/<>=+", "~{x}\x7f\x01\xe9 [^]", "0123456789", "W", "",
    "MIXER: L/R  PAN", "the quick brown fox",
};

#if defined(__bfin__)
#define CASES 150u /* the Blackfin simulator: a few seconds */
#else
#define CASES 4000u
#endif

/* One text at a random place and size (off every edge too), into a canvas that is the picture whole, a strip of
 * it, a narrow part of it, or a part that starts on an odd pixel; and the x returned. */
static void test_text(void)
{
    uint32_t seed = 0x389u;
    int same = 1, ends = 1;
    for (uint32_t n = 0; n < CASES; n++) {
        const char *s = lines[next_random(&seed) % (sizeof lines / sizeof lines[0])];
        const int scale = n % 16u == 15u ? range(&seed, 3, 9) : range(&seed, 1, 2);
        const int x = range(&seed, -40, W + 10), y = range(&seed, -20, H + 10);
        const int ox = n % 5u == 4u ? range(&seed, -300, 300) : 0, oy = n % 5u == 4u ? range(&seed, -100, 100) : 0;
        const jim_rgb565 colour = (jim_rgb565)next_random(&seed);
        int px = 0, py = 0, pw = W, ph = H;
        switch (n % 4u) {
        case 1: /* a strip */
            py = range(&seed, 0, H - 1);
            ph = range(&seed, 1, H - py);
            break;
        case 2: /* a narrow part */
            px = range(&seed, 0, W - 1);
            pw = range(&seed, 1, W - px);
            break;
        case 3: /* any part, down to one pixel */
            px = range(&seed, 0, W - 1);
            pw = range(&seed, 1, W - px);
            py = range(&seed, 0, H - 1);
            ph = range(&seed, 1, H - py);
            break;
        default:
            break;
        }
        paint(got);
        paint(want);
        const jim_canvas g = part(got, px, py, pw, ph, ox, oy), w = part(want, px, py, pw, ph, ox, oy);
        const int end = jim_text(&g, x + ox, y + oy, scale, s, colour);
        const int ref_end = ref_text(&w, x + ox, y + oy, scale, s, colour);
        const int ok = equal();
        if ((!ok || end != ref_end) && same && ends) {
            test_print("  first difference at case ");
            test_print_int(n);
            test_print("\n");
        }
        same &= ok;
        ends &= end == ref_end;
    }
    CHECK(same);
    CHECK(ends);
}

/* A screen of text written down as a list and played into strips of 20, 7 and 1 rows: the reference's pixels. With
 * a clip narrower than the screen for some of it (a module's own part of the screen). */
static void screen(const jim_canvas *c, int (*text)(const jim_canvas *, int, int, int, const char *, jim_rgb565))
{
    uint32_t seed = 0x13u;
    for (int n = 0; n < 24; n++) {
        const char *s = lines[next_random(&seed) % (sizeof lines / sizeof lines[0])];
        const int scale = n % 6 == 5 ? 3 : 1 + (n & 1);
        const int x = range(&seed, -20, W - 10), y = range(&seed, -10, H);
        if (n >= 16) { /* inside a narrower canvas: columns 20..69, rows 6..35 of the screen, where `c` has them */
            jim_canvas in = *c;
            const int x0 = c->x0 > 20 ? c->x0 : 20, y0 = c->y0 > 6 ? c->y0 : 6;
            const int x1 = c->x0 + c->width < 70 ? c->x0 + c->width : 70;
            const int y1 = c->y0 + c->height < 36 ? c->y0 + c->height : 36;
            const jim_rgb565 colour = (jim_rgb565)next_random(&seed);
            if (x0 >= x1 || y0 >= y1) {
                continue;
            }
            in.x0 = x0;
            in.y0 = y0;
            in.width = x1 - x0;
            in.height = y1 - y0;
            if (in.pixels) {
                in.pixels += (y0 - c->y0) * c->stride + (x0 - c->x0);
            }
            (void)text(&in, x, y, scale, s, colour);
        } else {
            (void)text(c, x, y, scale, s, (jim_rgb565)next_random(&seed));
        }
    }
}

static void test_text_list(void)
{
    static const int strips[] = { H, 20, 7, 1 };
    paint(want);
    const jim_canvas w = part(want, 0, 0, W, H, 0, 0);
    screen(&w, ref_text);
    for (unsigned k = 0; k < sizeof strips / sizeof strips[0]; k++) {
        paint(got);
        jim_list list;
        const jim_canvas rec = jim_list_canvas(&list, list_words, sizeof list_words / sizeof list_words[0], W, H);
        screen(&rec, jim_text);
        CHECK(!list.overflow);
        for (int y = 0; y < H; y += strips[k]) {
            const jim_canvas c = part(got, 0, y, W, y + strips[k] <= H ? strips[k] : H - y, 0, 0);
            jim_list_play(&list, &c);
        }
        CHECK(equal());
    }
    /* and the same calls straight into the strips, no list */
    paint(got);
    for (int y = 0; y < H; y += 7) {
        const jim_canvas c = part(got, 0, y, W, y + 7 <= H ? 7 : H - y, 0, 0);
        screen(&c, jim_text);
    }
    CHECK(equal());
}

/* E389: jim_decimal against digits worked out here with the compiler's own division: every value to +-100,000, the
 * ends of the range, powers of ten and their neighbours, and values at random. */
static int ref_decimal(char *out, int32_t value)
{
    char digits[11];
    int n = 0, len = 0;
    /* through a volatile: the Blackfin compiler otherwise takes the size in 32 bits with ABS, which stops at
     * 2147483647, and the reference would be as wrong as what it checks */
    volatile int64_t wide = value;
    int64_t magnitude = wide;
    if (magnitude < 0) {
        magnitude = -magnitude;
    }
    do {
        digits[n++] = (char)('0' + (int)(magnitude % 10));
        magnitude /= 10;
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

static int decimal_same(int32_t value)
{
    char got_text[16], want_text[16];
    for (int i = 0; i < 16; i++) {
        got_text[i] = want_text[i] = 'x';
    }
    const int n = jim_decimal(got_text, value), m = ref_decimal(want_text, value);
    int same = n == m;
    for (int i = 0; i < 16; i++) { /* the digits, the end, and nothing written past it */
        same &= got_text[i] == want_text[i];
    }
    return same;
}

#if defined(__bfin__)
#define DECIMAL_STEP 37 /* the Blackfin simulator: every 37th value */
#else
#define DECIMAL_STEP 1
#endif

static void test_decimal(void)
{
    int same = 1;
    for (int32_t v = -100000; v <= 100000; v += DECIMAL_STEP) {
        same &= decimal_same(v);
    }
    for (int32_t v = 81900; v <= 81940; v++) { /* where the quick tenth stops being exact */
        same &= decimal_same(v) & decimal_same(-v);
    }
    CHECK(same);
    same = 1;
    int32_t ten = 1;
    for (int p = 0; p < 10; p++, ten = p < 10 ? ten * 10 : ten) {
        for (int d = -2; d <= 2; d++) {
            same &= decimal_same(ten + d) & decimal_same(-ten + d);
        }
    }
    same &= decimal_same(INT32_MAX) & decimal_same(INT32_MIN) & decimal_same(INT32_MIN + 1) & decimal_same(INT32_MAX - 1);
    CHECK(same);
    char text[16];
    CHECK_EQ_I(jim_decimal(text, INT32_MIN), 11); /* and as written down, whatever the reference makes of it */
    CHECK(jim_str_equal(text, "-2147483648"));
    CHECK_EQ_I(jim_decimal(text, INT32_MAX), 10);
    CHECK(jim_str_equal(text, "2147483647"));
    CHECK_EQ_I(jim_decimal(text, -81920), 6);
    CHECK(jim_str_equal(text, "-81920"));
    same = 1;
    uint32_t seed = 0xdecu;
    for (int n = 0; n < 20000 / DECIMAL_STEP; n++) {
        const uint32_t hi = next_random(&seed), lo = next_random(&seed);
        same &= decimal_same((int32_t)((hi << 12) ^ lo));           /* all 32 bits */
        same &= decimal_same((int32_t)(lo >> (next_random(&seed) % 24u))); /* and every length */
    }
    CHECK(same);
}

int main(void)
{
    test_print("test_gfx_text\n");
    RUN(test_glyphs);
    RUN(test_widths);
    RUN(test_text);
    RUN(test_text_list);
    RUN(test_decimal);
    return test_summary();
}
