/*
 * Paths (jim/path.h, E165) in the Blackfin simulator: a few primitives drawn directly into a whole 320x160 canvas, and
 * written into a list once and played into the unit's 8 strips of 20 rows (the list's writing included); jim_line
 * beside them for the plain line. Cycles a call.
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
static uint16_t list_words[4096];

typedef void (*scene)(const jim_canvas *c, int i);

static void line_path(const jim_canvas *c, int i) /* 100 px at 11 degrees, 1.5 px */
{
    jim_path p;
    jim_path_begin(&p, words, 512);
    jim_move(&p, 20 * JIM_SUB + i, 60 * JIM_SUB);
    jim_line_to(&p, 118 * JIM_SUB + i, 79 * JIM_SUB + 7);
    jim_stroke(c, &p, &JIM_STYLE(JIM_WHITE));
}

static void line_today(const jim_canvas *c, int i)
{
    jim_line(c, 20 * JIM_SUB + i, 60 * JIM_SUB, 118 * JIM_SUB + i, 79 * JIM_SUB + 7, 24, JIM_WHITE, 256);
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

int main(void)
{
    report("jim_line 100 px, 1.5 px (today's)", line_today);
    report("stroke 100 px, 1.5 px", line_path);
    report("circle r 12, 1.5 px", circle);
    report("disc r 12, filled", disc);
    report("dot r 2, filled", small_dot);
    report("gear 14 teeth r 64, 1.5 px, round joins", gear_stroke);
    report("gear 14 teeth r 64, filled", gear_fill);
    return 0;
}
