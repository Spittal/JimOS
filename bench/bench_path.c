/*
 * Paths (jim/path.h, E165) in the Blackfin simulator: a few primitives drawn directly into a whole 320x160 canvas, and
 * written into a list once and played into the unit's 8 strips of 20 rows (the list's writing included). Cycles a call.
 *
 * Simulator cycles are an instruction-level estimate with no cache, SDRAM or stall model (docs/architecture.md); on
 * the unit, drawing has run 4-5x these figures (E151), and the path's cells are in cached SDRAM.
 */
#include "jim/path.h"
#include "jim/platform/sim.h"

#define W 320
#define H 160
#define STRIP 20
#define REPS 4

static jim_rgb565 screen[W * H] __attribute__((aligned(4)));
static jim_rgb565 strip[W * STRIP] __attribute__((aligned(4)));
static int16_t words[512];
static uint16_t list_words[16384]; /* E389: room for a frame of small fills (the unit's list: 24,576) */

typedef void (*scene)(const jim_canvas *c, int i);

static void line_path(const jim_canvas *c, int i) /* 100 px at 11 degrees, 1.5 px */
{
    jim_path p;
    jim_path_begin(&p, words, 512);
    jim_move(&p, 20 * JIM_SUB + i, 60 * JIM_SUB);
    jim_line_to(&p, 118 * JIM_SUB + i, 79 * JIM_SUB + 7);
    jim_stroke(c, &p, &JIM_STYLE(JIM_WHITE));
}

static void circle(const jim_canvas *c, int i) /* r 12, 1.5 px */
{
    jim_path p;
    jim_path_begin(&p, words, 512);
    jim_circle(&p, 60 * JIM_SUB + i, 70 * JIM_SUB + 8, 12 * JIM_SUB);
    jim_stroke(c, &p, &JIM_STYLE(JIM_WHITE));
}

static void disc(const jim_canvas *c, int i) /* r 12, filled */
{
    jim_path p;
    jim_path_begin(&p, words, 512);
    jim_circle(&p, 60 * JIM_SUB + i, 70 * JIM_SUB + 8, 12 * JIM_SUB);
    jim_fill_path(c, &p, JIM_WHITE, 256);
}

static void small_dot(const jim_canvas *c, int i) /* r 2, filled: a value's dot */
{
    jim_path p;
    jim_path_begin(&p, words, 512);
    jim_circle(&p, 60 * JIM_SUB + i, 70 * JIM_SUB + 8, 2 * JIM_SUB);
    jim_fill_path(c, &p, JIM_WHITE, 256);
}

static void gear_path(jim_path *p, int i)
{
    const int cx = 160 * JIM_SUB + i, cy = 80 * JIM_SUB, pitch = JIM_TURN / 14;
    jim_path_begin(p, words, 512);
    for (int t = 0; t < 14; t++) {
        const int a = t * pitch;
        jim_arc(p, cx, cy, 52 * JIM_SUB, a, a + pitch * 4 / 10);
        jim_arc(p, cx, cy, 64 * JIM_SUB, a + pitch / 2, a + pitch * 9 / 10);
    }
    jim_close(p);
}

static void gear_stroke(const jim_canvas *c, int i) /* 14 teeth, r 64: an outline */
{
    jim_path p;
    gear_path(&p, i);
    jim_style s = JIM_STYLE(JIM_WHITE);
    s.join = JIM_JOIN_ROUND;
    jim_stroke(c, &p, &s);
}

static void gear_fill(const jim_canvas *c, int i)
{
    jim_path p;
    gear_path(&p, i);
    jim_fill_path(c, &p, JIM_ORANGE, 128);
}

static uint32_t whole(scene s)
{
    const jim_canvas c = { screen, W, H, W, 0, 0, 0 };
    const uint32_t t0 = jim_cycles();
    for (int i = 0; i < REPS; i++) {
        s(&c, i);
    }
    return (jim_cycles() - t0) / REPS;
}

static uint32_t strips(scene s)
{
    jim_list list;
    const uint32_t t0 = jim_cycles();
    for (int i = 0; i < REPS; i++) {
        const jim_canvas rec = jim_list_canvas(&list, list_words, sizeof list_words / sizeof list_words[0], W, H);
        s(&rec, i);
        for (int y = 0; y < H; y += STRIP) {
            const jim_canvas c = { strip, W, STRIP, W, 0, y, 0 };
            jim_list_play(&list, &c);
        }
    }
    return (jim_cycles() - t0) / REPS;
}

/* E389: as the unit's present: the list written, its calls indexed by strip (jim_list_bands_make), each strip played
 * from the index. */
static jim_list_bands bands;

static uint32_t strips_indexed(scene s)
{
    jim_list list;
    const uint32_t t0 = jim_cycles();
    for (int i = 0; i < REPS; i++) {
        const jim_canvas rec = jim_list_canvas(&list, list_words, sizeof list_words / sizeof list_words[0], W, H);
        s(&rec, i);
        jim_list_bands_make(&list, &bands, STRIP, H / STRIP);
        for (int band = 0, y = 0; y < H; band++, y += STRIP) { /* no division: one costs 300 cycles here */
            const jim_canvas c = { strip, W, STRIP, W, 0, y, 0 };
            jim_list_play_band(&list, &bands, band, &c);
        }
    }
    return (jim_cycles() - t0) / REPS;
}

static uint32_t index_made(scene s) /* the index alone: the unit made it before E389 too, to compare strips (E201) */
{
    jim_list list;
    const jim_canvas rec = jim_list_canvas(&list, list_words, sizeof list_words / sizeof list_words[0], W, H);
    s(&rec, 0);
    const uint32_t t0 = jim_cycles();
    jim_list_bands_make(&list, &bands, STRIP, H / STRIP);
    return jim_cycles() - t0;
}

static void report_frame(const char *what, scene s)
{
    jim_sim_puts("path | ");
    jim_sim_puts(what);
    jim_sim_puts(" | whole ");
    jim_sim_put_u32(whole(s));
    jim_sim_puts(" | 8 strips via a list ");
    jim_sim_put_u32(strips(s));
    jim_sim_puts(" | via its index ");
    jim_sim_put_u32(strips_indexed(s));
    jim_sim_puts(" (the index ");
    jim_sim_put_u32(index_made(s));
    jim_sim_puts(") | cycles a call\n");
}

static void report(const char *what, scene s)
{
    jim_sim_puts("path | ");
    jim_sim_puts(what);
    jim_sim_puts(" | whole ");
    jim_sim_put_u32(whole(s));
    jim_sim_puts(" | 8 strips via a list ");
    jim_sim_put_u32(strips(s));
    jim_sim_puts(" | cycles a call\n");
}

/* E377: larger shapes through the filler: what it costs depends on how many rows of the shape its cells hold. */
static void big_disc(const jim_canvas *c, int i) /* r 50, filled */
{
    jim_path p;
    jim_path_begin(&p, words, 512);
    jim_circle(&p, 160 * JIM_SUB + i, 80 * JIM_SUB, 50 * JIM_SUB);
    jim_fill_path(c, &p, JIM_WHITE, 256);
}

static void wide_box(const jim_canvas *c, int i) /* a rounded box 300 x 120, filled, its edge shaded */
{
    jim_path p;
    jim_path_begin(&p, words, 512);
    jim_rect_path(&p, 10 * JIM_SUB + i, 20 * JIM_SUB, 300 * JIM_SUB, 120 * JIM_SUB, 20 * JIM_SUB);
    jim_fill_path(c, &p, JIM_WHITE, 128);
}

static void gear_wide_stroke(const jim_canvas *c, int i) /* 4 px: wider than the thin strokes' 2.5, so the filler's */
{
    jim_path p;
    gear_path(&p, i);
    jim_style s = JIM_STYLE(JIM_WHITE);
    s.width = 64;
    jim_stroke(c, &p, &s);
}

static void big_ring(const jim_canvas *c, int i) /* E385: r 50, 4 px, round joins: four long curves */
{
    jim_path p;
    jim_path_begin(&p, words, 512);
    jim_circle(&p, 160 * JIM_SUB + i, 80 * JIM_SUB, 50 * JIM_SUB);
    jim_style s = JIM_STYLE(JIM_WHITE);
    s.width = 64;
    s.join = JIM_JOIN_ROUND;
    jim_stroke(c, &p, &s);
}

/* E389: what every page draws, and the small calls a frame has many of. */
static void text_lines(const jim_canvas *c, int i) /* 100 glyphs, 7 rows high: five lines of twenty */
{
    for (int l = 0; l < 5; l++) {
        (void)jim_text(c, 10 + i, 12 + l * 30, 1, "CUTOFF 12.5 KHZ -3DB", JIM_WHITE);
    }
}

static void text_large(const jim_canvas *c, int i) /* 100 glyphs at twice the size: four lines of twenty-five */
{
    for (int l = 0; l < 4; l++) {
        (void)jim_text(c, 8 + i, 6 + l * 40, 2, "TAPE 1 00:12.5 BAR 4 120%", JIM_WHITE);
    }
}

static void solid_disc(const jim_canvas *c, int i) /* r 12, opaque: 24 fills of a row each */
{
    jim_path p;
    jim_path_begin(&p, words, 512);
    jim_circle(&p, 60 * JIM_SUB + i, 70 * JIM_SUB + 8, 12 * JIM_SUB);
    jim_fill_path_solid(c, &p, JIM_WHITE);
}

static void solid_diamond(const jim_canvas *c, int i) /* 120 x 60, opaque: an isometric top, four edges of 30 rows */
{
    jim_path p;
    jim_path_begin(&p, words, 512);
    jim_move(&p, 160 * JIM_SUB + i, 50 * JIM_SUB);
    jim_line_to(&p, 220 * JIM_SUB + i, 80 * JIM_SUB);
    jim_line_to(&p, 160 * JIM_SUB + i, 110 * JIM_SUB);
    jim_line_to(&p, 100 * JIM_SUB + i, 80 * JIM_SUB);
    jim_close(&p);
    jim_fill_path_solid(c, &p, JIM_WHITE);
}

static void solid_wall(const jim_canvas *c, int i) /* 40 x 50, opaque: an isometric side, two upright edges of 50 rows */
{
    jim_path p;
    jim_path_begin(&p, words, 512);
    jim_move(&p, 100 * JIM_SUB + i, 60 * JIM_SUB);
    jim_line_to(&p, 140 * JIM_SUB + i, 80 * JIM_SUB);
    jim_line_to(&p, 140 * JIM_SUB + i, 130 * JIM_SUB);
    jim_line_to(&p, 100 * JIM_SUB + i, 110 * JIM_SUB);
    jim_close(&p);
    jim_fill_path_solid(c, &p, JIM_WHITE);
}

static void rounded_box(const jim_canvas *c, int i) /* 60 x 30, corners of r 6, 1.5 px: a block's outline */
{
    jim_path p;
    jim_path_begin(&p, words, 512);
    jim_rect_path(&p, 40 * JIM_SUB + i, 60 * JIM_SUB, 60 * JIM_SUB, 30 * JIM_SUB, 6 * JIM_SUB);
    jim_stroke(c, &p, &JIM_STYLE(JIM_WHITE));
}

static void solid_discs(const jim_canvas *c, int i) /* sixty of them over the screen: about 1,440 fills of a row */
{
    for (int row = 0; row < 5; row++) {
        for (int col = 0; col < 12; col++) {
            jim_path p;
            jim_path_begin(&p, words, 512);
            jim_circle(&p, (16 + col * 26) * JIM_SUB + i, (16 + row * 32) * JIM_SUB + 8, 12 * JIM_SUB);
            jim_fill_path_solid(c, &p, JIM_WHITE);
        }
    }
}

static void row_fills(const jim_canvas *c, int i) /* 1,500 fills of a row, 20 px each, as the calls themselves */
{
    for (int y = 0; y < 150; y++) {
        for (int x = 10; x < 310; x += 30) {
            jim_fill(c, x + i, y, x + 20 + i, y + 1, JIM_WHITE);
        }
    }
}

static void thin_strokes(const jim_canvas *c, int i) /* forty strokes of one piece, 60 rows high each: 3 or 4 strips */
{
    for (int n = 0, y = 10; n < 40; n++, y = y == 90 ? 10 : y + 20) {
        jim_path p;
        jim_path_begin(&p, words, 512);
        jim_move(&p, (8 + n * 7) * JIM_SUB + i, y * JIM_SUB);
        jim_line_to(&p, (28 + n * 7) * JIM_SUB + i, (y + 60) * JIM_SUB);
        jim_stroke(c, &p, &JIM_STYLE(JIM_WHITE));
    }
}

int main(void)
{
    report("stroke 100 px, 1.5 px", line_path);
    report("circle r 12, 1.5 px", circle);
    report("disc r 12, filled", disc);
    report("dot r 2, filled", small_dot);
    report("gear 14 teeth r 64, 1.5 px, round joins", gear_stroke);
    report("gear 14 teeth r 64, filled", gear_fill);
    report("disc r 50, filled", big_disc);
    report("rounded box 300 x 120, filled at half", wide_box);
    report("gear 14 teeth r 64, 4 px", gear_wide_stroke);
    report_frame("text, 100 glyphs", text_lines);
    report("text, 100 glyphs at twice the size", text_large);
    report("disc r 12, solid", solid_disc);
    report("diamond 120 x 60, solid", solid_diamond);
    report("wall 40 x 50, solid", solid_wall);
    report("rounded box 60 x 30, 1.5 px", rounded_box);
    report_frame("60 discs r 12, solid", solid_discs);
    report_frame("1500 fills of a row", row_fills);
    report_frame("40 thin strokes of one piece", thin_strokes);
    {   /* E389: a page's numbers in digits: jim_decimal divides by ten a digit */
        static const int32_t values[10] = { 0, 7, 42, 120, 999, 1250, 4096, 20000, -12, -3750 };
        char text[12];
        uint32_t digits = 0;
        const uint32_t t0 = jim_cycles();
        for (int n = 0; n < 100; n++) {
            digits += (uint32_t)jim_decimal(text, values[n % 10] + n);
        }
        const uint32_t t = jim_cycles() - t0;
        jim_sim_puts("path | 100 numbers in digits (jim_decimal) | cycles ");
        jim_sim_put_u32(t);
        jim_sim_puts(" | digits ");
        jim_sim_put_u32(digits);
        jim_sim_puts("\n");
    }
    /* E377: the same with the cells the unit lends the filler (hal_op1.c: 2,688 bytes of L1, 672 cells; the rows above
     * have the library's own 4,096). A 100 px shape then gets 6 rows a band, a 300 px one 2. */
    static int32_t lent[672];
    jim_path_scratch(lent, sizeof lent);
    report("the unit's 672 cells: disc r 12, filled", disc);
    report("the unit's 672 cells: gear 14 teeth r 64, filled", gear_fill);
    report("the unit's 672 cells: disc r 50, filled", big_disc);
    report("the unit's 672 cells: rounded box 300 x 120, filled at half", wide_box);
    report("the unit's 672 cells: gear 14 teeth r 64, 4 px", gear_wide_stroke);
    report("the unit's 672 cells: ring r 50, 4 px", big_ring);
    return 0;
}
