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

int main(void)
{
    test_print("test_gfx_path\n");
    RUN(test_square);
    RUN(test_shapes);
    RUN(test_line);
    RUN(test_joins);
    RUN(test_degenerate);
    RUN(test_screen);
    return test_summary();
}
