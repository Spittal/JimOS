/*
 * Paths (core/gfx/src/path.c, jim/path.h, E165): exact coverage, caps and joins, degenerate input, a list played
 * whole and into strips against drawing directly, and a golden hash of an OP-1-style screen, the same bits on the
 * host and the Blackfin. On the host, with JIM_PATH_PPM set to a file name, the screen is also written there.
 */
#include "jim/path.h"
#include "support/test.h"

#ifdef JIM_TEST_HOST
#include <stdio.h>
#include <stdlib.h>
#endif

#define W 320
#define H 160
static jim_rgb565 pixels[W * H];
static jim_rgb565 whole[W * H];
static const jim_canvas canvas = { pixels, W, H, W, 0, 0, 0 };
static int16_t words[1024];
static uint16_t list_words[8192];

#define PX(v) ((v) * JIM_SUB)

static void clear(void)
{
    jim_fill(&canvas, 0, 0, W, H, JIM_BLACK);
}

/* The green channel (6 bits) as a measure of how much white covers a pixel. */
static int green(int x, int y)
{
    return (pixels[y * W + x] >> 5) & 0x3F;
}

static int32_t ink(void) /* the white drawn, in 1/63 of a pixel */
{
    int32_t sum = 0;
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            sum += green(x, y);
        }
    }
    return sum;
}

static int lit_count(void)
{
    int n = 0;
    for (int i = 0; i < W * H; i++) {
        n += pixels[i] != JIM_BLACK;
    }
    return n;
}

/* A square on pixel edges: every pixel inside white, none outside. Moved half a pixel: its edges half covered. */
static void test_square(void)
{
    jim_path p;
    clear();
    jim_path_begin(&p, words, 1024);
    jim_rect_path(&p, PX(10), PX(20), PX(8), PX(5), 0);
    jim_fill_path(&canvas, &p, JIM_WHITE, 256);
    CHECK_EQ_I(lit_count(), 8 * 5);
    CHECK_EQ_I(pixels[20 * W + 10], JIM_WHITE);
    CHECK_EQ_I(pixels[24 * W + 17], JIM_WHITE);
    CHECK_EQ_I(pixels[19 * W + 10], JIM_BLACK);
    CHECK_EQ_I(pixels[20 * W + 18], JIM_BLACK);
    clear();
    jim_path_begin(&p, words, 1024);
    jim_rect_path(&p, PX(10) + 8, PX(20), PX(8), PX(5), 0);
    jim_fill_path(&canvas, &p, JIM_WHITE, 256);
    CHECK(green(10, 22) >= 30 && green(10, 22) <= 33);
    CHECK(green(18, 22) >= 30 && green(18, 22) <= 33);
    CHECK_EQ_I(pixels[22 * W + 11], JIM_WHITE);
    /* Any rectangle's ink is its area (the 5-bit blend rounds each pixel to 1/32). */
    clear();
    jim_path_begin(&p, words, 1024);
    jim_rect_path(&p, PX(30) + 3, PX(40) + 11, PX(50) + 7, PX(17) + 5, 0);
    jim_fill_path(&canvas, &p, JIM_WHITE, 256);
    const int32_t area = (PX(50) + 7) * (PX(17) + 5) * 63 / 256;
    CHECK(ink() >= area - area / 100 && ink() <= area + area / 100);
}

/* A triangle's ink is its area; a ring's hole (wound the other way) stays empty. */
static void test_shapes(void)
{
    jim_path p;
    clear();
    jim_path_begin(&p, words, 1024);
    jim_move(&p, PX(5), PX(5));
    jim_line_to(&p, PX(105) + 5, PX(9));
    jim_line_to(&p, PX(40), PX(75) + 3);
    jim_fill_path(&canvas, &p, JIM_WHITE, 256); /* open: closed by the fill */
    const int32_t area = ((PX(100) + 5) * (PX(70) + 3) - (PX(35)) * (PX(4))) / 2 * 63 / 256;
    CHECK(ink() >= area - area / 50 && ink() <= area + area / 50);
    clear();
    jim_path_begin(&p, words, 1024);
    jim_circle(&p, PX(60), PX(60), PX(30));
    jim_move(&p, PX(60) + PX(15), PX(60));
    jim_arc(&p, PX(60), PX(60), PX(15), 0, -JIM_TURN); /* anticlockwise: a hole */
    jim_close(&p);
    jim_fill_path(&canvas, &p, JIM_WHITE, 256);
    CHECK_EQ_I(pixels[60 * W + 60], JIM_BLACK);
    CHECK_EQ_I(pixels[60 * W + 38], JIM_WHITE);
    /* pi (30^2 - 15^2) = 2120.6 px */
    CHECK(ink() >= 2121 * 63 * 98 / 100 && ink() <= 2121 * 63 * 102 / 100);
}

/* A 1-px stroke along a row's centre: that row, its columns from start to end (butt), nothing beside. */
static void test_line(void)
{
    jim_path p;
    jim_style s = JIM_STYLE(JIM_WHITE);
    s.width = JIM_SUB;
    clear();
    jim_path_begin(&p, words, 1024);
    jim_move(&p, PX(2), PX(10) + 8);
    jim_line_to(&p, PX(20), PX(10) + 8);
    jim_stroke(&canvas, &p, &s);
    CHECK_EQ_I(lit_count(), 18);
    CHECK_EQ_I(pixels[10 * W + 2], JIM_WHITE);
    CHECK_EQ_I(pixels[10 * W + 19], JIM_WHITE);
    /* Square caps reach half the width further each end; round caps less than that. */
    s.cap = JIM_CAP_SQUARE;
    s.width = PX(2);
    clear();
    jim_stroke(&canvas, &p, &s);
    CHECK_EQ_I(pixels[10 * W + 1], JIM_WHITE);
    CHECK_EQ_I(pixels[10 * W + 20], JIM_WHITE);
    CHECK_EQ_I(pixels[10 * W + 0], JIM_BLACK);
    s.cap = JIM_CAP_ROUND;
    clear();
    jim_stroke(&canvas, &p, &s);
    CHECK(green(1, 10) > 20 && green(1, 10) < 63);
    CHECK_EQ_I(pixels[9 * W + 0], JIM_BLACK);
    /* At 45 degrees, 1.5 px wide: the ink is length x width. */
    s = JIM_STYLE(JIM_WHITE);
    clear();
    jim_path_begin(&p, words, 1024);
    jim_move(&p, PX(10), PX(10));
    jim_line_to(&p, PX(110), PX(110));
    jim_stroke(&canvas, &p, &s);
    const int32_t want = 14142 * 15 * 63 / 1000; /* 141.42 px x 1.5 px */
    CHECK(ink() >= want * 98 / 100 && ink() <= want * 102 / 100);
}

/* Joins: a right angle's outer corner is filled by a miter, cut by a bevel, rounded by a round join. The circle's ink
 * is its length times its width. */
static void test_joins(void)
{
    jim_path p;
    jim_style s = JIM_STYLE(JIM_WHITE);
    s.width = PX(4);
    jim_path_begin(&p, words, 1024);
    jim_move(&p, PX(10), PX(10));
    jim_line_to(&p, PX(40), PX(10));
    jim_line_to(&p, PX(40), PX(40));
    int32_t inks[3];
    for (int j = 0; j < 3; j++) {
        s.join = j;
        clear();
        jim_stroke(&canvas, &p, &s);
        inks[j] = ink();
        CHECK_EQ_I(pixels[11 * W + 41], JIM_WHITE); /* inside the stroke near the corner */
        CHECK_EQ_I(pixels[13 * W + 37], JIM_BLACK); /* the corner's inside stays empty */
    }
    CHECK_EQ_I(pixels[8 * W + 41], JIM_BLACK);      /* the bevel cuts the outer corner */
    CHECK(inks[JIM_JOIN_MITER] - inks[JIM_JOIN_BEVEL] >= 2 * 63 - 8); /* 2 x 2 px less half: 2 px^2 */
    CHECK(inks[JIM_JOIN_ROUND] > inks[JIM_JOIN_BEVEL] && inks[JIM_JOIN_ROUND] < inks[JIM_JOIN_MITER]);
    s = JIM_STYLE(JIM_WHITE);
    clear();
    jim_path_begin(&p, words, 1024);
    jim_circle(&p, PX(60) + 8, PX(60) + 8, PX(12));
    jim_stroke(&canvas, &p, &s);
    const int32_t want = 2 * 31416 * 12 * 15 * 63 / 100000; /* 2 pi 12 px x 1.5 px */
    /* E174: thin strokes blend each piece straight onto the pixels, so where two segments share a pixel at a joint
     * it gets a + b - ab of the colour, not a + b: this circle carries 94 % of its exact area's light */
    CHECK(ink() >= want * 92 / 100 && ink() <= want * 102 / 100);
}

static uint32_t next_random(uint32_t *seed)
{
    *seed = *seed * 1664525u + 1013904223u;
    return *seed >> 8;
}

/* Nothing degenerate crashes or draws outside; a spoilt path draws nothing; the cells are left clean. */
static void test_degenerate(void)
{
    jim_path p;
    jim_style s = JIM_STYLE(JIM_WHITE);
    clear();
    jim_path_begin(&p, words, 1024);
    jim_move(&p, PX(10), PX(10));
    jim_stroke(&canvas, &p, &s); /* a lone point */
    jim_line_to(&p, PX(10), PX(10));
    jim_line_to(&p, PX(10), PX(10));
    jim_close(&p);
    jim_close(&p);
    jim_stroke(&canvas, &p, &s);
    jim_fill_path(&canvas, &p, JIM_WHITE, 256);
    jim_path_begin(&p, words, 1024);
    jim_close(&p);
    jim_arc(&p, PX(20), PX(20), 0, 0, JIM_TURN);
    jim_stroke(&canvas, &p, &s);
    CHECK_EQ_I(lit_count(), 0);
    /* Too far out, or out of words: spoilt. */
    jim_path_begin(&p, words, 1024);
    jim_move(&p, PX(10), PX(10));
    jim_line_to(&p, PX(2000), PX(10));
    CHECK(p.bad);
    jim_stroke(&canvas, &p, &s);
    jim_path_begin(&p, words, 8);
    jim_move(&p, PX(10), PX(10));
    jim_line_to(&p, PX(20), PX(10));
    jim_line_to(&p, PX(20), PX(20));
    CHECK(p.bad);
    jim_stroke(&canvas, &p, &s);
    CHECK_EQ_I(lit_count(), 0);
    /* Far off but within reach, huge widths, hairpins, random paths: no crash, and the canvas's edges hold. */
    uint32_t seed = 12345;
#ifdef JIM_TEST_HOST
    const int tries = 500;
#else
    const int tries = 20; /* the simulator: a taste; the host fuzzes */
#endif
    for (int i = 0; i < tries; i++) {
        jim_path_begin(&p, words, 1024);
        const int n = 2 + (int)(next_random(&seed) % 12);
        for (int k = 0; k < n; k++) {
            const int x = (int)(next_random(&seed) % 32000) - 16000, y = (int)(next_random(&seed) % 32000) - 16000;
            const int near = (int)(next_random(&seed) % 4) != 0;
            const int px = near ? (int)(next_random(&seed) % PX(W + 20)) - PX(10) : x;
            const int py = near ? (int)(next_random(&seed) % PX(H + 20)) - PX(10) : y;
            const int op = (int)(next_random(&seed) % 6);
            if (op == 0 && k) {
                jim_curve_to(&p, px, py, py, px, x / 4, y / 4);
            } else if (op == 1) {
                jim_arc(&p, px, py, (int)(next_random(&seed) % PX(200)), (int)next_random(&seed) % 99999 - 50000,
                        (int)next_random(&seed) % 99999 - 50000);
            } else if (op == 2) {
                jim_close(&p);
            } else {
                jim_line_to(&p, px, py);
            }
        }
        s.width = 1 + (int)(next_random(&seed) % 300);
        s.cap = (int)(next_random(&seed) % 3);
        s.join = (int)(next_random(&seed) % 3);
        s.alpha = 1 + (int)(next_random(&seed) % 256);
        jim_stroke(&canvas, &p, &s);
        jim_fill_path(&canvas, &p, JIM_GREY, 200);
    }
    /* Afterwards a shape draws as on a fresh start: the sweeps left every cell at zero. */
    clear();
    jim_path_begin(&p, words, 1024);
    jim_circle(&p, PX(100), PX(80), PX(40));
    jim_fill_path(&canvas, &p, JIM_WHITE, 256);
    const int32_t disc = ink();
    CHECK(disc >= 5027 * 63 * 99 / 100 && disc <= 5027 * 63 * 101 / 100); /* pi 40^2 */
}

/* ---------------------------------------------------------------- an OP-1-style screen */

#define BLUE JIM_RGB(0x1E, 0x6E, 0xFF)
#define GREEN JIM_RGB(0x20, 0xD0, 0x60)
#define ORANGE JIM_RGB(0xFF, 0x80, 0x20)
#define DIM JIM_RGB(0x50, 0x50, 0x58)

/* A knob: a dim ring, its value as a thick coloured arc with round caps, a pointer from the centre. */
static void knob(const jim_canvas *c, int cx, int cy, int value, jim_rgb565 colour)
{
    jim_path p;
    const int from = JIM_DEG(135), to = from + JIM_DEG(270) * value / 100;
    jim_style s = JIM_STYLE(DIM);
    jim_path_begin(&p, words, 1024);
    jim_arc(&p, cx, cy, PX(18), from, from + JIM_DEG(270));
    s.cap = JIM_CAP_ROUND;
    jim_stroke(c, &p, &s);
    jim_path_begin(&p, words, 1024);
    jim_arc(&p, cx, cy, PX(18), from, to);
    s.colour = colour;
    s.width = PX(3);
    jim_stroke(c, &p, &s);
    jim_path_begin(&p, words, 1024);
    jim_circle(&p, cx, cy, PX(4));
    jim_fill_path(c, &p, JIM_WHITE, 256);
}

/* A gear of `teeth`: arcs on the outer and the root circle, straight flanks; filled, then outlined. */
static void gear(const jim_canvas *c, int cx, int cy, int r_out, int r_in, int teeth, int turn, jim_rgb565 colour)
{
    jim_path p;
    jim_path_begin(&p, words, 1024);
    const int pitch = JIM_TURN / teeth;
    for (int i = 0; i < teeth; i++) {
        const int a = turn + i * pitch;
        jim_arc(&p, cx, cy, r_in, a, a + pitch * 4 / 10);
        jim_arc(&p, cx, cy, r_out, a + pitch / 2, a + pitch * 9 / 10);
    }
    jim_close(&p);
    jim_move(&p, cx + r_in / 3, cy); /* the hub: a circle wound the other way, a hole in the fill */
    jim_arc(&p, cx, cy, r_in / 3, 0, -JIM_TURN);
    jim_close(&p);
    jim_fill_path(c, &p, colour, 96);
    jim_style s = JIM_STYLE(colour);
    s.join = JIM_JOIN_ROUND;
    jim_stroke(c, &p, &s);
}

static void screen(const jim_canvas *c)
{
    jim_path p;
    jim_style s = JIM_STYLE(JIM_WHITE);
    knob(c, PX(40), PX(40), 70, BLUE);
    knob(c, PX(40), PX(110), 35, GREEN);
    gear(c, PX(130), PX(75), PX(40), PX(32), 14, JIM_DEG(7), ORANGE);
    /* An envelope: a rounded frame, a curve through attack, decay, sustain and release. */
    jim_path_begin(&p, words, 1024);
    jim_rect_path(&p, PX(190) + 8, PX(20) + 8, PX(115), PX(70), PX(6));
    s.colour = DIM;
    jim_stroke(c, &p, &s);
    jim_path_begin(&p, words, 1024);
    jim_move(&p, PX(198), PX(82));
    jim_curve_to(&p, PX(206), PX(60), PX(212), PX(34), PX(218), PX(28));
    jim_curve_to(&p, PX(226), PX(48), PX(236), PX(56), PX(254), PX(56));
    jim_line_to(&p, PX(272), PX(56));
    jim_curve_to(&p, PX(282), PX(70), PX(290), PX(80), PX(298), PX(82));
    s.colour = JIM_WHITE;
    s.cap = JIM_CAP_ROUND;
    jim_stroke(c, &p, &s);
    /* A wave, its fill under it at low alpha. */
    jim_path_begin(&p, words, 1024);
    jim_move(&p, PX(190), PX(135));
    for (int i = 0; i < 4; i++) {
        const int x = PX(190) + i * PX(29);
        jim_curve_to(&p, x + PX(10), PX(110), x + PX(19), PX(110), x + PX(29), PX(135));
    }
    s = JIM_STYLE(GREEN);
    jim_stroke(c, &p, &s);
    jim_line_to(&p, PX(306), PX(140));
    jim_line_to(&p, PX(190), PX(140));
    jim_fill_path(c, &p, GREEN, 64);
    /* Sharp corners: a zig-zag with miter joins, square caps. */
    jim_path_begin(&p, words, 1024);
    jim_move(&p, PX(196), PX(152));
    for (int i = 1; i <= 8; i++) {
        jim_line_to(&p, PX(196) + i * PX(13), PX(152) - (i & 1) * PX(6));
    }
    s = JIM_STYLE(ORANGE);
    s.cap = JIM_CAP_SQUARE;
    jim_stroke(c, &p, &s);
}

static uint32_t hash(const jim_rgb565 *px)
{
    uint32_t h = 2166136261u;
    for (int i = 0; i < W * H; i++) {
        h = (h ^ px[i]) * 16777619u;
    }
    return h;
}

static void save(void)
{
#ifdef JIM_TEST_HOST
    const char *path = getenv("JIM_PATH_PPM");
    FILE *f = path ? fopen(path, "wb") : 0;
    if (!f) {
        return;
    }
    fprintf(f, "P6 %d %d 255\n", W, H);
    for (int i = 0; i < W * H; i++) {
        const unsigned v = pixels[i];
        const unsigned char rgb[3] = { (unsigned char)((v >> 11) << 3), (unsigned char)(((v >> 5) & 63u) << 2),
                                       (unsigned char)((v & 31u) << 3) };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
#endif
}

/* The screen drawn directly, written into a list and played whole, played into strips of 20 rows (the unit's) and of
 * 7: the same pixels each way; and the same bits on the host and the Blackfin. */
static void test_screen(void)
{
    clear();
    screen(&canvas);
    save();
    const uint32_t direct = hash(pixels);
    test_print("  screen hash ");
    test_print_hex(direct);
    test_print("\n");
    CHECK_EQ_I(direct, 0x23fc5f1cu);
    for (int i = 0; i < W * H; i++) {
        whole[i] = pixels[i];
    }
    jim_list list;
    const jim_canvas rec = jim_list_canvas(&list, list_words, sizeof list_words / sizeof list_words[0], W, H);
    screen(&rec);
    CHECK(!list.overflow);
    clear();
    jim_list_play(&list, &canvas);
    CHECK_EQ_I(hash(pixels), direct);
    for (int rows = 20; rows >= 7; rows -= 13) {
        clear();
        for (int y = 0; y < H; y += rows) {
            const jim_canvas strip = { pixels + y * W, W, H - y < rows ? H - y : rows, W, 0, y, 0 };
            jim_list_play(&list, &strip);
        }
        CHECK_EQ_I(hash(pixels), direct);
        clear();
        for (int y = 0; y < H; y += rows) { /* drawn directly into each strip, as a module's draw() is */
            const jim_canvas strip = { pixels + y * W, W, H - y < rows ? H - y : rows, W, 0, y, 0 };
            screen(&strip);
        }
        CHECK_EQ_I(hash(pixels), direct);
    }
    int same = 1;
    for (int i = 0; i < W * H; i++) {
        same &= pixels[i] == whole[i];
    }
    CHECK(same);
}

/* E377: the filler with few cells (the unit lends it 672: hal_op1.c), so a large shape is walked in bands of 2 to 6
 * rows, each skipping the curves outside it, and its inside is stored in spans: the same pixels as with the library's
 * own cells, where the shapes fit a band whole. Over a colour, so the half-covered spans are blends. */
static void big_shapes(const jim_canvas *c)
{
    jim_path p;
    jim_fill(c, 0, 0, W, H, JIM_RGB(0x30, 0x10, 0x48));
    jim_path_begin(&p, words, 1024);
    jim_rect_path(&p, PX(10) + 3, PX(20) + 5, PX(300), PX(120), PX(20));
    jim_fill_path(c, &p, ORANGE, 128);
    jim_path_begin(&p, words, 1024);
    jim_circle(&p, PX(110) + 7, PX(80) + 2, PX(50));
    jim_fill_path(c, &p, JIM_WHITE, 256);
    jim_path_begin(&p, words, 1024);
    jim_circle(&p, PX(230) + 1, PX(84) + 9, PX(44));
    jim_circle(&p, PX(230) + 1, PX(84) + 9, PX(20)); /* a second ring inside the first */
    jim_fill_path(c, &p, GREEN, 200);
    jim_path_begin(&p, words, 1024);
    jim_move(&p, PX(20), PX(150));
    jim_curve_to(&p, PX(90), PX(-40), PX(200), PX(220), PX(300), PX(12));
    jim_style wide = JIM_STYLE(BLUE);
    wide.width = 64;
    jim_stroke(c, &p, &wide);
    gear(c, 160, 80, 60, 48, 14, 300, JIM_WHITE);
}

static void test_few_cells(void)
{
    static int32_t lent[672];
    big_shapes(&canvas);
    const uint32_t own = hash(pixels);
    test_print("  big shapes hash ");
    test_print_hex(own);
    test_print("\n");
    CHECK_EQ_I(own, 0x9f09b527u); /* the same before E377's filler and after, on every target */
    jim_path_scratch(lent, sizeof lent);
    clear();
    big_shapes(&canvas);
    CHECK_EQ_I(hash(pixels), own);
    for (int rows = 20; rows >= 7; rows -= 13) {
        clear();
        for (int y = 0; y < H; y += rows) {
            const jim_canvas strip = { pixels + y * W, W, H - y < rows ? H - y : rows, W, 0, y, 0 };
            big_shapes(&strip);
        }
        CHECK_EQ_I(hash(pixels), own);
    }
    jim_list list;
    const jim_canvas rec = jim_list_canvas(&list, list_words, sizeof list_words / sizeof list_words[0], W, H);
    big_shapes(&rec);
    CHECK(!list.overflow);
    clear();
    for (int y = 0; y < H; y += 20) {
        const jim_canvas strip = { pixels + y * W, W, 20, W, 0, y, 0 };
        jim_list_play(&list, &strip);
    }
    CHECK_EQ_I(hash(pixels), own);
    jim_path_scratch(0, 0); /* the library's own again */
    clear();
    big_shapes(&canvas);
    CHECK_EQ_I(hash(pixels), own);
}

/* E385: an outlined stroke's curves that can't reach a band give only their first and last chords: the same pixels
 * with the unit's 672 cells (bands of a few rows) as with the library's own, for every join and cap, open and closed,
 * curves with lines between, thin to very wide, points off the screen too. */
static void wide_stroke(const jim_canvas *c, uint32_t seed)
{
    jim_path p;
    jim_path_begin(&p, words, 1024);
    const int parts = 1 + (int)(next_random(&seed) % 5u);
    jim_move(&p, (int)(next_random(&seed) % (uint32_t)PX(W)), (int)(next_random(&seed) % (uint32_t)PX(H)));
    for (int i = 0; i < parts; i++) {
        int v[6];
        for (int k = 0; k < 6; k++) {
            const int span = k & 1 ? PX(H) : PX(W);
            v[k] = (int)(next_random(&seed) % (uint32_t)(span + PX(80))) - PX(40);
        }
        const unsigned kind = next_random(&seed) % 8u;
        if (kind == 0) {
            jim_line_to(&p, v[4], v[5]);
        } else if (kind == 1) {
            jim_curve_to(&p, v[0], v[1], v[0], v[1], v[0], v[1]); /* a curve of no length, then on */
            jim_curve_to(&p, v[0], v[1], v[2], v[3], v[4], v[5]); /* its first chord from where it stands */
        } else if (kind == 2) {
            jim_curve_to(&p, v[0], v[1], v[2], v[1] + 3, v[4], v[1] + 1); /* nearly level: wholly in or out of a band */
        } else {
            jim_curve_to(&p, v[0], v[1], v[2], v[3], v[4], v[5]);
        }
    }
    if (next_random(&seed) % 2u) {
        jim_close(&p);
    }
    jim_style s = JIM_STYLE(JIM_WHITE);
    s.width = 8 + (int)(next_random(&seed) % 120u);
    s.join = (int)(next_random(&seed) % 3u);
    s.cap = (int)(next_random(&seed) % 3u);
    s.alpha = 128 + (int)(next_random(&seed) % 129u);
    jim_stroke(c, &p, &s);
}

#if defined(__bfin__)
#define STROKES 40u /* the Blackfin simulator draws about one a second */
#else
#define STROKES 400u
#endif

static void test_wide_strokes(void)
{
    static int32_t lent[672];
    int same = 1;
    for (uint32_t n = 0; n < STROKES; n++) {
        clear();
        wide_stroke(&canvas, 0x385u + n * 7919u);
        for (int i = 0; i < W * H; i++) {
            whole[i] = pixels[i];
        }
        jim_path_scratch(lent, sizeof lent);
        clear();
        wide_stroke(&canvas, 0x385u + n * 7919u);
        jim_path_scratch(0, 0);
        int equal = 1;
        for (int i = 0; i < W * H; i++) {
            equal &= pixels[i] == whole[i];
        }
        if (!equal && same) {
            test_print("  first difference at stroke ");
            test_print_hex(n);
            test_print("\n");
        }
        same &= equal;
    }
    CHECK(same);
}

/* E180: a solid fill lights exactly the pixels whose centres are inside (nonzero), up to an edge passing within 2/16
 * of a centre; the same written down as a list and played in strips; a comb with more crossings than a row holds is
 * drawn the usual way. */
static int solid_shape(jim_path *p, uint32_t *seed, int cx, int cy)
{
    /* a star round (cx, cy): 16 directions, each at a random reach (a gear's kind of outline), and every third shape
     * a second, overlapping star as another subpath */
    static const int8_t dir[16][2] = { { 64, 0 },   { 59, 24 },   { 45, 45 },   { 24, 59 },  { 0, 64 },   { -24, 59 },
                                       { -45, 45 }, { -59, 24 },  { -64, 0 },   { -59, -24 }, { -45, -45 }, { -24, -59 },
                                       { 0, -64 },  { 24, -59 },  { 45, -45 },  { 59, -24 } };
    jim_path_begin(p, words, 1024);
    const int stars = (int)(next_random(seed) % 3u) == 0 ? 2 : 1;
    for (int s = 0; s < stars; s++) {
        const int ox = cx + s * PX(9), oy = cy + s * PX(5);
        for (int k = 0; k < 16; k++) {
            const int r = PX(6) + (int)(next_random(seed) % (uint32_t)PX(16));
            const int x = ox + dir[k][0] * r / 64 + (int)(next_random(seed) % 16u);
            const int y = oy + dir[k][1] * r / 64 + (int)(next_random(seed) % 16u);
            if (k == 0) {
                jim_move(p, x, y);
            } else {
                jim_line_to(p, x, y);
            }
        }
        jim_close(p);
    }
    return stars;
}

static void test_solid(void)
{
    uint32_t seed = 7;
    jim_path p;
    int checked = 0;
    for (int shape = 0; shape < 16; shape++) { /* the Blackfin simulator runs this too: kept under its time limit */
        solid_shape(&p, &seed, PX(40 + (shape % 6) * 50), PX(40 + (shape % 3) * 40));
        clear();
        jim_fill_path_solid(&canvas, &p, JIM_WHITE);
        /* the reference: the path's points again, each pixel centre's winding */
        int16_t pts[2 * 64];
        int8_t first[64]; /* where each point's subpath begins */
        int n = 0, start = 0;
        for (int i = 0; i < p.used;) {
            const int op = p.words[i++];
            if (op == 1 || op == 2) {
                start = op == 1 ? n : start;
                first[n] = (int8_t)start;
                pts[2 * n] = p.words[i];
                pts[2 * n + 1] = p.words[i + 1];
                n++;
                i += 2;
            }
        }
        int bad = 0, inside_box = 0;
        const int bx0 = p.box[0] / JIM_SUB - 1, by0 = p.box[1] / JIM_SUB - 1;
        const int bx1 = p.box[2] / JIM_SUB + 2, by1 = p.box[3] / JIM_SUB + 2;
        for (int y = by0 < 0 ? 0 : by0; y < (by1 > H ? H : by1); y++) {
            for (int x = bx0 < 0 ? 0 : bx0; x < (bx1 > W ? W : bx1); x++) {
                const int64_t px = x * JIM_SUB + JIM_SUB / 2, py = y * JIM_SUB + JIM_SUB / 2;
                int wind = 0, near = 0;
                for (int k = 0; k < n; k++) {
                    const int64_t x0 = pts[2 * k], y0 = pts[2 * k + 1];
                    const int next = k + 1 < n && first[k + 1] == first[k] ? k + 1 : first[k];
                    const int64_t x1 = pts[2 * next], y1 = pts[2 * next + 1];
                    const int down = y1 > y0;
                    const int64_t ya = down ? y0 : y1, yb = down ? y1 : y0, xa = down ? x0 : x1, xb = down ? x1 : x0;
                    if (py < ya || py >= yb) {
                        continue;
                    }
                    const int64_t side = (px - xa) * (yb - ya) - (py - ya) * (xb - xa); /* > 0: the centre is right of it */
                    near |= side < 2 * (yb - ya) && side > -2 * (yb - ya);
                    if (side > 0) {
                        wind += down ? 1 : -1;
                    }
                }
                const int lit = pixels[y * W + x] != JIM_BLACK;
                bad += !near && lit != (wind != 0);
                inside_box += lit;
                checked++;
            }
        }
        CHECK_EQ_I(bad, 0);
        CHECK_EQ_I(lit_count(), inside_box); /* nothing outside the path's box */
        for (int i = 0; i < W * H; i++) {
            whole[i] = pixels[i];
        }
        jim_list list;
        const jim_canvas rec = jim_list_canvas(&list, list_words, sizeof list_words / sizeof list_words[0], W, H);
        jim_fill_path_solid(&rec, &p, JIM_WHITE);
        clear();
        for (int y = 0; y < H; y += 20) {
            const jim_canvas strip = { pixels + y * W, W, 20, W, 0, y, 0 };
            jim_list_play(&list, &strip);
        }
        int same = 1;
        for (int i = 0; i < W * H; i++) {
            same &= pixels[i] == whole[i];
        }
        CHECK(same);
    }
    CHECK(checked > 0);
    /* on pixel edges: the same as a plain fill */
    clear();
    jim_path_begin(&p, words, 1024);
    jim_rect_path(&p, PX(10), PX(20), PX(30), PX(15), 0);
    jim_fill_path_solid(&canvas, &p, JIM_WHITE);
    CHECK_EQ_I(lit_count(), 30 * 15);
    CHECK(pixels[20 * W + 10] == JIM_WHITE && pixels[34 * W + 39] == JIM_WHITE && pixels[19 * W + 10] == JIM_BLACK);
    /* a comb: 30 teeth across one row, more than a row holds: still drawn */
    clear();
    jim_path_begin(&p, words, 1024);
    jim_move(&p, PX(10), PX(50));
    for (int t = 0; t < 30; t++) {
        jim_line_to(&p, PX(10 + 8 * t), PX(10));
        jim_line_to(&p, PX(14 + 8 * t), PX(10));
        jim_line_to(&p, PX(14 + 8 * t), PX(50));
    }
    jim_close(&p);
    jim_fill_path_solid(&canvas, &p, JIM_WHITE);
    CHECK(lit_count() > 30 * 4 * 38);
    /* off the canvas, empty, spoiled: nothing */
    clear();
    jim_path_begin(&p, words, 1024);
    jim_fill_path_solid(&canvas, &p, JIM_WHITE);
    jim_rect_path(&p, PX(-50), PX(-50), PX(20), PX(20), 0);
    jim_fill_path_solid(&canvas, &p, JIM_WHITE);
    CHECK_EQ_I(lit_count(), 0);
}

/* E199: two lists of the same scene are the same, whatever their buffers held before (a text's spare byte too); a
 * changed colour, a list that overflowed or one with an image (its pixels read through a pointer) are not. */
static uint16_t other_words[8192];

static void scene_with_text(const jim_canvas *c, jim_rgb565 fill)
{
    screen(c);
    jim_fill(c, 4, 4, 40, 12, fill);
    (void)jim_text(c, 50, 4, 1, "ab", JIM_WHITE);  /* even: a spare byte in its last word */
    (void)jim_text(c, 50, 14, 2, "abc", JIM_WHITE); /* odd */
}

static void test_same(void)
{
    for (uint32_t i = 0; i < (uint32_t)(sizeof list_words / sizeof list_words[0]); i++) {
        list_words[i] = 0xAAAAu; /* what an earlier frame left */
        other_words[i] = 0x5555u;
    }
    jim_list a, b;
    jim_canvas ra = jim_list_canvas(&a, list_words, sizeof list_words / sizeof list_words[0], W, H);
    jim_canvas rb = jim_list_canvas(&b, other_words, sizeof other_words / sizeof other_words[0], W, H);
    scene_with_text(&ra, JIM_WHITE);
    scene_with_text(&rb, JIM_WHITE);
    CHECK(!a.overflow && !b.overflow);
    CHECK(jim_list_same(&a, &b));
    CHECK(jim_list_same(&b, &a));
    rb = jim_list_canvas(&b, other_words, sizeof other_words / sizeof other_words[0], W, H);
    scene_with_text(&rb, JIM_BLACK); /* one fill's colour */
    CHECK(!jim_list_same(&a, &b));
    rb = jim_list_canvas(&b, other_words, sizeof other_words / sizeof other_words[0], W, H);
    screen(&rb); /* shorter */
    CHECK(!jim_list_same(&a, &b));
    rb = jim_list_canvas(&b, other_words, 64u, W, H); /* too small: it overflows */
    scene_with_text(&rb, JIM_WHITE);
    CHECK(b.overflow);
    CHECK(!jim_list_same(&b, &b));
    static const jim_rgb565 picture[4] = { JIM_WHITE, JIM_BLACK, JIM_BLACK, JIM_WHITE };
    ra = jim_list_canvas(&a, list_words, sizeof list_words / sizeof list_words[0], W, H);
    jim_image(&ra, picture, 2, 10, 10, 2, 2);
    CHECK(!jim_list_same(&a, &a)); /* the same list, but its pixels may have changed behind the pointer */
    ra = jim_list_canvas(&a, list_words, sizeof list_words / sizeof list_words[0], W, H);
    rb = jim_list_canvas(&b, other_words, sizeof other_words / sizeof other_words[0], W, H);
    CHECK(jim_list_same(&a, &b)); /* empty, both */
}

/* The oracle for jim_list_band_same: 1 when `a` and `b` give the same pixels in rows y0..y1-1, by a plain walk of both
 * lists (only the calls a canvas of those rows plays, and every clip, compared in order). It reads the list's words
 * as core/gfx/src/list.c lays them out: a call is its kind, its length in words, its first row and the row after its
 * last, then its arguments. */
enum { L_CLIP = 1, L_IMAGE = 4 };
enum { W_KIND, W_WORDS, W_Y0, W_Y1, W_HEAD };

/* The next drawing call at or after `w` that a canvas of rows top..bottom-1 plays (jim_list_play's test), `end` if
 * none, 0 if the words aren't a list's. A clip passed on the way is kept in `*clip` (its four words): the clip a
 * call is played in matters, a clip with no call after it in the rows doesn't. */
static const uint16_t *next_in_rows(const uint16_t *w, const uint16_t *end, int top, int bottom, const uint16_t **clip)
{
    for (; w < end; w += w[W_WORDS]) {
        if (w[W_WORDS] < W_HEAD || w[W_WORDS] > (uint32_t)(end - w)) {
            return 0;
        }
        if (w[W_KIND] == L_CLIP) {
            *clip = w + W_HEAD;
        } else if ((int16_t)w[W_Y1] > top && (int16_t)w[W_Y0] < bottom) {
            return w;
        }
    }
    return w;
}

static int list_same_rows(const jim_list *a, const jim_list *b, int y0, int y1)
{
    if (a->overflow || b->overflow) {
        return 0;
    }
    const uint16_t *p = a->words, *q = b->words, *const pe = p + a->used, *const qe = q + b->used;
    const uint16_t *pc = 0, *qc = 0; /* the clips the calls are played in (none yet: the canvas's own) */
    for (;;) {
        p = next_in_rows(p, pe, y0, y1, &pc);
        q = next_in_rows(q, qe, y0, y1, &qc);
        if (!p || !q) {
            return 0;
        }
        if (p == pe || q == qe) {
            return p == pe && q == qe;
        }
        if (!pc != !qc || (pc && (pc[0] != qc[0] || pc[1] != qc[1] || pc[2] != qc[2] || pc[3] != qc[3]))) {
            return 0;
        }
        const uint32_t n = p[W_WORDS];
        if (p[W_KIND] == L_IMAGE || n > (uint32_t)(qe - q)) {
            return 0; /* an image's pixels are read through a pointer when played: they may have changed */
        }
        for (uint32_t i = 0; i < n; i++) {
            if (p[i] != q[i]) {
                return 0;
            }
        }
        p += n;
        q += n;
    }
}

/* E201: two frames that differ in some rows: the same in a strip exactly when the strip's pixels are, judged by the
 * calls the strip plays. */
static void moved_scene(const jim_canvas *c, int at, jim_rgb565 colour, int clip_x)
{
    scene_with_text(c, JIM_WHITE);
    jim_path p;
    jim_path_begin(&p, 0, 0);
    jim_move(&p, 20 * JIM_SUB, (at + 4) * JIM_SUB);
    jim_line_to(&p, 200 * JIM_SUB + at, (at + 9) * JIM_SUB);
    jim_style s = JIM_STYLE(colour);
    jim_stroke(c, &p, &s);
    jim_canvas narrow = *c; /* a module's clip: the bottom rows */
    narrow.x0 = clip_x;
    narrow.width = W - clip_x;
    narrow.y0 = 140;
    narrow.height = 20;
    jim_fill(&narrow, 0, 140, W, 160, JIM_RGB(0x20, 0x40, 0x60));
    (void)jim_text(&narrow, 100, 150, 1, "zz", JIM_WHITE);
}

static void test_same_rows(void)
{
    static jim_rgb565 strip_a[W * 20], strip_b[W * 20];
    static const struct {
        int at_a, at_b;
        jim_rgb565 ca, cb;
        int clip_a, clip_b;
    } cases[] = {
        { 60, 60, JIM_WHITE, JIM_WHITE, 0, 0 },  /* the same */
        { 60, 64, JIM_WHITE, JIM_WHITE, 0, 0 },  /* the stroke moved: rows 60-80 differ */
        { 60, 60, JIM_WHITE, JIM_BLACK, 0, 0 },  /* its colour */
        { 60, 60, JIM_WHITE, JIM_WHITE, 0, 30 }, /* a clip's columns: the bottom strip */
        { 22, 95, JIM_WHITE, JIM_WHITE, 0, 0 },  /* far apart */
    };
    for (unsigned k = 0; k < sizeof cases / sizeof cases[0]; k++) {
        jim_list a, b;
        const jim_canvas ra = jim_list_canvas(&a, list_words, sizeof list_words / sizeof list_words[0], W, H);
        const jim_canvas rb = jim_list_canvas(&b, other_words, sizeof other_words / sizeof other_words[0], W, H);
        moved_scene(&ra, cases[k].at_a, cases[k].ca, cases[k].clip_a);
        moved_scene(&rb, cases[k].at_b, cases[k].cb, cases[k].clip_b);
        CHECK(!a.overflow && !b.overflow);
        static jim_list_bands ia, ib;
        jim_list_bands_make(&a, &ia, 20, H / 20);
        jim_list_bands_make(&b, &ib, 20, H / 20);
        int strips_same = 0;
        for (int y = 0; y < H; y += 20) {
            const jim_canvas sa = { strip_a, W, 20, W, 0, y, 0 }, sb = { strip_b, W, 20, W, 0, y, 0 };
            jim_fill(&sa, 0, y, W, y + 20, JIM_BLACK);
            jim_fill(&sb, 0, y, W, y + 20, JIM_BLACK);
            jim_list_play(&a, &sa);
            jim_list_play(&b, &sb);
            int equal = 1;
            for (int i = 0; i < W * 20; i++) {
                equal &= strip_a[i] == strip_b[i];
            }
            const int same = list_same_rows(&a, &b, y, y + 20);
            CHECK(!same || equal); /* never says same where the pixels differ */
            /* and finds the same strips away from the change (next to it, a stroke's rows reach a pixel past its
             * pixels: a strip it doesn't light is played anyway) */
            const int changed = k == 0 ? 0 : k == 3 ? y == 140 : k == 4 ? (y == 20 || y == 80 || y == 100)
                                                                         : (y == 40 || y == 60);
            CHECK(changed || same);
            CHECK_EQ_I(list_same_rows(&b, &a, y, y + 20), same);
            CHECK_EQ_I(jim_list_band_same(&a, &ia, &b, &ib, y / 20), same); /* the index: the same answer */
            CHECK_EQ_I(jim_list_band_same(&b, &ib, &a, &ia, y / 20), same);
            strips_same += same;
        }
        CHECK(k == 0 ? strips_same == H / 20 : strips_same > 0 && strips_same < H / 20);
        CHECK_EQ_I(jim_list_same(&a, &b), k == 0);
    }
    /* an image in the rows: never the same; outside them: no matter */
    static const jim_rgb565 picture[4] = { JIM_WHITE, JIM_BLACK, JIM_BLACK, JIM_WHITE };
    jim_list a;
    const jim_canvas ra = jim_list_canvas(&a, list_words, sizeof list_words / sizeof list_words[0], W, H);
    jim_fill(&ra, 0, 0, 10, 10, JIM_WHITE);
    jim_image(&ra, picture, 2, 10, 50, 2, 2);
    CHECK(!list_same_rows(&a, &a, 40, 60));
    CHECK(list_same_rows(&a, &a, 0, 20));
    static jim_list_bands ia;
    jim_list_bands_make(&a, &ia, 20, H / 20);
    CHECK(!jim_list_band_same(&a, &ia, &a, &ia, 2));
    CHECK(jim_list_band_same(&a, &ia, &a, &ia, 0));
    /* more calls in a band than the index holds: never the same; an overflowed list: never */
    jim_list c;
    const jim_canvas rc = jim_list_canvas(&c, other_words, sizeof other_words / sizeof other_words[0], W, H);
    for (int i = 0; i < JIM_LIST_BAND_CALLS + 5; i++) {
        jim_fill(&rc, i % W, 25, i % W + 1, 26, JIM_WHITE);
    }
    CHECK(!c.overflow);
    static jim_list_bands ic;
    jim_list_bands_make(&c, &ic, 20, H / 20);
    CHECK(!jim_list_band_same(&c, &ic, &c, &ic, 1));
    CHECK(jim_list_band_same(&c, &ic, &c, &ic, 0));
    c.overflow = 1;
    jim_list_bands_make(&c, &ic, 20, H / 20);
    CHECK(!jim_list_band_same(&c, &ic, &c, &ic, 0));
}

/* E389: a strip played from the list's index (jim_list_play_band) holds the pixels jim_list_play gives it: frames of
 * every kind of call at random, some in narrower clips (one of them empty), into each band's rows, a few rows of a
 * band, a narrower canvas, rows that cross two bands (the walk), and a band of more calls than the index holds. */
static void band_frame(const jim_canvas *c, uint32_t seed, int calls, int empty_clips)
{
    static const jim_rgb565 picture[4 * 4] = { 0xF800, 0x07E0, 0x001F, 0xFFFF, 0x1234, 0x4321, 0x0F0F, 0xF0F0,
                                               0xAAAA, 0x5555, 0x00FF, 0xFF00, 0x8001, 0x1008, 0x7BEF, 0x0841 };
    jim_canvas in = *c;
    for (int n = 0; n < calls; n++) {
        const int x = (int)(next_random(&seed) % 340u) - 10, y = (int)(next_random(&seed) % 180u) - 10;
        const int w = 1 + (int)(next_random(&seed) % 60u), h = 1 + (int)(next_random(&seed) % 30u);
        const jim_rgb565 colour = (jim_rgb565)(next_random(&seed) | 0x0841u);
        jim_path p;
        jim_path_begin(&p, words, 1024);
        switch (next_random(&seed) % 9u) {
        case 0:
            jim_fill(&in, x, y, x + w, y + h, colour);
            break;
        case 1:
            (void)jim_text(&in, x, y, 1 + (int)(next_random(&seed) % 2u), "BAND 12", colour);
            break;
        case 2: { /* a thin stroke: runs */
            jim_move(&p, PX(x), PX(y));
            jim_line_to(&p, PX(x + w), PX(y + h) + 5);
            jim_line_to(&p, PX(x + w / 2), PX(y - h));
            jim_style s = JIM_STYLE(colour);
            jim_stroke(&in, &p, &s);
            break;
        }
        case 3: { /* a wide one: a path */
            jim_move(&p, PX(x), PX(y));
            jim_line_to(&p, PX(x + w), PX(y + h / 2));
            jim_style s = JIM_STYLE(colour);
            s.width = 70;
            jim_stroke(&in, &p, &s);
            break;
        }
        case 4:
            jim_circle(&p, PX(x), PX(y), PX(2 + h / 3));
            jim_fill_path(&in, &p, colour, 64 + (int)(next_random(&seed) % 193u));
            break;
        case 5: /* solid: a fill a row */
            jim_circle(&p, PX(x), PX(y), PX(2 + h / 4));
            jim_fill_path_solid(&in, &p, colour);
            break;
        case 6:
            jim_image(&in, picture, 4, x, y, 4, 4);
            break;
        default: { /* another clip: a part of the screen, the whole of it, or nothing */
            const uint32_t kind = next_random(&seed) % 4u;
            in = *c;
            if (kind == 0) {
                break;
            }
            in.x0 = x < 0 ? 0 : x > W - 1 ? W - 1 : x;
            in.y0 = y < 0 ? 0 : y > H - 1 ? H - 1 : y;
            in.width = kind == 3 && empty_clips ? 0 : 4 * w > W - in.x0 ? W - in.x0 : 4 * w;
            in.height = 4 * h > H - in.y0 ? H - in.y0 : 4 * h;
            if (in.pixels) {
                in.pixels += in.y0 * W + in.x0;
            }
            break;
        }
        }
    }
}

/* The canvas of rows y0..y1-1, columns x0..x1-1 of a W x H picture. */
static jim_canvas rows_of(jim_rgb565 *px, int x0, int y0, int x1, int y1)
{
    return (jim_canvas){ px + y0 * W + x0, x1 - x0, y1 - y0, W, x0, y0, 0 };
}

static int band_plays_same(const jim_list *list, const jim_list_bands *index, int band, int x0, int y0, int x1, int y1)
{
    for (int i = 0; i < W * H; i++) {
        pixels[i] = whole[i] = (jim_rgb565)(0x18C3u + (uint32_t)i * 5u);
    }
    const jim_canvas walked = rows_of(whole, x0, y0, x1, y1), indexed = rows_of(pixels, x0, y0, x1, y1);
    jim_list_play(list, &walked);
    jim_list_play_band(list, index, band, &indexed);
    int same = 1;
    for (int i = 0; i < W * H; i++) {
        same &= pixels[i] == whole[i];
    }
    return same;
}

#if defined(__bfin__)
#define BAND_FRAMES 3u /* the Blackfin simulator: its paths are about a second each */
#else
#define BAND_FRAMES 60u
#endif

static void test_play_band(void)
{
    static jim_list_bands index;
    jim_list list;
    int same = 1, drawn = 0;
    for (uint32_t f = 0; f < BAND_FRAMES; f++) {
        const jim_canvas rec = jim_list_canvas(&list, list_words, sizeof list_words / sizeof list_words[0], W, H);
        band_frame(&rec, 0x6b1u + f * 977u, 70, f >= 8u);
        CHECK(!list.overflow);
        if (f < 8u) { /* and the list is the frame: played whole, the pixels of the calls themselves. (With no
                       * clip that is empty: after a path or a text in one, a list's fills and images are not played
                       * until the next clip is written, which drawing straight to the pixels doesn't share.) */
            clear();
            band_frame(&canvas, 0x6b1u + f * 977u, 70, 0);
            for (int i = 0; i < W * H; i++) {
                whole[i] = pixels[i];
            }
            clear();
            jim_list_play(&list, &canvas);
            int equal = 1;
            for (int i = 0; i < W * H; i++) {
                equal &= pixels[i] == whole[i];
            }
            CHECK(equal);
        }
        const int band_h = f % 3u == 2u ? 7 : 20, bands = band_h == 7 ? JIM_LIST_BANDS : H / 20;
        jim_list_bands_make(&list, &index, band_h, bands);
        for (int b = 0; b < bands; b++) {
            const int y = b * band_h;
            int ok = band_plays_same(&list, &index, b, 0, y, W, y + band_h);      /* the band's rows */
            ok &= band_plays_same(&list, &index, b, 0, y + 2, W, y + band_h - 1); /* some of them */
            ok &= band_plays_same(&list, &index, b, 37, y, 251, y + band_h);      /* a narrower canvas */
            if (y + band_h + 3 <= H) {
                ok &= band_plays_same(&list, &index, b, 0, y + 3, W, y + band_h + 3); /* across two bands: walked */
            }
            if (y >= 3) {
                ok &= band_plays_same(&list, &index, b, 0, y - 3, W, y + band_h - 3); /* and the band above */
            }
            if (!ok && same) {
                test_print("  first difference at frame ");
                test_print_int(f);
                test_print(" band ");
                test_print_int(b);
                test_print("\n");
            }
            same &= ok;
        }
        for (int i = 0; i < W * H; i++) {
            drawn |= pixels[i] != (jim_rgb565)(0x18C3u + (uint32_t)i * 5u);
        }
    }
    CHECK(same);
    CHECK(drawn);
    /* no such band, and a band of more calls than the index holds: walked, the same pixels */
    CHECK(band_plays_same(&list, &index, -1, 0, 0, W, 20));
    CHECK(band_plays_same(&list, &index, JIM_LIST_BANDS, 0, 0, W, 20));
    jim_canvas rec = jim_list_canvas(&list, list_words, sizeof list_words / sizeof list_words[0], W, H);
    for (int n = 0; n < JIM_LIST_BAND_CALLS + 50; n++) {
        jim_fill(&rec, n % 300, n % 19, n % 300 + 9, n % 19 + 2, (jim_rgb565)(n * 73 + 1));
    }
    jim_fill(&rec, 10, 30, 90, 35, JIM_WHITE);
    CHECK(!list.overflow);
    jim_list_bands_make(&list, &index, 20, H / 20);
    CHECK(index.count[0] > JIM_LIST_BAND_CALLS && index.count[1] == 1);
    CHECK(band_plays_same(&list, &index, 0, 0, 0, W, 20));
    CHECK(band_plays_same(&list, &index, 1, 0, 20, W, 40));
    /* a kind that is no call's: a strip with its rows stops there, walked or from the index; the others pass it */
    rec = jim_list_canvas(&list, list_words, sizeof list_words / sizeof list_words[0], W, H);
    jim_fill(&rec, 10, 2, 90, 8, JIM_WHITE);
    jim_fill(&rec, 10, 22, 90, 28, JIM_WHITE);
    jim_fill(&rec, 10, 24, 90, 30, JIM_RGB(0x40, 0x80, 0xC0));
    list_words[7] = 77; /* the second call's kind */
    jim_list_bands_make(&list, &index, 20, H / 20);
    CHECK(band_plays_same(&list, &index, 0, 0, 0, W, 20));
    CHECK(band_plays_same(&list, &index, 1, 0, 20, W, 40));
    CHECK(whole[25 * W + 50] == (jim_rgb565)(0x18C3u + (uint32_t)(25 * W + 50) * 5u)); /* nothing after it drawn */
}

/* E389: the divisions taken out of the arcs and the solid fill's tall edges leave every word and pixel as it was:
 * these hashes are the code's before the change (libgcc's division for every arc piece and every row of an edge
 * taller than 16 px). */
static void test_arc_words(void)
{
    uint32_t seed = 0x20u, h = 2166136261u;
    for (int n = 0; n < 3000; n++) {
        jim_path p;
        jim_path_begin(&p, words, 1024);
        const int cx = (int)(next_random(&seed) % (uint32_t)PX(W)), cy = (int)(next_random(&seed) % (uint32_t)PX(H));
        const int r = (int)(next_random(&seed) % (uint32_t)PX(90));
        const int q = JIM_TURN / 4;
        int a0 = (int)(next_random(&seed) % (uint32_t)(2 * JIM_TURN)) - JIM_TURN, a1;
        switch (n % 8) {
        case 0: /* a circle */
            jim_circle(&p, cx, cy, r);
            break;
        case 1: /* a rounded box: four quarter turns from the axes */
            jim_rect_path(&p, cx, cy, r, PX(20) + r / 2, (int)(next_random(&seed) % (uint32_t)PX(12)));
            break;
        case 2: /* a quarter, a half or a whole turn from anywhere, either way */
            a1 = a0 + q * (1 << (next_random(&seed) % 3u)) * ((next_random(&seed) & 1u) ? 1 : -1);
            jim_arc(&p, cx, cy, r, a0, a1);
            break;
        case 3: /* three pieces: more than half a turn, less than three quarters */
            a1 = a0 + (2 * q + 1 + (int)(next_random(&seed) % (uint32_t)(q - 1))) * ((next_random(&seed) & 1u) ? 1 : -1);
            jim_arc(&p, cx, cy, r, a0, a1);
            break;
        default: /* any span, to more than a turn either way */
            a1 = a0 + (int)(next_random(&seed) % (uint32_t)(3 * JIM_TURN)) - 3 * JIM_TURN / 2;
            jim_arc(&p, cx, cy, r, a0, a1);
            break;
        }
        CHECK(!p.bad);
        for (int i = 0; i < p.used; i++) {
            h = (h ^ (uint16_t)p.words[i]) * 16777619u;
        }
        for (int i = 0; i < 4; i++) {
            h = (h ^ (uint32_t)p.box[i]) * 16777619u;
        }
    }
    test_print("  arcs hash ");
    test_print_hex(h);
    test_print("\n");
    CHECK_EQ_I(h, 0x850693dcu);
}

/* Solid shapes with edges of 16 to 150 rows, upright ones and slanted, some off the screen's sides, drawn whole and
 * in strips of 20 and 7 rows. */
static void tall_solids(const jim_canvas *c)
{
    uint32_t seed = 0x51u;
    for (int n = 0; n < 40; n++) {
        jim_path p;
        jim_path_begin(&p, words, 1024);
        const int x = (int)(next_random(&seed) % (uint32_t)PX(W + 40)) - PX(20);
        const int y = (int)(next_random(&seed) % (uint32_t)PX(H)) - PX(20);
        const int w = PX(4) + (int)(next_random(&seed) % (uint32_t)PX(70)), h = PX(17) + (int)(next_random(&seed) % (uint32_t)PX(130));
        const int lean = (int)(next_random(&seed) % (uint32_t)PX(60)) - PX(30);
        const jim_rgb565 colour = (jim_rgb565)(next_random(&seed) | 0x0841u);
        switch (n % 4) {
        case 0: /* a wall: two upright edges */
            jim_move(&p, x, y);
            jim_line_to(&p, x + w, y + w / 2);
            jim_line_to(&p, x + w, y + w / 2 + h);
            jim_line_to(&p, x, y + h);
            break;
        case 1: /* a diamond */
            jim_move(&p, x, y);
            jim_line_to(&p, x + w, y + h / 2);
            jim_line_to(&p, x, y + h);
            jim_line_to(&p, x - w, y + h / 2);
            break;
        case 2: /* a leaning sliver: steep edges, a few sixteenths a row */
            jim_move(&p, x, y);
            jim_line_to(&p, x + PX(3) + 5, y + 3);
            jim_line_to(&p, x + PX(3) + lean / 8, y + h);
            jim_line_to(&p, x + lean / 8 - 7, y + h - 9);
            break;
        default: /* a triangle, wound the other way */
            jim_move(&p, x, y);
            jim_line_to(&p, x + lean, y + h);
            jim_line_to(&p, x + w + lean, y + h / 3);
            break;
        }
        jim_close(&p);
        jim_fill_path_solid(c, &p, colour);
    }
    /* Slivers whose left edge is chosen, its top on a pixel's centre: leans of k sixteenths over 2 k px (the
     * crossing lands on a whole sixteenth every other row: a remainder of exactly the divisor), and edges 255 and
     * 256 sixteenths tall (the last the table of reciprocals has, the first it hasn't) at every lean. */
    for (int n = 0; n < 120; n++) {
        jim_path p;
        jim_path_begin(&p, words, 1024);
        const int k = 8 + n % 6, exact = n < 40;
        const int x = PX(4 + (n % 40) * 7) + 8 + (exact ? 0 : n % 16), y = PX(3 + n % 5) + 8;
        const int h = exact ? 32 * k : 255 + (n & 1), lean = exact ? (n & 1 ? -k : k) : (n - 80) * 13;
        jim_move(&p, x, y);
        jim_line_to(&p, x + PX(5), y);
        jim_line_to(&p, x + PX(5) + lean, y + h);
        jim_line_to(&p, x + lean, y + h);
        jim_close(&p);
        jim_fill_path_solid(c, &p, (jim_rgb565)(0x0841u + (uint32_t)n * 2113u));
    }
}

static void test_solid_tall(void)
{
    clear();
    tall_solids(&canvas);
    const uint32_t direct = hash(pixels);
    test_print("  tall solids hash ");
    test_print_hex(direct);
    test_print("\n");
    CHECK_EQ_I(direct, 0xecfa833eu);
    CHECK(lit_count() > W * H / 4);
    for (int rows = 20; rows >= 7; rows -= 13) {
        clear();
        for (int y = 0; y < H; y += rows) {
            const jim_canvas strip = { pixels + y * W, W, H - y < rows ? H - y : rows, W, 0, y, 0 };
            tall_solids(&strip);
        }
        CHECK_EQ_I(hash(pixels), direct);
    }
}

int main(void)
{
    test_print("test_gfx_path\n");
    RUN(test_square);
    RUN(test_shapes);
    RUN(test_line);
    RUN(test_joins);
    RUN(test_degenerate);
    RUN(test_solid);
    RUN(test_screen);
    RUN(test_few_cells);
    RUN(test_wide_strokes);
    RUN(test_same);
    RUN(test_same_rows);
    RUN(test_play_band);
    RUN(test_arc_words);
    RUN(test_solid_tall);
    return test_summary();
}
