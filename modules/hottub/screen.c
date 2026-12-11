/*
 * Hot Tub's screen: a round wooden hot tub seen from above at an angle (isometric, as Bricks and the stack page:
 * jim/iso.h, docs/drawing.md), and a grey cat taking the waters in it, leaning back with its arms along the rim and a
 * folded towel on its head. The staves and hoops are a warm tan, lit from the left; each part an encoder changes is in
 * that encoder's colour:
 *   blue    cutoff: the steam rising off the water, taller and stronger as the filter opens
 *   green   resonance: rings spreading on the water from the jets
 *   white   detune: bubbles on the water, more of them
 *   orange  lo-fi: the rim, smooth at none; turned up it wavers (the pitch drift) and turns to steps (the lost bits)
 * Motion follows what is heard (hottub.c, idle): the steam rises, the bubbles swell and pop, the rings spread and the
 * rim wavers as fast as it is loud; the cat shuts its eyes, nods and sways its tail. Silent, all of it stands still and
 * the cat looks at you.
 *
 * The tub is a cylinder: a circle of radius r on the floor is an ellipse r * 1.41 by r * 0.71 on the screen, so its
 * points are placed by their angle round that ellipse (0 the right, a quarter turn the front). Drawn back to front:
 * the staves, the rim's top, the inside wall, the water, what is on the water, the cat, the steam.
 */
#include "screen.h"

#include "jim/dsp/osc_sine.h"
#include "jim/gfx.h"
#include "jim/iso.h"
#include "jim/path.h"

#define P(v) ((int)((v) * JIM_SUB))
#define ART_ROWS HOTTUB_ART_ROWS

#define TAN JIM_RGB(0xd8, 0xb0, 0x80)
#define WATER JIM_RGB(0x80, 0x9c, 0xb8)
#define BLUE JIM_RGB(0x5b, 0x8d, 0xff)
#define GREEN JIM_RGB(0x1f, 0xe3, 0x9a)
#define WHITE JIM_RGB(0xee, 0xee, 0xee)
#define ORANGE JIM_RGB(0xff, 0xa6, 0x00)
#define CAT JIM_RGB(0xc4, 0xc8, 0xd6)   /* the cat's lines: a light grey, a little blue */
#define FUR JIM_RGB(0x5e, 0x61, 0x6c)   /* its coat */
#define MUZZLE JIM_RGB(0x9a, 0x9e, 0xac)
#define PINK JIM_RGB(0xff, 0x8c, 0xa8)  /* its nose and ears */
#define TOWEL JIM_RGB(0xf4, 0xe6, 0xc8)

#define FINE 18 /* 1.1 px */
#define LINE 22 /* 1.4 px */
#define RIM 30  /* 1.9 px */

/* The tub, in pixels: its middle, the rim's height on the screen, its radii on the floor, its wall, the water. */
#define CX 160
#define RIM_Y 65
#define OUTER 46
#define INNER 40
#define WALL 32   /* the staves' height */
#define DOWN 6    /* the water below the rim */
#define WATER_Y (RIM_Y + DOWN)
#define STAVES 16 /* round the front half */

/* A radius on the floor as the ellipse's on the screen. */
#define RX(r) (((r) * 362) >> 8)
#define RY(r) (((r) * 181) >> 8)

static int16_t words[2048]; /* off the stack (docs/drawing.md, speed 8): one path at a time */
static jim_iso s = { .words = words, .max = (int)(sizeof words / sizeof words[0]) };

static int sin_of(uint32_t turn)
{
    return jim_sine_table[turn >> JIM_SINE_INDEX_SHIFT];
}

static int cos_of(uint32_t turn)
{
    return sin_of(turn + 0x40000000u);
}

static void stroke(jim_rgb565 colour, int width, int alpha)
{
    jim_iso_stroke(&s, width, colour, alpha);
}

static void ellipse(int cx, int cy, int rx, int ry, uint32_t a0, uint32_t span, int n, int closed)
{
    for (int k = 0; k <= n; k++) {
        const uint32_t a = a0 + (span / (uint32_t)n) * (uint32_t)k;
        const int x = cx + ((rx * cos_of(a)) >> 15), y = cy + ((ry * sin_of(a)) >> 15);
        if (k == 0) {
            jim_move(&s.path, x, y);
        } else {
            jim_line_to(&s.path, x, y);
        }
    }
    if (closed) {
        jim_close(&s.path);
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

/* ---- The rim (orange): with the lo-fi it wavers (two slow waves round it, moving with the sound) and is drawn on a
 * coarser and coarser grid, in steps: the lost bits. The staves' tops and the water's front follow it. ---- */

typedef struct lofi {
    int sway, grid;
    uint32_t w1, w2;
} lofi;

static lofi rough;

static void rim_set(const hottub_picture *p)
{
    rough.sway = (P(2.6) * p->lofi) >> 15;
    rough.w1 = p->wobble * 3000u;
    rough.w2 = p->wobble * 1900u;
    rough.grid = p->lofi < 1638 ? 0 : P(1) + ((P(3) * (p->lofi - 1638)) / (32767 - 1638)); /* 1 .. 4 px */
}

/* The rim's point at angle `a` round a circle of radius `r` (pixels on the floor). */
static jim_iso_pt rim_at(uint32_t a, int r)
{
    int x = P(CX) + ((RX(P(r)) * cos_of(a)) >> 15);
    int y = P(RIM_Y) + ((RY(P(r)) * sin_of(a)) >> 15);
    y += (rough.sway * sin_of(a * 3u + rough.w1)) >> 15;
    y += ((rough.sway >> 1) * sin_of(a * 5u - rough.w2)) >> 15;
    if (rough.grid) { /* to the grid's nearest point */
        const int g = rough.grid;
        x = ((x + g / 2) / g) * g;
        y = ((y + (y < 0 ? -g : g) / 2) / g) * g;
    }
    return (jim_iso_pt){ x, y };
}

/* The whole rim at radius `r` as a closed path: on the grid, a step across and a step down between points. */
static void rim_path(int r)
{
    const int n = 56;
    jim_iso_pt last = { 0, 0 };
    for (int k = 0; k <= n; k++) {
        const jim_iso_pt at = rim_at((uint32_t)(k % n) * (0xFFFFFFFFu / (uint32_t)n), r);
        if (k == 0) {
            jim_iso_move(&s, at);
        } else if (rough.grid) {
            if (at.x != last.x) {
                jim_line_to(&s.path, at.x, last.y);
            }
            if (at.y != last.y) {
                jim_line_to(&s.path, at.x, at.y);
            }
        } else {
            jim_iso_line(&s, at);
        }
        last = at;
    }
    jim_close(&s.path);
}

/* ---- The tub's wood. ---- */

/* The staves: the front half of the cylinder, a face each, lit from the left (the leftmost 5/8 of the top's light,
 * the rightmost 3/8: jim/iso.h), then the seams between them, the two hoops, the sides and the foot. */
static void staves(void)
{
    const uint32_t step = 0x80000000u / STAVES;
    for (int k = 0; k < STAVES; k++) {
        const uint32_t a0 = (uint32_t)k * step, a1 = a0 + step;
        const jim_iso_pt t0 = rim_at(a0, OUTER), t1 = rim_at(a1, OUTER);
        const int x0 = P(CX) + ((RX(P(OUTER)) * cos_of(a0)) >> 15), x1 = P(CX) + ((RX(P(OUTER)) * cos_of(a1)) >> 15);
        const int y0 = P(RIM_Y + WALL) + ((RY(P(OUTER)) * sin_of(a0)) >> 15);
        const int y1 = P(RIM_Y + WALL) + ((RY(P(OUTER)) * sin_of(a1)) >> 15);
        const int light = 88 - ((28 * cos_of(a0 + step / 2)) >> 15); /* 60 at the right .. 116 at the left, of 256 */
        jim_iso_quad(&s, t0, t1, (jim_iso_pt){ x1, y1 }, (jim_iso_pt){ x0, y0 }, jim_iso_tint(TAN, light));
    }
    jim_iso_begin(&s); /* the seams */
    for (int k = 1; k < STAVES; k++) {
        const uint32_t a = (uint32_t)k * step;
        const jim_iso_pt top = rim_at(a, OUTER);
        jim_move(&s.path, top.x, top.y + P(2));
        jim_line_to(&s.path, P(CX) + ((RX(P(OUTER)) * cos_of(a)) >> 15),
                    P(RIM_Y + WALL) + ((RY(P(OUTER)) * sin_of(a)) >> 15));
    }
    stroke(TAN, FINE, 120);
    jim_iso_begin(&s); /* the hoops: the front half of the tub's outline a third and four fifths of the way down */
    for (int h = 0; h < 2; h++) {
        ellipse(P(CX), P(RIM_Y) + (h ? P(WALL) * 4 / 5 : P(WALL) / 3), RX(P(OUTER)), RY(P(OUTER)), 0, 0x80000000u, 20, 0);
    }
    stroke(TAN, LINE, 256);
    jim_iso_begin(&s); /* the sides and the foot */
    jim_iso_move(&s, rim_at(0x80000000u, OUTER));
    jim_line_to(&s.path, P(CX) - RX(P(OUTER)), P(RIM_Y + WALL));
    jim_iso_move(&s, rim_at(0, OUTER));
    jim_line_to(&s.path, P(CX) + RX(P(OUTER)), P(RIM_Y + WALL));
    ellipse(P(CX), P(RIM_Y + WALL), RX(P(OUTER)), RY(P(OUTER)), 0, 0x80000000u, 24, 0);
    stroke(TAN, LINE, 256);
}

/* The rim's top, the wall inside it, and the water: three fills, each inside the last, then the water's far edge. */
static void top_and_water(void)
{
    jim_iso_begin(&s);
    rim_path(OUTER);
    jim_iso_solid(&s, jim_iso_tint(ORANGE, 150));
    jim_iso_begin(&s);
    rim_path(INNER);
    jim_iso_solid(&s, jim_iso_tint(TAN, 44));
    /* The water: its own far edge, and at the front the rim's inside edge, which hides the rest. */
    const int n = 36, rx = RX(P(INNER)), ry = RY(P(INNER));
    jim_iso_begin(&s);
    for (int k = 0; k < n; k++) {
        const uint32_t a = (uint32_t)k * (0xFFFFFFFFu / (uint32_t)n);
        jim_iso_pt at = rim_at(a, INNER);
        if (a >= 0x80000000u) { /* the far half: the water's edge, never below the rim's front at that place */
            const jim_iso_pt front = rim_at(0u - a, INNER);
            at.x = P(CX) + ((rx * cos_of(a)) >> 15);
            at.y = P(WATER_Y) + ((ry * sin_of(a)) >> 15);
            at.y = at.y > front.y ? front.y : at.y;
        }
        if (k == 0) {
            jim_iso_move(&s, at);
        } else {
            jim_iso_line(&s, at);
        }
    }
    jim_close(&s.path);
    jim_iso_solid(&s, jim_iso_tint(WATER, 76));
    jim_iso_begin(&s);
    ellipse(P(CX), P(WATER_Y), rx, ry, 0x80000000u + 0x06000000u, 0x80000000u - 0x0C000000u, 22, 0);
    stroke(WATER, FINE, 170);
}

/* The rings (green): from two jets, two each, spreading while it sounds; stronger with the resonance, fading in over
 * its first tenth. Circles on the water: twice as wide as high. */
static void rings(const hottub_picture *p)
{
    if (p->resonance < 330) {
        return;
    }
    const int strength = p->resonance >= 3277 ? 60 + ((p->resonance * 190) >> 15) : (p->resonance * 80) / 3277;
    static const int jets[2][2] = { { CX - 27, WATER_Y + 9 }, { CX + 25, WATER_Y + 5 } };
    for (int j = 0; j < 2; j++) {
        for (int k = 0; k < 2; k++) {
            const uint32_t t = ((((p->rise >> 8) * 3u) >> 2) + (uint32_t)j * 21000u + (uint32_t)k * 32768u) & 0xFFFFu; /* Q16 */
            const int rx = P(3) + (int)((P(21) * t) >> 16), ry = rx >> 1;
            const int born = t < 8192u ? (int)(t >> 5) : 256, dying = (int)((65536u - t) >> 8);
            const int alpha = (strength * (born < dying ? born : dying)) >> 8;
            if (alpha < 8) {
                continue;
            }
            jim_iso_begin(&s);
            ellipse(P(jets[j][0]), P(jets[j][1]), rx, ry, 0, 0xFFFFFFFFu, 20, 1);
            stroke(GREEN, FINE, alpha);
        }
    }
}

/* The bubbles (white): more of them with the detune (the last fading in); each swells and pops in its own time while
 * it sounds, then comes up somewhere else. Three strokes, by how far through its life a bubble is. */
static void bubbles(const hottub_picture *p)
{
    const int32_t many = 2 * 32768 + p->detune * 14; /* Q15: 2 .. 16 */
    const int count = (int)((many + 32767) >> 15), part = (int)(many & 32767);
    static const int alphas[3] = { 110, 230, 150 };
    for (int group = 0; group < 3; group++) {
        jim_iso_begin(&s);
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
            const int reach = (int)((place >> 24) * 215u) >> 8;        /* 0..215 of 256 of the way out */
            const int x = P(CX) + ((((RX(P(INNER - 5)) * reach) >> 8) * cos_of(a)) >> 15);
            int y = ((((RY(P(INNER - 5)) * reach) >> 8) * sin_of(a)) >> 15);
            y = P(WATER_Y) + (y > 0 ? (y * 3) >> 2 : y); /* the front of the water is behind the rim */
            const int radius = P(0.9) + (int)((P(2.4) * f) >> 8);
            ellipse(x, y - radius / 2, radius, radius, 0, 0xFFFFFFFFu, 8, 1);
            any = 1;
        }
        if (any) {
            stroke(WHITE, FINE, alphas[group]);
        }
    }
}

/* The steam (blue): wisps off the water, taller and stronger as the cutoff opens. Each a slow wave rising, its
 * points every 3 px on the wave and moving up with it (style 9); the upper part fainter. Wisps `first` to `last`. */
static int wisp_x(int x0, int t, int scroll, int lambda)
{
    const int at = ((t - scroll) % lambda + lambda) % lambda;
    const uint32_t phase = (uint32_t)((at * 65536) / lambda) << 16;
    return x0 + (((P(1) + t / 9) * sin_of(phase)) >> 15);
}

static void steam(const hottub_picture *p, int first, int last)
{
    static const int8_t at_x[5] = { 4, -45, -27, 29, 46 }, at_y[5] = { -24, 2, 12, 10, 0 }; /* 0: behind the cat */
    const int strength = 70 + ((p->cutoff * 170) >> 15);
    const int stepping = P(3);
    for (int part = 0; part < 2; part++) {
        jim_iso_begin(&s);
        for (int w = first; w <= last; w++) {
            const uint32_t r = hash(0x57EAu + (uint32_t)w * 131u);
            const int base = P(WATER_Y + at_y[w]);
            const int tall = P(10) + (((P(44) * p->cutoff) >> 15) * (200 + (int)((r >> 4) & 55u))) / 256;
            const int from = part ? (tall * 11) / 20 : 0, to = part ? tall : (tall * 11) / 20 + P(1);
            const int lambda = P(22) + (int)((r >> 10) & 127u); /* the wave's length up the wisp */
            /* risen: about 6 px a second at full loudness (the rise is Q8 frames), its own start */
            const int scroll = (int)((p->rise / 117600u + ((r >> 17) & 1023u)) % (uint32_t)(lambda * stepping));
            const int x0 = P(CX + at_x[w]);
            const int shift = scroll % stepping;
            const int t0 = from + (((shift - from) % stepping) + stepping) % stepping;
            jim_move(&s.path, wisp_x(x0, from, scroll, lambda), base - from);
            for (int t = t0; t < to; t += stepping) {
                if (t > from) {
                    jim_line_to(&s.path, wisp_x(x0, t, scroll, lambda), base - t);
                }
            }
            jim_line_to(&s.path, wisp_x(x0, to, scroll, lambda), base - to);
        }
        stroke(BLUE, LINE, part ? strength / 2 : strength);
    }
}

/* ---- The cat: at the back of the tub, facing us, the water to its chest, an arm along the rim either side, a folded
 * towel on its head. In pixels from the middle of its face. Nobody's control: grey, its nose and ears pink. ---- */

#define CAT_X CX
#define CAT_Y 31
#define C(x, y) (P(CAT_X) + P(x)), (P(CAT_Y) + P(y))
#define HEAD(x, y) (P(CAT_X) + P(x)), (P(CAT_Y) + P(y) + nod) /* its head nods */
/* The same on either side (side: -1 the left, 1 the right): P() only of a literal, so nothing floats at run time. */
#define CS(x, y) (P(CAT_X) + side * P(x)), (P(CAT_Y) + P(y))
#define HEADS(x, y) (P(CAT_X) + side * P(x)), (P(CAT_Y) + P(y) + nod)
#define EYE(x, y) (P(CAT_X) + side * P(6) + P(x)), (P(CAT_Y) + P(y) + nod)

static void cat(const hottub_picture *p)
{
    const int loud = p->loud > 256 ? 256 : p->loud < 0 ? 0 : (int)p->loud;
    const int sway = (sin_of(p->wobble * 5200u) * loud) >> 8;  /* Q15: about a nod every 1.2 s while it sounds */
    const int nod = (P(1) * sway) >> 15;
    const int bliss = loud * 6 > 256 ? 256 : loud * 6;         /* its eyes shut as soon as it hears anything */

    /* The tail, out of the water in front of it, its tip swaying. */
    const int tip = (P(4) * sway) >> 15;
    jim_iso_begin(&s);
    jim_move(&s.path, C(21, 28));
    jim_curve_to(&s.path, C(21, 23), (P(CAT_X) + P(27) + tip / 2), (P(CAT_Y) + P(24)), (P(CAT_X) + P(27) + tip),
                 (P(CAT_Y) + P(18)));
    stroke(CAT, 40, 256);
    jim_iso_begin(&s); /* where it leaves the water */
    ellipse(P(CAT_X + 21), P(CAT_Y + 28), P(4), P(1.6), 0, 0xFFFFFFFFu, 10, 1);
    stroke(WATER, FINE, 170);

    /* The arms, back along the rim, a paw at each end. */
    for (int side = -1; side <= 1; side += 2) {
        jim_iso_begin(&s);
        jim_move(&s.path, CS(7, 7));
        jim_curve_to(&s.path, CS(14, 4), CS(22, 3), CS(28, 3.5));
        jim_curve_to(&s.path, CS(33, 4), CS(33, 10), CS(28, 10.5));
        jim_curve_to(&s.path, CS(22, 11), CS(15, 12), CS(9, 15));
        jim_close(&s.path);
        jim_iso_solid(&s, FUR);
        stroke(CAT, LINE, 256);
        jim_iso_begin(&s); /* its toes */
        jim_move(&s.path, CS(29, 5.5));
        jim_line_to(&s.path, CS(31, 6));
        jim_move(&s.path, CS(29, 8));
        jim_line_to(&s.path, CS(31, 8));
        stroke(CAT, FINE, 200);
    }

    /* The body, down into the water, and the ripple round it. */
    jim_iso_begin(&s);
    jim_move(&s.path, C(-9, 6));
    jim_curve_to(&s.path, C(-13, 11), C(-14, 17), C(-12, 22));
    jim_line_to(&s.path, C(12, 22));
    jim_curve_to(&s.path, C(14, 17), C(13, 11), C(9, 6));
    jim_close(&s.path);
    jim_iso_solid(&s, FUR);
    jim_iso_begin(&s);
    jim_move(&s.path, C(-10, 9));
    jim_curve_to(&s.path, C(-13, 13), C(-14, 18), C(-12, 22));
    jim_move(&s.path, C(10, 9));
    jim_curve_to(&s.path, C(13, 13), C(14, 18), C(12, 22));
    stroke(CAT, LINE, 256);
    jim_iso_begin(&s);
    ellipse(P(CAT_X), P(CAT_Y + 22), P(15), P(4), 0xF8000000u, 0x90000000u, 12, 0);
    stroke(WATER, FINE, 200);

    /* The head: a wide face, its ears part of the outline. */
    jim_iso_begin(&s);
    jim_move(&s.path, HEAD(-13.5, 1));
    jim_curve_to(&s.path, HEAD(-13.5, -2), HEAD(-13, -4), HEAD(-12.5, -6));
    jim_line_to(&s.path, HEAD(-12.5, -16.5));
    jim_line_to(&s.path, HEAD(-4.5, -10.5));
    jim_curve_to(&s.path, HEAD(-2, -11.3), HEAD(2, -11.3), HEAD(4.5, -10.5));
    jim_line_to(&s.path, HEAD(12.5, -16.5));
    jim_line_to(&s.path, HEAD(12.5, -6));
    jim_curve_to(&s.path, HEAD(13, -4), HEAD(13.5, -2), HEAD(13.5, 1));
    jim_curve_to(&s.path, HEAD(13.5, 8), HEAD(7, 11), HEAD(0, 11));
    jim_curve_to(&s.path, HEAD(-7, 11), HEAD(-13.5, 8), HEAD(-13.5, 1));
    jim_close(&s.path);
    jim_iso_solid(&s, FUR);
    stroke(CAT, LINE, 256);
    jim_iso_begin(&s); /* inside its ears */
    for (int side = -1; side <= 1; side += 2) {
        jim_move(&s.path, HEADS(10.5, -8));
        jim_line_to(&s.path, HEADS(10.8, -13));
        jim_line_to(&s.path, HEADS(7, -10));
    }
    stroke(PINK, FINE, 200);
    jim_iso_begin(&s); /* its muzzle */
    ellipse(P(CAT_X), P(CAT_Y + 5.2) + nod, P(5.5), P(3.6), 0, 0xFFFFFFFFu, 12, 1);
    jim_iso_solid(&s, MUZZLE);
    jim_iso_begin(&s); /* its nose */
    jim_move(&s.path, HEAD(-1.6, 2.6));
    jim_line_to(&s.path, HEAD(1.6, 2.6));
    jim_line_to(&s.path, HEAD(0, 4.4));
    jim_close(&s.path);
    jim_iso_solid(&s, PINK);
    jim_iso_begin(&s); /* its mouth */
    jim_move(&s.path, HEAD(-3, 5.6));
    jim_curve_to(&s.path, HEAD(-2.4, 7.4), HEAD(-0.6, 7.4), HEAD(0, 5));
    jim_curve_to(&s.path, HEAD(0.6, 7.4), HEAD(2.4, 7.4), HEAD(3, 5.6));
    stroke(JIM_BLACK, FINE, 256);
    jim_iso_begin(&s); /* its whiskers */
    for (int side = -1; side <= 1; side += 2) {
        jim_move(&s.path, HEADS(7, 4.6));
        jim_line_to(&s.path, HEADS(17.5, 3));
        jim_move(&s.path, HEADS(7, 6.2));
        jim_line_to(&s.path, HEADS(17, 7.6));
    }
    stroke(CAT, 14, 200);
    /* Its eyes: open and round while nothing sounds, shut and content while it does (they fade between). */
    if (bliss < 250) {
        jim_iso_begin(&s);
        for (int side = -1; side <= 1; side += 2) {
            ellipse(P(CAT_X + side * 6), P(CAT_Y - 1.5) + nod, P(1.5), P(1.9), 0, 0xFFFFFFFFu, 10, 1);
        }
        jim_fill_path(s.c, &s.path, JIM_BLACK, 256 - bliss);
    }
    if (bliss > 6) {
        jim_iso_begin(&s);
        for (int side = -1; side <= 1; side += 2) {
            jim_move(&s.path, EYE(-2.8, -2));
            jim_curve_to(&s.path, EYE(-1.6, 0.2), EYE(1.6, 0.2), EYE(2.8, -2));
        }
        stroke(JIM_BLACK, LINE, bliss);
    }

    /* The towel, folded, on its head between its ears: a little box (jim/iso.h). */
    s.ox = P(CAT_X);
    s.oy = P(CAT_Y - 14) + nod;
    const jim_iso_box towel = { -P(4), -P(4), 0, P(8), P(8), P(3) };
    jim_iso_draw_box(&s, &towel, TOWEL, 190, FINE, 256);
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
    s.c = &art;
    rim_set(p);
    staves();
    top_and_water();
    jim_iso_begin(&s);
    rim_path(OUTER);
    stroke(ORANGE, RIM, 256);
    jim_iso_begin(&s);
    rim_path(INNER);
    stroke(ORANGE, FINE, 170);
    rings(p);
    bubbles(p);
    steam(p, 0, 0);
    cat(p);
    steam(p, 1, 4);
}
