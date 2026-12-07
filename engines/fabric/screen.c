/*
 * Fabric's screen: woven strings, straight on and abstract (the mockup, tools/mockups/engines.html; docs/drawing.md).
 * Blue strings hang down between two white bars and green ones cross them; where two cross, one passes over the
 * other. Each part in its encoder's colour:
 *   blue    table: how the strings lie (grid, twist, zigzag, bands, braid) and which passes over which
 *   green   position: the green strings slide down through the weave as it scans the frames
 *   white   tightness: slack and few strings, or taut and many; the bars brighter
 *   orange  spread: a second ply beside each blue string (width moves it further off)
 * Each string vibrates with its own harmonic of the frame being played, as loud as what is heard (fabric.c,
 * follow_sound): still when silent. Times from the audio's clock, never from frames drawn.
 */
#include "screen.h"

#include "jim/dsp/osc_sine.h"
#include "jim/gfx.h"
#include "jim/path.h"
#include "wavetable.h"

#define PX(v) ((v) * JIM_SUB)
#define ART_ROWS 136

#define BLUE JIM_RGB(0x5b, 0x8d, 0xff)
#define GREEN JIM_RGB(0x1f, 0xe3, 0x9a)
#define WHITE JIM_RGB(0xee, 0xee, 0xee)
#define ORANGE JIM_RGB(0xff, 0xa6, 0x00)

#define FINE 18
#define LINE 22
#define HALO 72 /* the black under a string passing over another: 4.5 px */

#define TOP 10     /* the strings run between the bars, rows TOP .. BOTTOM */
#define BOTTOM 126
#define WARP_POINTS 9
#define WEFT_POINTS 13
#define MAX_WARP 20
#define MAX_WEFT 12

static int16_t words[2048]; /* one path at a time, off the stack (docs/drawing.md, speed 8) */

static int sin_of(uint32_t turn)
{
    return jim_sine_table[turn >> JIM_SINE_INDEX_SHIFT];
}

static jim_style style(jim_rgb565 colour, int width, int alpha)
{
    jim_style s = JIM_STYLE(colour);
    s.width = width;
    s.alpha = alpha;
    s.join = JIM_JOIN_ROUND;
    return s;
}

/* How far a string swings, JIM_SUB: its harmonic's level (times h, so a saw's all swing alike and a square's evens
 * rest), as loud as what is heard, at most 3 px. */
static int swing(const fabric_picture *p, int h)
{
    const int f = (int)((p->frame_q16 + 32768u) >> 16);
    int32_t a = fabric_harmonic(p->table, f > FABRIC_FRAMES - 1 ? FABRIC_FRAMES - 1 : f, h) * h;
    a = a > 32767 ? 32767 : a;
    return (int)((((PX(3) * a) >> 15) * p->loud) >> 8);
}

/* A string's displacement at u (0..4096 along it): a standing wave, `mode` half-waves, its swing now. */
static int vibrate(int amp, int mode, int u, uint32_t now)
{
    if (!amp) {
        return 0;
    }
    const int shape = sin_of((uint32_t)(u * mode) << 19); /* sin(pi u mode) */
    return (((amp * shape) >> 15) * sin_of(now)) >> 15;
}

/* The blue strings' x (JIM_SUB) at row y (px), string i of n, as the table lays them. */
static int warp_x(const fabric_picture *p, int i, int n, int y)
{
    int x;
    if (p->table == 3) { /* bands: in threes, a gap between */
        const int slot = (i / 3) * 4 + i % 3, total = (n * 4 + 2) / 3;
        x = ((2 * slot + 1) * PX(320)) / (2 * total);
    } else {
        x = ((2 * i + 1) * PX(320)) / (2 * n);
    }
    if (p->table == 1) { /* twist: each leans in a wave, out of step with the next */
        x += (PX(6) * sin_of((uint32_t)y * 61505000u + (uint32_t)i * 478544000u)) >> 15;
    } else if (p->table == 4) { /* braid: neighbours swing opposite ways */
        x += ((i & 1 ? PX(7) : -PX(7)) * sin_of((uint32_t)y * 82030000u)) >> 15;
    }
    return x;
}

/* The green strings' y (JIM_SUB) at column x (px), string j: its row (JIM_SUB) shaped by the table. */
static int weft_y(const fabric_picture *p, int row, int j, int x)
{
    if (p->table == 2) { /* zigzag: corners on the drawn points (every 316 / 12 px), 9 px high */
        const int t = (((x - 2) * 12 * 1024) / 316 + j * 1024) & 2047; /* 0..2047: two points a period */
        return row + ((((t < 1024 ? t : 2047 - t) - 512) * PX(9)) >> 10);
    }
    if (p->table == 4) { /* braid: a gentle wave */
        return row + ((PX(3) * sin_of((uint32_t)x * 34180000u + (uint32_t)j * 683565000u)) >> 15);
    }
    return row;
}

/* Which passes over at a crossing: the table's pattern. 1: the green string over the blue. */
static int weft_over(int table, int i, int j)
{
    switch (table) {
    case 1: return ((i + j) % 3) == 0;
    case 2: return ((i >> 1) + j) & 1;
    case 3: return ((i / 3) + (j >> 1)) & 1;
    case 4: return (i + (j >> 1)) & 1;
    default: return (i + j) & 1;
    }
}

typedef struct weave {
    int n, m;              /* blue strings, green ones */
    int spacing, slide;    /* the green strings' spacing and their slide down, JIM_SUB */
    int warp_amp[MAX_WARP], weft_amp[MAX_WEFT + 2];
    uint32_t warp_now[MAX_WARP], weft_now[MAX_WEFT + 2];
} weave;

static weave w; /* off the stack */

static int warp_point_x(const fabric_picture *p, int i, int y_px)
{
    const int u = ((y_px - TOP) * 4096) / (BOTTOM - TOP);
    return warp_x(p, i, w.n, y_px) + vibrate(w.warp_amp[i], 1 + i % 3, u, w.warp_now[i]);
}

static int weft_row(int j)
{
    return PX(TOP) + (j * 2 + 1) * w.spacing / 2 + w.slide - w.spacing;
}

static int weft_point_y(const fabric_picture *p, int j, int x_px)
{
    const int u = ((x_px - 2) * 4096) / 316;
    return weft_y(p, weft_row(j), j, x_px) + vibrate(w.weft_amp[j], 1 + j % 2, u, w.weft_now[j]);
}

/* A string where it is drawn: between its drawn points, a straight line (so what passes over lies on it). */
static int warp_at(const fabric_picture *p, int i, int y_px16)
{
    const int span = PX(BOTTOM - TOP), at = y_px16 - PX(TOP);
    int k = (at * (WARP_POINTS - 1)) / span;
    k = k < 0 ? 0 : k > WARP_POINTS - 2 ? WARP_POINTS - 2 : k;
    const int y0 = TOP + (k * (BOTTOM - TOP)) / (WARP_POINTS - 1), y1 = TOP + ((k + 1) * (BOTTOM - TOP)) / (WARP_POINTS - 1);
    const int x0 = warp_point_x(p, i, y0), x1 = warp_point_x(p, i, y1);
    return x0 + ((x1 - x0) * (y_px16 - PX(y0))) / (PX(y1 - y0));
}

static int weft_at(const fabric_picture *p, int j, int x_px16)
{
    int k = ((x_px16 - PX(2)) * (WEFT_POINTS - 1)) / PX(316);
    k = k < 0 ? 0 : k > WEFT_POINTS - 2 ? WEFT_POINTS - 2 : k;
    const int xa = 2 + (k * 316) / (WEFT_POINTS - 1), xb = 2 + ((k + 1) * 316) / (WEFT_POINTS - 1);
    const int ya = weft_point_y(p, j, xa), yb = weft_point_y(p, j, xb);
    return ya + ((yb - ya) * (x_px16 - PX(xa))) / PX(xb - xa);
}

static void stroke_strings(const jim_canvas *c, const fabric_picture *p, int blue, int offset, const jim_style *s)
{
    jim_path path;
    jim_path_begin(&path, words, (int)(sizeof words / sizeof words[0]));
    if (blue) {
        for (int i = 0; i < w.n; i++) {
            for (int k = 0; k < WARP_POINTS; k++) {
                const int y = TOP + (k * (BOTTOM - TOP)) / (WARP_POINTS - 1);
                const int x = warp_point_x(p, i, y) + offset;
                if (k == 0) {
                    jim_move(&path, x, PX(y));
                } else {
                    jim_line_to(&path, x, PX(y));
                }
            }
        }
    } else {
        for (int j = 0; j < w.m + 2; j++) {
            const int row = weft_row(j);
            if (row < PX(TOP + 2) || row > PX(BOTTOM - 2)) {
                continue; /* slid past the bars */
            }
            for (int k = 0; k < WEFT_POINTS; k++) {
                const int x = 2 + (k * 316) / (WEFT_POINTS - 1);
                if (k == 0) {
                    jim_move(&path, PX(x), weft_point_y(p, j, x));
                } else {
                    jim_line_to(&path, PX(x), weft_point_y(p, j, x));
                }
            }
        }
    }
    jim_stroke(c, &path, s);
}

void fabric_draw_picture(const fabric_picture *p, const struct jim_canvas *canvas)
{
    if (canvas->y0 >= ART_ROWS) {
        return;
    }
    jim_canvas art = *canvas;
    if (art.y0 + art.height > ART_ROWS) {
        art.height = ART_ROWS - art.y0;
    }
    const jim_canvas *c = &art;
    /* the weave: more strings as it tightens */
    w.n = 8 + ((p->tight * (MAX_WARP - 8)) >> 15);
    w.m = 5 + ((p->tight * (MAX_WEFT - 5)) >> 15);
    w.spacing = PX(BOTTOM - TOP) / w.m;
    /* the position slides the green strings down: three spacings across the table */
    w.slide = (int)(((p->frame_q16 * 3u / 7u) & 0xFFFFu) * (uint32_t)w.spacing >> 16);
    const uint32_t rate = 97391u; /* 1 Hz a frame of the clock: 2^32 / 44100 */
    for (int i = 0; i < w.n; i++) {
        w.warp_amp[i] = swing(p, 1 + i);
        w.warp_now[i] = p->clock * (rate * (uint32_t)(5 + (i % 5) * 2) / 2u) + (uint32_t)i * 0x2F000000u;
    }
    for (int j = 0; j < w.m + 2; j++) {
        w.weft_amp[j] = swing(p, 2 + 3 * j);
        w.weft_now[j] = p->clock * (rate * (uint32_t)(6 + (j % 4) * 2) / 2u) + (uint32_t)j * 0x4A000000u;
    }
    const int width = LINE - (((LINE - FINE) * p->tight) >> 15); /* taut strings thinner */
    /* the bars (white), brighter as it tightens */
    jim_path bars;
    jim_path_begin(&bars, words, (int)(sizeof words / sizeof words[0]));
    jim_move(&bars, PX(3), PX(TOP - 4));
    jim_line_to(&bars, PX(317), PX(TOP - 4));
    jim_move(&bars, PX(3), PX(BOTTOM + 4));
    jim_line_to(&bars, PX(317), PX(BOTTOM + 4));
    const jim_style bar = style(WHITE, 26, 115 + ((p->tight * 141) >> 15));
    jim_stroke(c, &bars, &bar);
    /* the second ply (orange), beside each blue string, further off as the width opens */
    if (p->spread > 1638) {
        const int off = PX(3) / 2 + ((PX(2) * p->width) >> 15);
        const jim_style ply = style(ORANGE, FINE, 64 + ((p->spread * 192) >> 15));
        stroke_strings(c, p, 1, off, &ply);
    }
    const jim_style green = style(GREEN, width, 256), blue = style(BLUE, width, 256);
    stroke_strings(c, p, 0, 0, &green);
    stroke_strings(c, p, 1, 0, &blue);
    /* where a green string passes over a blue one: a short stretch of it again, over a black halo */
    jim_path over;
    jim_path_begin(&over, words, (int)(sizeof words / sizeof words[0]));
    int crossings = 0;
    for (int j = 0; j < w.m + 2; j++) {
        const int row = weft_row(j);
        if (row < PX(TOP + 2) || row > PX(BOTTOM - 2)) {
            continue;
        }
        for (int i = 0; i < w.n; i++) {
            if (!weft_over(p->table, i, j)) {
                continue;
            }
            const int x = warp_at(p, i, weft_at(p, j, warp_at(p, i, row))); /* the crossing, as drawn */
            jim_move(&over, x - PX(4), weft_at(p, j, x - PX(4)));
            jim_line_to(&over, x + PX(4), weft_at(p, j, x + PX(4)));
            crossings++;
        }
    }
    if (crossings) {
        const jim_style halo = style(JIM_BLACK, HALO, 256), again = style(GREEN, width, 256);
        jim_stroke(c, &over, &halo);
        jim_stroke(c, &over, &again);
    }
}
