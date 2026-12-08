/*
 * Hot Tub's screen: a wooden hot tub seen from the front and a little above, line art on black (docs/drawing.md). The
 * staves and hoops are a warm tan; each part an encoder changes is in that encoder's colour:
 *   blue    cutoff: the steam rising off the water, taller and stronger as the filter opens
 *   green   resonance: rings spreading on the water from the jets
 *   white   detune: bubbles on the water, more of them
 *   orange  lo-fi: the rim, smooth at none; turned up it wavers (the pitch drift) and turns to steps (the lost bits)
 * Motion follows what is heard (hottub.c, idle): the steam rises, the bubbles swell and pop, the rings spread and the
 * rim wavers as fast as it is loud; silent, all of it stands still.
 */
#include "screen.h"

#include "jim/dsp/osc_sine.h"
#include "jim/gfx.h"
#include "jim/path.h"

#define P(v) ((int)((v) * JIM_SUB))
#define ART_ROWS HOTTUB_ART_ROWS

#define TAN JIM_RGB(0xd8, 0xb0, 0x80)
#define WATER JIM_RGB(0x80, 0x9c, 0xb8)
#define BLUE JIM_RGB(0x5b, 0x8d, 0xff)
#define GREEN JIM_RGB(0x1f, 0xe3, 0x9a)
#define WHITE JIM_RGB(0xee, 0xee, 0xee)
#define ORANGE JIM_RGB(0xff, 0xa6, 0x00)

#define FINE 18 /* 1.1 px */
#define LINE 22 /* 1.4 px */
#define RIM 30  /* 1.9 px */

/* The tub, in pixels: the rim's ellipse, the water inside it, the base's. */
#define CX 160
#define RIM_Y 58
#define RIM_RX 116
#define RIM_RY 27
#define WATER_Y 65
#define WATER_RX 98
#define WATER_RY 18
#define BASE_Y 119
#define BASE_RX 106
#define BASE_RY 12

static int16_t words[2048]; /* off the stack (docs/drawing.md, speed 8): one path at a time */
static jim_path path;

static int sin_of(uint32_t turn)
{
    return jim_sine_table[turn >> JIM_SINE_INDEX_SHIFT];
}

static int cos_of(uint32_t turn)
{
    return sin_of(turn + 0x40000000u);
}

static void begin(void)
{
    jim_path_begin(&path, words, (int)(sizeof words / sizeof words[0]));
}

static void stroke(const jim_canvas *c, jim_rgb565 colour, int width, int alpha)
{
    jim_style s = JIM_STYLE(colour);
    s.width = width;
    s.alpha = alpha > 256 ? 256 : alpha;
    s.join = JIM_JOIN_ROUND;
    s.cap = JIM_CAP_ROUND;
    jim_stroke(c, &path, &s);
}

static void ellipse(int cx, int cy, int rx, int ry, uint32_t a0, uint32_t span, int n, int closed)
{
    for (int k = 0; k <= n; k++) {
        const uint32_t a = a0 + (span / (uint32_t)n) * (uint32_t)k;
        const int x = cx + ((rx * cos_of(a)) >> 15), y = cy + ((ry * sin_of(a)) >> 15);
        if (k == 0) {
            jim_move(&path, x, y);
        } else {
            jim_line_to(&path, x, y);
        }
    }
    if (closed) {
        jim_close(&path);
    }
}

static uint32_t hash(uint32_t x)
{
    x *= 0x9E3779B1u;
    x ^= x >> 15;
    x *= 0x85EBCA77u;
    x ^= x >> 13;
    return x;
}

/* The tub's wood: its sides, the base's front, the staves and two hoops (y down: a quarter turn is the front). */
static void tub(const jim_canvas *c)
{
    begin();
    jim_move(&path, P(CX - RIM_RX), P(RIM_Y));
    jim_line_to(&path, P(CX - BASE_RX), P(BASE_Y));
    jim_move(&path, P(CX + RIM_RX), P(RIM_Y));
    jim_line_to(&path, P(CX + BASE_RX), P(BASE_Y));
    ellipse(P(CX), P(BASE_Y), P(BASE_RX), P(BASE_RY), 0, 0x80000000u, 28, 0);
    stroke(c, TAN, LINE, 256);
    begin(); /* the hoops: the front half of the tub's outline a third and four fifths of the way down */
    for (int h = 0; h < 2; h++) {
        const int f = h ? 205 : 85; /* of 256 */
        const int y = RIM_Y * 16 + (((BASE_Y - RIM_Y) * 16 * f) >> 8);
        const int rx = RIM_RX * 16 - (((RIM_RX - BASE_RX) * 16 * f) >> 8);
        const int ry = RIM_RY * 16 - (((RIM_RY - BASE_RY) * 16 * f) >> 8);
        ellipse(P(CX), y, rx, ry, 0, 0x80000000u, 28, 0);
    }
    stroke(c, TAN, LINE, 220);
    begin(); /* the staves: from the rim's front to the base's, at the same angle round */
    for (int k = -5; k <= 5; k++) {
        const uint32_t a = 0x40000000u + (uint32_t)(k * 0x0AAAAAAA); /* a quarter turn, +-k/24 of a turn */
        jim_move(&path, P(CX) + ((P(RIM_RX) * cos_of(a)) >> 15), P(RIM_Y) + ((P(RIM_RY) * sin_of(a)) >> 15) + P(2));
        jim_line_to(&path, P(CX) + ((P(BASE_RX) * cos_of(a)) >> 15), P(BASE_Y) + ((P(BASE_RY) * sin_of(a)) >> 15));
    }
    stroke(c, TAN, FINE, 110);
    begin(); /* the water's edge */
    ellipse(P(CX), P(WATER_Y), P(WATER_RX), P(WATER_RY), 0, 0xFFFFFFFFu, 32, 1);
    stroke(c, WATER, FINE, 150);
}

/* The rings (green): from two jets, two each, spreading while it sounds; stronger with the resonance, fading in over
 * its first tenth. */
static void rings(const jim_canvas *c, const hottub_picture *p)
{
    if (p->resonance < 330) {
        return;
    }
    const int strength = p->resonance >= 3277 ? 60 + ((p->resonance * 190) >> 15) : (p->resonance * 80) / 3277;
    static const int jets[2][2] = { { CX - 46, WATER_Y + 3 }, { CX + 50, WATER_Y + 1 } };
    for (int j = 0; j < 2; j++) {
        for (int k = 0; k < 2; k++) {
            const uint32_t t = ((((p->rise >> 8) * 3u) >> 2) + (uint32_t)j * 21000u + (uint32_t)k * 32768u) & 0xFFFFu; /* Q16 */
            const int rx = P(3) + (int)((P(30) * t) >> 16), ry = P(0.8) + (int)((P(8) * t) >> 16);
            const int born = t < 8192u ? (int)(t >> 5) : 256, dying = (int)((65536u - t) >> 8);
            const int alpha = (strength * (born < dying ? born : dying)) >> 8;
            if (alpha < 8) {
                continue;
            }
            begin();
            ellipse(P(jets[j][0]), P(jets[j][1]), rx, ry, 0, 0xFFFFFFFFu, 20, 1);
            stroke(c, GREEN, FINE, alpha);
        }
    }
}

/* The bubbles (white): more of them with the detune (the last fading in); each swells and pops in its own time while
 * it sounds, then comes up somewhere else. Three strokes, by how far through its life a bubble is. */
static void bubbles(const jim_canvas *c, const hottub_picture *p)
{
    const int32_t many = 2 * 32768 + p->detune * 14; /* Q15: 2 .. 16 */
    const int count = (int)((many + 32767) >> 15), part = (int)(many & 32767);
    static const int alphas[3] = { 110, 230, 150 };
    for (int group = 0; group < 3; group++) {
        begin();
        int any = 0;
        for (int b = 0; b < count; b++) {
            const uint32_t r = hash(0xB0BBu + (uint32_t)b * 7919u);
            const uint32_t period = 30000u + (r & 32767u);           /* Q8 frames of the rise: about 0.7 to 1.4 s */
            const uint32_t at = (p->rise >> 8) + (r >> 12);
            const uint32_t life = at / period, f = ((at % period) << 8) / period; /* this life, and 0..255 through it */
            if ((int)(f * 3 >> 8) != group) {
                continue;
            }
            if (b == count - 1 && part && part < 16384 && group != 1) {
                continue; /* the newest bubble shows only in its fullest third until it is half in (style 7) */
            }
            const uint32_t place = hash(r ^ (life * 0x9E37u));
            const uint32_t a = place << 8;
            const int reach = (int)((place >> 24) * 225u) >> 8;        /* 0..225 of 256 of the way out */
            const int x = P(CX) + ((((P(WATER_RX - 6) * reach) >> 8) * cos_of(a)) >> 15);
            const int y = P(WATER_Y) + ((((P(WATER_RY - 2) * reach) >> 8) * sin_of(a)) >> 15);
            const int radius = P(0.9) + (int)((P(2.4) * f) >> 8);
            ellipse(x, y - radius / 2, radius, radius, 0, 0xFFFFFFFFu, 8, 1);
            any = 1;
        }
        if (any) {
            stroke(c, WHITE, FINE, alphas[group]);
        }
    }
}

/* The rim (orange): an ellipse that, with the lo-fi, wavers (two slow waves round it, moving with the sound) and is
 * drawn on a coarser and coarser grid, in steps: the lost bits. */
static void rim(const jim_canvas *c, const hottub_picture *p, int rx, int ry, int width, int alpha)
{
    const int n = 56;
    const int sway = (P(2.6) * p->lofi) >> 15;
    const uint32_t w1 = p->wobble * 3000u, w2 = p->wobble * 1900u;
    const int grid = p->lofi < 1638 ? 0 : P(1) + ((P(3) * (p->lofi - 1638)) / (32767 - 1638)); /* 1 .. 4 px */
    begin();
    int last_x = 0, last_y = 0;
    for (int k = 0; k <= n; k++) {
        const uint32_t a = (uint32_t)(k % n) * (0xFFFFFFFFu / (uint32_t)n);
        int x = P(CX) + ((rx * cos_of(a)) >> 15);
        int y = P(RIM_Y) + ((ry * sin_of(a)) >> 15);
        y += (sway * sin_of(a * 3u + w1)) >> 15;
        y += ((sway >> 1) * sin_of(a * 5u - w2)) >> 15;
        if (grid) { /* to the grid's nearest point, then a step across and a step down */
            x = ((x + grid / 2) / grid) * grid;
            y = ((y + (y < 0 ? -grid : grid) / 2) / grid) * grid;
        }
        if (k == 0) {
            jim_move(&path, x, y);
        } else if (grid) {
            if (x != last_x) {
                jim_line_to(&path, x, last_y);
            }
            if (y != last_y) {
                jim_line_to(&path, x, y);
            }
        } else {
            jim_line_to(&path, x, y);
        }
        last_x = x;
        last_y = y;
    }
    jim_close(&path);
    stroke(c, ORANGE, width, alpha);
}

/* The steam (blue): five wisps off the water, taller and stronger as the cutoff opens. Each a slow wave rising, its
 * points every 3 px on the wave and moving up with it (style 9); the upper part fainter. */
static int wisp_x(int x0, int t, int scroll, int lambda)
{
    const int s = ((t - scroll) % lambda + lambda) % lambda;
    const uint32_t phase = (uint32_t)((s * 65536) / lambda) << 16;
    return x0 + (((P(1) + t / 9) * sin_of(phase)) >> 15);
}

static void steam(const jim_canvas *c, const hottub_picture *p)
{
    static const int8_t at_x[5] = { -64, -32, 2, 34, 62 };
    const int strength = 70 + ((p->cutoff * 170) >> 15);
    const int stepping = P(3);
    for (int part = 0; part < 2; part++) {
        begin();
        for (int w = 0; w < 5; w++) {
            const uint32_t r = hash(0x57EAu + (uint32_t)w * 131u);
            const int base = P(WATER_Y - 2) + (int)((r & 7u) * 8u);
            const int tall = P(10) + (((P(44) * p->cutoff) >> 15) * (200 + (int)((r >> 4) & 55u))) / 256;
            const int from = part ? (tall * 11) / 20 : 0, to = part ? tall : (tall * 11) / 20 + P(1);
            const int lambda = P(22) + (int)((r >> 10) & 127u); /* the wave's length up the wisp */
            /* risen: about 6 px a second at full loudness (the rise is Q8 frames), its own start */
            const int scroll = (int)((p->rise / 117600u + ((r >> 17) & 1023u)) % (uint32_t)(lambda * stepping));
            const int x0 = P(CX + at_x[w]);
            const int shift = scroll % stepping;
            const int t0 = from + (((shift - from) % stepping) + stepping) % stepping;
            jim_move(&path, wisp_x(x0, from, scroll, lambda), base - from);
            for (int t = t0; t < to; t += stepping) {
                if (t > from) {
                    jim_line_to(&path, wisp_x(x0, t, scroll, lambda), base - t);
                }
            }
            jim_line_to(&path, wisp_x(x0, to, scroll, lambda), base - to);
        }
        stroke(c, BLUE, LINE, part ? strength / 2 : strength);
    }
}

void hottub_draw_picture(const hottub_picture *p, const struct jim_canvas *canvas)
{
    if (canvas->y0 >= ART_ROWS) {
        return;
    }
    jim_canvas art = *canvas; /* the art owns rows 0-135; the bar is below */
    if (art.y0 + art.height > ART_ROWS) {
        art.height = ART_ROWS - art.y0;
    }
    const jim_canvas *c = &art;
    tub(c);
    rings(c, p);
    bubbles(c, p);
    rim(c, p, P(RIM_RX), P(RIM_RY), RIM, 256);
    rim(c, p, P(RIM_RX - 9), P(RIM_RY - 5), FINE, 170);
    steam(c, p);
}
