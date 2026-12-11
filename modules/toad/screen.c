/*
 * Toad's screen: a fat toad sitting in a swamp, seen from above at an angle (the isometric view of Bricks and the
 * stack page, docs/drawing.md, but nothing here is a block: the toad is round). Murky water fills the screen; lily
 * pads float on it, reeds stand at the back, flies drift over. The toad is its own colours, an olive back, a pale
 * chin, gold eyes, lit from the left; each part an encoder changes is in that encoder's colour:
 *   blue    vowel: the mouth, narrow for "oo", wide for "ee", opening as it sings
 *   green   murk: the swamp: the water greener, the rings spreading from the toad stronger, the pads brighter
 *   white   buzz: the flies, tiny dots, more of them; they dart faster as it gets louder
 *   orange  size: the throat, a sac under its chin, bigger with the size and swelling with the voice
 * Motion follows what is heard (toad.c, follow_sound): the mouth opens with the level and takes the vowel being sung,
 * the throat swells and the toad breathes with the level; silent, it sits still (the water's rings drift on, slowly).
 *
 * Coordinates are pixels from the toad's middle, times JIM_SUB. Things lying flat on the water are twice as wide as
 * high. Drawn back to front.
 */
#include "screen.h"

#include "jim/dsp/osc_sine.h"
#include "jim/gfx.h"
#include "jim/iso.h"
#include "jim/path.h"

#define P(v) ((int)((v) * JIM_SUB)) /* pixels; a decimal only in a literal (folded): no floats at run time */
#define ART_ROWS 136

#define TAN JIM_RGB(0xe8, 0xd6, 0xa8)   /* the toad's lines */
#define BACK JIM_RGB(0x7e, 0x76, 0x40)  /* its back: olive */
#define LIGHT JIM_RGB(0x9c, 0x92, 0x50) /* where the light falls */
#define SHADE JIM_RGB(0x50, 0x4a, 0x28) /* its right side, away from the light */
#define CHIN JIM_RGB(0xd2, 0xc6, 0x92)
#define GOLD JIM_RGB(0xf2, 0xc2, 0x40)  /* its eyes */
#define BLUE JIM_RGB(0x5b, 0x8d, 0xff)
#define GREEN JIM_RGB(0x1f, 0xe3, 0x9a)
#define WHITE JIM_RGB(0xee, 0xee, 0xee)
#define ORANGE JIM_RGB(0xff, 0xa6, 0x00)
#define INSIDE JIM_RGB(0x0d, 0x1a, 0x3a) /* the mouth's inside: blue, nearly black */

#define FINE 18  /* 1.1 px */
#define LINE 22  /* 1.4 px */
#define THICK 26 /* 1.6 px */

#define CX 166 /* the toad's middle on the screen */
#define CY 66
#define HX (-22) /* its head's middle, from its own */
#define HY 6

static int16_t words[1024]; /* off the stack (docs/drawing.md, speed 8): one path at a time */
static jim_iso s = { .words = words, .max = (int)(sizeof words / sizeof words[0]) };
static int breath; /* the toad's rise as it breathes in, JIM_SUB */

#define T(x, y) (P(CX) + P(x)), (P(CY) + P(y) - breath)          /* a point of the toad */
#define M(x, y) (P(CX + HX) + side * P(x)), (P(CY + HY) + P(y)) /* mirrored about its head's middle: its legs */

static int sin_of(uint32_t turn)
{
    return jim_sine_table[turn >> JIM_SINE_INDEX_SHIFT];
}

static int cos_of(uint32_t turn)
{
    return sin_of(turn + 0x40000000u);
}

static uint32_t hash(uint32_t x)
{
    x *= 0x9E3779B1u;
    x ^= x >> 15;
    x *= 0x85EBCA77u;
    x ^= x >> 13;
    return x;
}

static void ellipse(int cx, int cy, int rx, int ry, uint32_t a0, uint32_t span, int n, int closed)
{
    for (int k = 0; k <= n - closed; k++) {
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

/* A round part: filled, then (width set) outlined. */
static void blob(int cx, int cy, int rx, int ry, int n, jim_rgb565 fill, int width, jim_rgb565 line)
{
    jim_iso_begin(&s);
    ellipse(cx, cy, rx, ry, 0, 0xFFFFFFFFu, n, 1);
    jim_iso_solid(&s, fill);
    if (width) {
        jim_iso_stroke(&s, width, line, 256);
    }
}

/* The swamp (green): murky water over the whole picture, lily pads on it, reeds at the back. */
static void swamp(const toad_picture *p)
{
    jim_fill(s.c, 0, 0, 320, ART_ROWS, jim_iso_tint(GREEN, 14 + ((p->murk * 22) >> 15)));
    /* lily pads: discs lying flat, a notch cut in each: x, y, radius across, where the notch is (1/16 turn) */
    static const int16_t pads[6][4] = { { 44, 104, 19, 3 }, { 272, 100, 16, 9 }, { 250, 30, 12, 6 },
                                        { 58, 26, 11, 12 }, { 300, 62, 9, 1 }, { 18, 62, 10, 7 } };
    const jim_rgb565 leaf = jim_iso_tint(GREEN, 62 + ((p->murk * 40) >> 15));
    for (int k = 0; k < 6; k++) {
        const int rx = P(pads[k][2]), ry = rx >> 1;
        for (int pass = 0; pass < 2; pass++) {
            jim_iso_begin(&s);
            ellipse(P(pads[k][0]), P(pads[k][1]), rx, ry, (uint32_t)pads[k][3] << 28, 0xE4000000u, 16, 0);
            jim_line_to(&s.path, P(pads[k][0]), P(pads[k][1]));
            jim_close(&s.path);
            if (pass == 0) {
                jim_iso_solid(&s, leaf);
            } else {
                jim_iso_stroke(&s, FINE, GREEN, 190);
            }
        }
    }
    /* reeds: a clump in each far corner, a cattail on some */
    static const int16_t reeds[9][4] = { { 92, 34, -3, 30 }, { 98, 36, 2, 24 }, { 104, 33, 6, 31 }, { 86, 37, -8, 20 },
                                         { 222, 22, -4, 20 }, { 228, 24, 1, 23 }, { 234, 22, 6, 17 },
                                         { 284, 44, -3, 26 }, { 290, 45, 4, 21 } }; /* foot x, y; lean; height */
    jim_iso_begin(&s);
    for (int k = 0; k < 9; k++) {
        const int x = reeds[k][0], y = reeds[k][1], lean = reeds[k][2], tall = reeds[k][3];
        jim_move(&s.path, P(x), P(y));
        jim_curve_to(&s.path, P(x), P(y - tall / 2), P(x + lean / 2), P(y - tall * 3 / 4), P(x + lean), P(y - tall));
    }
    jim_iso_stroke(&s, LINE, GREEN, 150);
    jim_iso_begin(&s);
    for (int k = 0; k < 9; k += 2) { /* the cattails: short and thick, near the top */
        const int x = reeds[k][0] + reeds[k][2], y = reeds[k][1] - reeds[k][3];
        jim_move(&s.path, P(x), P(y + 2));
        jim_line_to(&s.path, P(x) - reeds[k][2] * 3, P(y + 9));
    }
    jim_iso_stroke(&s, P(3), TAN, 150);
}

/* Rings on the water round the toad (green), spreading slowly: `front` 0, all of each before the toad is drawn; 1,
 * their near halves again, over its feet. */
static void rings(const toad_picture *p, int front)
{
    const int murk = 70 + ((186 * p->murk) >> 15);
    const uint32_t now = (p->clock >> 4) * 23u; /* a ring crosses in about 7.5 s */
    for (int k = 0; k < 3; k++) {
        const uint32_t t = (now + (uint32_t)k * 21845u) & 0xFFFFu; /* Q16 across */
        const int rx = P(62) + (int)((P(46) * t) >> 16);
        const int born = t < 8192u ? (int)(t >> 5) : 256, dying = (int)((65536u - t) >> 8);
        const int alpha = (murk * (born < dying ? born : dying)) >> 8;
        if (alpha < 8) {
            continue;
        }
        jim_iso_begin(&s);
        if (front) {
            ellipse(P(CX - 4), P(CY + 24), rx, rx * 3 / 8, 0x06000000u, 0x74000000u, 14, 0);
        } else {
            ellipse(P(CX - 4), P(CY + 24), rx, rx * 3 / 8, 0, 0xFFFFFFFFu, 28, 1);
        }
        jim_iso_stroke(&s, FINE, GREEN, alpha);
    }
    if (front) { /* where it sits in the water: a line round its feet */
        jim_iso_begin(&s);
        ellipse(P(CX - 4), P(CY + 26), P(58), P(15), 0x08000000u, 0x70000000u, 16, 0);
        jim_iso_stroke(&s, LINE, GREEN, 120 + ((p->murk * 100) >> 15));
    }
}

/* A front leg (side -1: its right, on our left): a fat arm down from the shoulder, three toes in the water. */
static void front_leg(int side)
{
    jim_iso_begin(&s);
    jim_move(&s.path, M(25, 9));
    jim_curve_to(&s.path, M(37, 12), M(40, 25), M(35, 31));
    jim_line_to(&s.path, M(23, 32));
    jim_curve_to(&s.path, M(25, 26), M(23, 19), M(16, 15));
    jim_close(&s.path);
    jim_iso_solid(&s, side < 0 ? LIGHT : BACK);
    jim_iso_begin(&s);
    jim_move(&s.path, M(25, 9));
    jim_curve_to(&s.path, M(37, 12), M(40, 25), M(35, 31));
    jim_line_to(&s.path, M(23, 32));
    jim_curve_to(&s.path, M(25, 26), M(23, 19), M(17, 16));
    jim_move(&s.path, M(35, 31)); /* its toes */
    jim_line_to(&s.path, M(42, 35));
    jim_move(&s.path, M(30, 32));
    jim_line_to(&s.path, M(31, 37));
    jim_move(&s.path, M(24, 32));
    jim_line_to(&s.path, M(19, 36));
    jim_iso_stroke(&s, LINE, TAN, 256);
}

/* An eye: a bump on its head, a gold eye in it looking our way, its pupil lying flat as a toad's does. */
static void eye(int x, int y)
{
    jim_iso_begin(&s);
    ellipse(x, y - breath, P(10), P(9), 0, 0xFFFFFFFFu, 16, 1);
    jim_iso_solid(&s, LIGHT);
    jim_iso_stroke(&s, LINE, TAN, 256);
    blob(x - P(1.5), y + P(1.5) - breath, P(6.5), P(5.5), 14, GOLD, 0, 0);
    blob(x - P(1.5), y + P(1.8) - breath, P(4.6), P(2.1), 10, JIM_BLACK, 0, 0);
    jim_iso_begin(&s); /* the light in it */
    jim_move(&s.path, x - P(4), y - P(1) - breath);
    jim_line_to(&s.path, x - P(3.4), y - P(1) - breath);
    jim_iso_stroke(&s, P(1.6), WHITE, 256);
}

/* The flies (white): tiny dots and their trails, more of them with the buzz, faster as it gets louder. */
static void flies(const toad_picture *p)
{
    const int count = (p->buzz * 18 + 16384) >> 15;
    if (!count) {
        return;
    }
    const uint32_t f = p->flies >> 8; /* frames, of the flies' clock */
    for (int pass = 0; pass < 2; pass++) { /* their faint trails, then the flies: dots */
        jim_iso_begin(&s);
        for (int k = 0; k < count; k++) {
            const uint32_t r = hash(31u + (uint32_t)k * 7919u), r2 = hash(r);
            const int cx = P(40) + (int)(((r & 0xFFFFu) * (uint32_t)P(240)) >> 16);
            const int cy = P(8) + (int)(((r >> 16) * (uint32_t)P(30)) >> 16);
            const int ax = P(8) + (int)(((r2 & 0xFFu) * (uint32_t)P(24)) >> 8);
            const int ay = P(3) + (int)((((r2 >> 8) & 0xFFu) * (uint32_t)P(8)) >> 8);
            const uint32_t rate = 12400u + ((r2 >> 16) & 0x5FFFu), ph = r2 << 3;
            int x[2], y[2];
            for (int back = 0; back < 2; back++) { /* now, and 60 ms ago */
                const uint32_t a = (f - (uint32_t)back * 2646u) * rate + ph;
                x[back] = cx + ((ax * sin_of(a)) >> 15);
                y[back] = cy + ((ay * sin_of(a * 23u / 10u + ph * 2u)) >> 15);
            }
            if (pass == 0) {
                jim_move(&s.path, x[1], y[1]);
                jim_line_to(&s.path, x[0], y[0]);
            } else {
                jim_move(&s.path, x[0] - P(0.3), y[0]);
                jim_line_to(&s.path, x[0] + P(0.3), y[0]);
            }
        }
        if (pass == 0) {
            jim_iso_stroke(&s, FINE, WHITE, 90);
        } else {
            jim_iso_stroke(&s, P(1.8), WHITE, 256); /* round caps: a dot */
        }
    }
}

void toad_draw_picture(const toad_picture *p, const struct jim_canvas *canvas)
{
    if (canvas->y0 >= ART_ROWS) {
        return;
    }
    jim_canvas art = *canvas; /* the art owns rows 0-135; the bar is below */
    if (art.y0 + art.height > ART_ROWS) {
        art.height = ART_ROWS - art.y0;
    }
    s.c = &art;
    const int loud = p->loud > 256 ? 256 : p->loud < 0 ? 0 : (int)p->loud;
    breath = (P(1.5) * loud) >> 8;

    swamp(p);
    rings(p, 0);

    /* its hind leg, folded against its side, and the long foot before it */
    blob(P(CX + 50), P(CY + 8), P(19), P(14), 18, SHADE, LINE, TAN);
    jim_iso_begin(&s);
    jim_move(&s.path, P(CX + 40), P(CY + 19));
    jim_line_to(&s.path, P(CX + 30), P(CY + 30));
    jim_move(&s.path, P(CX + 44), P(CY + 21));
    jim_line_to(&s.path, P(CX + 39), P(CY + 32));
    jim_move(&s.path, P(CX + 49), P(CY + 22));
    jim_line_to(&s.path, P(CX + 49), P(CY + 32));
    jim_iso_stroke(&s, LINE, TAN, 256);

    /* its body: a round back, in shade down its right side, the light on top; warts */
    jim_iso_begin(&s);
    ellipse(P(CX + 8), P(CY - 5) - breath / 2, P(47), P(30) + breath / 2, 0, 0xFFFFFFFFu, 28, 1);
    jim_iso_solid(&s, SHADE);
    jim_iso_stroke(&s, LINE, TAN, 256);
    blob(P(CX + 1), P(CY - 10) - breath, P(38), P(21), 24, BACK, 0, 0);
    blob(P(CX - 6), P(CY - 15) - breath, P(24), P(11), 18, LIGHT, 0, 0);
    static const int8_t warts[7][3] = { { 22, -24, 3 }, { 36, -12, 4 }, { 14, -8, 3 }, { 40, 4, 3 }, { 26, 6, 2 },
                                        { 4, -26, 2 }, { 48, -8, 2 } };
    jim_iso_begin(&s);
    for (int k = 0; k < 7; k++) {
        ellipse(P(CX + warts[k][0]), P(CY + warts[k][1]) - breath, P(warts[k][2]), (P(warts[k][2]) * 3) >> 2,
                0x70000000u, 0xA0000000u, 6, 0);
    }
    jim_iso_stroke(&s, FINE, TAN, 170);

    /* its head: wide and flat, turned a little to our left, a pale chin under the mouth */
    jim_iso_begin(&s);
    ellipse(P(CX + HX), P(CY + HY) - breath, P(35), P(21), 0, 0xFFFFFFFFu, 26, 1);
    jim_iso_solid(&s, BACK);
    jim_iso_stroke(&s, LINE, TAN, 256);
    blob(P(CX + HX - 3), P(CY + HY - 7) - breath, P(26), P(10), 18, LIGHT, 0, 0);
    jim_iso_begin(&s);
    ellipse(P(CX + HX), P(CY + HY + 12) - breath, P(27), P(8), 0x02000000u, 0x7C000000u, 12, 0);
    jim_close(&s.path);
    jim_iso_solid(&s, CHIN);

    eye(P(CX + HX - 19), P(CY + HY - 15));
    eye(P(CX + HX + 16), P(CY + HY - 17));
    jim_iso_begin(&s); /* its nostrils */
    jim_move(&s.path, T(HX - 6, HY - 1));
    jim_line_to(&s.path, T(HX - 5.4, HY - 1));
    jim_move(&s.path, T(HX + 4, HY - 1.5));
    jim_line_to(&s.path, T(HX + 4.6, HY - 1.5));
    jim_iso_stroke(&s, P(1.6), SHADE, 256);

    /* the throat (orange): a round sac under the chin, bigger with the size, swelling with the voice */
    const int swell = ((1024 + ((3072 * p->size) >> 15)) * (3482 + ((1229 * loud) >> 8))) >> 12; /* Q12: 0.21 .. 1.15 */
    const int r = P(4) + ((P(8) * swell) >> 12);
    const int sac_y = P(CY + HY + 15) + (r * 3) / 4 - breath;
    jim_iso_begin(&s);
    ellipse(P(CX + HX), sac_y, (r * 5) / 4, r, 0, 0xFFFFFFFFu, 18, 1);
    jim_iso_solid(&s, jim_iso_tint(ORANGE, 130));
    jim_iso_stroke(&s, LINE, ORANGE, 256);
    jim_iso_begin(&s); /* the light on it */
    ellipse(P(CX + HX), sac_y, (r * 3) / 4, (r * 5) / 8, 0x88000000u, 0x28000000u, 5, 0);
    jim_iso_stroke(&s, FINE, ORANGE, 200);

    /* the mouth (blue): right across its face, the vowel's width, as open as it is loud */
    static const int8_t wide[6] = { 13, 17, 24, 28, 31, 31 }, open[6] = { 8, 9, 9, 6, 4, 4 }; /* u, o, a, e, i */
    const int32_t v = p->vowel < 0 ? 0 : p->vowel > (4 << 16) ? (4 << 16) : p->vowel;
    const int i = (int)(v >> 16), f = (int)((v & 0xFFFF) >> 8);
    const int hw = P(wide[i]) + (((P(wide[i + 1]) - P(wide[i])) * f) >> 8);
    const int drop = (((P(open[i]) + (((P(open[i + 1]) - P(open[i])) * f) >> 8))) * loud) >> 8;
    const int mx = P(CX + HX), my = P(CY + HY + 7) - breath, dip = P(4) + hw / 6;
    if (drop > P(1)) {
        jim_iso_begin(&s);
        jim_move(&s.path, mx - hw, my);
        jim_curve_to(&s.path, mx - hw / 2, my + dip, mx + hw / 2, my + dip, mx + hw, my);
        jim_curve_to(&s.path, mx + hw / 2, my + dip + 2 * drop, mx - hw / 2, my + dip + 2 * drop, mx - hw, my);
        jim_close(&s.path);
        jim_iso_solid(&s, INSIDE);
        jim_iso_begin(&s); /* the lower lip, and the tongue */
        jim_move(&s.path, mx + hw, my);
        jim_curve_to(&s.path, mx + hw / 2, my + dip + 2 * drop, mx - hw / 2, my + dip + 2 * drop, mx - hw, my);
        if (drop > P(3)) {
            ellipse(mx, my + (dip * 3) / 4 + (drop * 3) / 2, hw / 3, drop / 2, 0x80000000u, 0x80000000u, 8, 0);
        }
        jim_iso_stroke(&s, FINE, BLUE, 256);
    }
    jim_iso_begin(&s);
    jim_move(&s.path, mx - hw - P(3), my - P(2.5)); /* the corners turn up */
    jim_line_to(&s.path, mx - hw, my);
    jim_curve_to(&s.path, mx - hw / 2, my + dip, mx + hw / 2, my + dip, mx + hw, my);
    jim_line_to(&s.path, mx + hw + P(3), my - P(2.5));
    jim_iso_stroke(&s, THICK, BLUE, 256);

    front_leg(-1);
    front_leg(1);
    rings(p, 1);
    flies(p);
}
