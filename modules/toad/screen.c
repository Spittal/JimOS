/*
 * Toad's screen: a toad drawn front on in contour lines, like a portrait (the owner's chosen mockup,
 * tools/mockups/engines.html; docs/drawing.md). It sits in shallow water; flies drift round it. The toad's own lines are
 * a warm tan; each part an encoder changes is in that encoder's colour:
 *   blue    vowel: the mouth, wide or round, opening as it sings; the jaw drops from the corners, the head leans
 *           back a step at a time, and the tongue shows
 *   green   murk: ripples on the water (its surface always shows)
 *   white   buzz: the flies, tiny dots, more of them; they dart faster as it gets louder
 *   orange  size: the throat, swelling, and pulsing with the voice
 * Motion follows what is heard (toad.c, follow_sound): the mouth opens with the level and takes the vowel being sung,
 * the throat and the breathing follow the level; silent, it sits still.
 *
 * Coordinates are the mockup's pixels, times JIM_SUB. The face is drawn once per side: the right half mirrors the left
 * (x -> 320 - x), both halves in one path, one stroke.
 */
#include "screen.h"

#include "jim/dsp/osc_sine.h"
#include "jim/gfx.h"
#include "jim/path.h"

#define P(v) ((int)((v) * JIM_SUB)) /* the mockup's pixels; a decimal only in a literal (folded): no floats at run time */
#define ART_ROWS 136

#define TAN JIM_RGB(0xe8, 0xd6, 0xa8)
#define BLUE JIM_RGB(0x5b, 0x8d, 0xff)
#define GREEN JIM_RGB(0x1f, 0xe3, 0x9a)
#define WHITE JIM_RGB(0xee, 0xee, 0xee)
#define ORANGE JIM_RGB(0xff, 0xa6, 0x00)
#define TONGUE JIM_RGB(0x0d, 0x1a, 0x3a)

#define FINE 18  /* 1.1 px */
#define LINE 22  /* 1.4 px */
#define THICK 24 /* 1.5 px */

#define YM P(88) /* the mouth's line */

/* ---- A pen: the path being built, the side being drawn, and how the head and jaw bend what is drawn. ---- */

static int16_t words[3072]; /* off the stack (docs/drawing.md, speed 8): one path at a time */
static jim_path path;
static int mirror, warp; /* warp: 0 none, 1 the head (above the mouth, leaning back), 2 the jaw (below it, dropping) */
static int step, lift, jaw, br; /* the head's lean (0..3 steps) and its lift, the jaw's drop, the breath (JIM_SUB) */
static int lx, ly;              /* the pen, mapped */

static int sin_of(uint32_t turn)
{
    return jim_sine_table[turn >> JIM_SINE_INDEX_SHIFT];
}

static int cos_of(uint32_t turn)
{
    return sin_of(turn + 0x40000000u);
}

static void map(int *x, int *y)
{
    if (warp == 1 && *y < YM) { /* the face above the mouth lifts in the middle and foreshortens */
        int f = ((YM - *y) * 4096) / P(16);
        f = f > 4096 ? 4096 : f;
        *y = YM - ((YM - *y) * (100 - 3 * step)) / 100 - ((lift * f) >> 12);
    } else if (warp == 2 && *y > YM) { /* the jaw drops in the middle, hinged at the corners */
        const int dx = (*x - P(160)) >> 4;            /* px */
        int h = 4096 - dx * dx;                       /* 1 - (dx / 64)^2, Q12 */
        int g = ((*y - YM) * 4096) / P(6);
        h = h < 0 ? 0 : h;
        g = g > 4096 ? 4096 : g;
        *y += (((jaw * 9 / 10) * h >> 12) * g) >> 12;
    }
    if (mirror) {
        *x = P(320) - *x;
    }
}

static void begin(void)
{
    jim_path_begin(&path, words, (int)(sizeof words / sizeof words[0]));
}

static void mv(int x, int y)
{
    map(&x, &y);
    jim_move(&path, x, y);
    lx = x;
    ly = y;
}

static void ln(int x, int y)
{
    map(&x, &y);
    jim_line_to(&path, x, y);
    lx = x;
    ly = y;
}

/* A quadratic curve from the pen (the mockup's bez), as a cubic. */
static void quad(int cx, int cy, int x, int y)
{
    map(&cx, &cy);
    map(&x, &y);
    jim_curve_to(&path, lx + (2 * (cx - lx)) / 3, ly + (2 * (cy - ly)) / 3, x + (2 * (cx - x)) / 3, y + (2 * (cy - y)) / 3,
                 x, y);
    lx = x;
    ly = y;
}

static void curve(int x0, int y0, int cx, int cy, int x, int y)
{
    mv(x0, y0);
    quad(cx, cy, x, y);
}

/* An ellipse's arc, angles as 32-bit phases (y down: a half turn to a whole one is the upper half). */
static void ellipse(int cx, int cy, int rx, int ry, uint32_t a0, uint32_t span, int n, int closed)
{
    for (int k = 0; k <= n; k++) {
        const uint32_t a = a0 + (span / (uint32_t)n) * (uint32_t)k;
        const int x = cx + ((rx * cos_of(a)) >> 15), y = cy + ((ry * sin_of(a)) >> 15);
        if (k == 0) {
            mv(x, y);
        } else {
            ln(x, y);
        }
    }
    if (closed) {
        jim_close(&path);
    }
}

static void stroke(const jim_canvas *c, jim_rgb565 colour, int width, int alpha)
{
    jim_style s = JIM_STYLE(colour);
    s.width = width;
    s.alpha = alpha;
    s.join = JIM_JOIN_ROUND;
    s.cap = JIM_CAP_ROUND;
    jim_stroke(c, &path, &s);
}

/* ---- The warts: bumps on curved skin, worked out once (they only move with the head and the breath). ---- */

#define WARTS 48
static int16_t wart[WARTS][5][2]; /* each a half ellipse on its shadow side, 5 points */
static uint8_t wart_group[WARTS], wart_head[WARTS];
static int warts, warts_made;

static uint32_t root(uint32_t v)
{
    uint32_t r = 0, bit = 1u << 30;
    while (bit > v) {
        bit >>= 2;
    }
    while (bit) {
        if (v >= r + bit) {
            v -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
        bit >>= 2;
    }
    return r;
}

static uint32_t seed;
static int random_q15(void)
{
    seed = seed * 1664525u + 1013904223u;
    return (int)(seed >> 17);
}

/* Normalise (x, y) to length 4096. */
static void unit(int *x, int *y)
{
    const int len = (int)root((uint32_t)(*x * *x + *y * *y));
    if (len) {
        *x = (*x * 4096) / len;
        *y = (*y * 4096) / len;
    } else {
        *x = 0;
        *y = 4096;
    }
}

/* A wart at (x, y) on a rounded mass (an ellipsoid seen front on, centre cx, cy, radii rx, ry): foreshortened where the
 * skin turns away, only its shadow side drawn, fading over the fold (the mockup's wart()). */
static void add_wart(int cx, int cy, int rx, int ry, int x, int y, int size, int alpha, int head)
{
    if (warts == WARTS) {
        return;
    }
    const int ux = ((x - cx) * 4096) / rx, uy = ((y - cy) * 4096) / ry;
    const int d2 = (ux * ux + uy * uy) >> 12;
    if (d2 >= 4096) {
        return;
    }
    const int nz = (int)root((uint32_t)(4096 - d2) << 12); /* how much the skin faces us, Q12 */
    int fade = ((nz - 492) * 4096) / 1638;
    fade = fade < 0 ? 0 : fade > 4096 ? 4096 : fade;
    if (!fade) {
        return;
    }
    int gx = (ux * (ry >> 4)) >> 4, gy = (uy * (rx >> 4)) >> 4; /* where the skin turns away */
    unit(&gx, &gy);
    const int tx = -gy, ty = gx;
    const int a = size, b = (size * (nz > 1147 ? nz : 1147)) >> 12; /* long across the slope, short down it */
    const int nn = (nz * nz) >> 12;
    int sx = gx + (((1229 - gx) * nn) >> 12), sy = gy + (((3891 - gy) * nn) >> 12); /* its shadow side */
    unit(&sx, &sy);
    int wg = (((sx * gx + sy * gy) >> 12) * a) >> 4, wt = (((sx * tx + sy * ty) >> 12) * b) >> 4;
    unit(&wg, &wt);
    static const int cs[5][2] = { { 0, -4096 }, { 2896, -2896 }, { 4096, 0 }, { 2896, 2896 }, { 0, 4096 } };
    for (int k = 0; k < 5; k++) {
        const int cg = (wg * cs[k][0] - wt * cs[k][1]) >> 12, ct = (wt * cs[k][0] + wg * cs[k][1]) >> 12;
        wart[warts][k][0] = (int16_t)(x + ((((gx * b) >> 12) * cg) >> 12) + ((((tx * a) >> 12) * ct) >> 12));
        wart[warts][k][1] = (int16_t)(y + ((((gy * b) >> 12) * cg) >> 12) + ((((ty * a) >> 12) * ct) >> 12));
    }
    const int strength = ((alpha * fade) >> 12);
    wart_group[warts] = (uint8_t)(strength < 110 ? 0 : strength < 170 ? 1 : 2);
    wart_head[warts] = (uint8_t)head;
    warts++;
}

static int clear_of_face(int x, int y) /* the head's warts keep off the eyes, glands, eardrums, snout and mouth */
{
    const int px = x >> 4, py = y >> 4;
    for (int side = 0; side < 2; side++) {
        const int ex = side ? 192 : 128, gx = side ? 220 : 100, dx = side ? 211 : 109;
        const int ey = ((py - 60) * 115) / 100;
        if ((px - ex) * (px - ex) + ey * ey <= 19 * 19 || (px - gx) * (px - gx) + (py - 60) * (py - 60) <= 12 * 12 ||
            (px - dx) * (px - dx) + (py - 75) * (py - 75) <= 7 * 7) {
            return 0;
        }
    }
    return !(px > 140 && px < 180 && py > 64 && py < 82) && py < 83 && py > 45;
}

static void scatter(int cx, int cy, int rx, int ry, int count, uint32_t s, int head, int kind)
{
    seed = s;
    for (int k = 0, tries = 0; k < count && tries < count * 20; tries++) {
        const int x = cx + (((random_q15() * 2 - 32768) * rx) >> 15), y = cy + (((random_q15() * 2 - 32768) * ry) >> 15);
        const int keep = kind == 0 ? clear_of_face(x, y) : kind == 1 ? y < P(116) : 1;
        if (!keep) {
            continue;
        }
        const int size = P(1.1) + ((random_q15() * P(1.6)) >> 15), alpha = 141 + ((random_q15() * 102) >> 15);
        add_wart(cx, cy, rx, ry, x, y, size, alpha, head);
        k++;
    }
}

static void make_warts(void)
{
    warts = 0;
    scatter(P(160), P(86), P(76), P(42), 30, 11u, 1, 0); /* the head and back: one dome */
    scatter(P(75), P(104), P(16), P(16), 6, 31u, 1, 1);  /* the thighs, each its own mass */
    scatter(P(245), P(104), P(16), P(16), 6, 32u, 1, 1);
    scatter(P(109), P(110), P(8), P(13), 3, 21u, 0, 2);  /* the forearms */
    scatter(P(211), P(110), P(8), P(13), 3, 22u, 0, 2);
    warts_made = 1;
}

static void draw_warts(const jim_canvas *c, int head)
{
    static const int alphas[3] = { 96, 150, 210 };
    for (int g = 0; g < 3; g++) {
        begin();
        int any = 0;
        warp = head;
        mirror = 0;
        for (int w = 0; w < warts; w++) {
            if (wart_group[w] != g || wart_head[w] != head) {
                continue;
            }
            mv(wart[w][0][0], wart[w][0][1] + br);
            for (int k = 1; k < 5; k++) {
                ln(wart[w][k][0], wart[w][k][1] + br);
            }
            any = 1;
        }
        if (any) {
            stroke(c, TAN, FINE, alphas[g]);
        }
    }
}

/* ---- The toad. ---- */

/* The vowels' mouths, u o a e i: width and opening, Q12. */
static const int mouths[5][2] = { { 2048, 2253 }, { 2662, 2867 }, { 3891, 4096 }, { 4301, 1843 }, { 4588, 614 } };

static void eye(int ex, int ey)
{
    ellipse(ex, ey, P(13), P(10.5), 0x75C28F5Cu, 0x947AE147u, 14, 0); /* 0.92 pi .. 2.08 pi: the bulge over it */
}

void toad_draw_picture(const toad_picture *p, const struct jim_canvas *canvas)
{
    if (canvas->y0 >= ART_ROWS) {
        return;
    }
    jim_canvas art = *canvas;
    if (art.y0 + art.height > ART_ROWS) {
        art.height = ART_ROWS - art.y0;
    }
    const jim_canvas *c = &art;
    if (!warts_made) {
        make_warts();
    }
    /* what is heard: the mouth's shape from the vowel sung, its opening from the level too */
    const int v = p->vowel > 4 * 65536 ? 4 * 65536 : p->vowel < 0 ? 0 : p->vowel;
    const int i0 = v >> 16 >= 4 ? 3 : v >> 16, t = (v - (i0 << 16)) >> 4; /* Q12 */
    const int mw = mouths[i0][0] + (((mouths[i0 + 1][0] - mouths[i0][0]) * t) >> 12);
    const int open = mouths[i0][1] + (((mouths[i0 + 1][1] - mouths[i0][1]) * t) >> 12);
    const int mo = (open * (1024 + ((3072 * p->loud) >> 8))) >> 12; /* Q12: a quarter open when silent */
    const int hw = (P(60) * mw) >> 12;
    step = mo < 1229 ? 0 : mo < 2253 ? 1 : mo < 3277 ? 2 : 3; /* the head leans back in steps, not smoothly */
    lift = step * P(2.2);
    jaw = (P(15) * mo) >> 12;
    br = (((P(0.5) * sin_of(p->clock * 21700u)) >> 15) * p->loud) >> 8; /* breathing, 1.4 rad a second, with the voice */

    /* the hind legs, folded at the sides */
    begin();
    warp = 0;
    for (mirror = 0; mirror < 2; mirror++) {
        curve(P(92), P(86), P(66), P(88), P(60), P(106));
        quad(P(58), P(118), P(76), P(120));
    }
    stroke(c, TAN, LINE, 256);
    begin();
    for (mirror = 0; mirror < 2; mirror++) {
        curve(P(76), P(120), P(92), P(121), P(100), P(116));
        curve(P(70), P(96), P(64), P(104), P(68), P(112));
        curve(P(78), P(94), P(72), P(102), P(74), P(110));
    }
    stroke(c, TAN, FINE, 180);

    /* the head and body, leaning back with the head */
    warp = 1;
    begin();
    for (mirror = 0; mirror < 2; mirror++) {
        curve(P(160), P(44) + br, P(126), P(44) + br, P(104), P(56)); /* the back's hump */
        quad(P(82), P(70), P(86), P(86));
        curve(P(108), P(66), P(98), P(74), P(100), P(88));            /* the cheek's fold */
        eye(P(128), P(60) + br * 2 / 5);
        curve(P(128 - 15), P(60 - 6), P(128 - 2), P(60 - 17), P(128 + 14), P(60 - 9)); /* the ridge */
        ellipse(P(128.5), P(60.8) + br * 2 / 5, P(4.6), P(1.8), 0, 0xFFFFFFFFu, 12, 1);  /* the pupil, level */
    }
    stroke(c, TAN, LINE, 256);
    begin();
    for (mirror = 0; mirror < 2; mirror++) {
        curve(P(112), P(50), P(96), P(52), P(90), P(64)); /* the gland behind the eye */
        quad(P(96), P(70), P(106), P(60));
        ellipse(P(109), P(75), P(2.8), P(4.4), 0, 0xFFFFFFFFu, 10, 1); /* the eardrum, inside the fold */
        curve(P(128 - 13.5), P(61) + br * 2 / 5, P(128), P(72) + br * 2 / 5, P(128 + 13.5), P(61) + br * 2 / 5); /* lid */
        ellipse(P(128.5), P(60.5) + br * 2 / 5, P(7), P(6.6), 0, 0xFFFFFFFFu, 16, 1); /* the iris */
        curve(P(142), P(52) + br, P(152), P(48) + br, P(160), P(48) + br); /* the crown */
        curve(P(140), P(70), P(150), P(74), P(156), P(75));             /* the snout */
    }
    stroke(c, TAN, FINE, 220);
    begin();
    for (mirror = 0; mirror < 2; mirror++) {
        mv(P(125.4), P(57.6)); /* the glint, and the nostril: dots */
        ln(P(125.6), P(57.4));
        mv(P(154.3), P(76.5));
        ln(P(154.7), P(76.5));
        for (int k = 0; k < 5; k++) { /* folds of skin over the eye */
            const int up = (P(3) * sin_of((uint32_t)k * 0x20000000u)) >> 15;
            mv(P(128 - 9) + k * P(4.5), P(60 - 7.5) - up);
            ln(P(128 - 8.6) + k * P(4.5), P(60 - 9.5) - up);
        }
    }
    stroke(c, TAN, FINE, 160);
    draw_warts(c, 1);

    /* the throat (orange): swelling with the size and the voice, dropping with the jaw */
    warp = 2;
    mirror = 0;
    const int swell = ((1024 + ((3072 * p->size) >> 15)) * (3482 + ((1229 * p->loud) >> 8))) >> 12; /* Q12 */
    begin();
    curve(P(112), P(98), P(160), P(104) + ((P(22) * swell) >> 12), P(208), P(98));
    ln(P(208), P(94));
    ln(P(112), P(94));
    jim_close(&path);
    jim_fill_path_solid(c, &path, JIM_BLACK);
    begin();
    curve(P(112), P(98), P(160), P(104) + ((P(22) * swell) >> 12), P(208), P(98));
    stroke(c, ORANGE, LINE, 256);
    begin();
    curve(P(126), P(100), P(160), P(103) + ((P(14) * swell) >> 12), P(194), P(100));
    curve(P(138), P(101), P(160), P(102) + ((P(7) * swell) >> 12), P(182), P(101));
    stroke(c, ORANGE, FINE, 110);

    /* the front legs, in front of the throat */
    warp = 0;
    begin();
    for (mirror = 0; mirror < 2; mirror++) {
        curve(P(108), P(96), P(96), P(104), P(100), P(114));
        quad(P(104), P(120), P(112), P(124));
    }
    stroke(c, TAN, LINE, 256);
    begin();
    for (mirror = 0; mirror < 2; mirror++) {
        curve(P(118), P(100), P(110), P(110), P(118), P(122));
    }
    stroke(c, TAN, FINE, 256);
    draw_warts(c, 0);

    /* the mouth (blue): its middle rises as the head leans back; open, the jaw drops and the tongue rises */
    mirror = 0;
    const int up_mid = YM + P(9) - 2 * lift;
    if (mo > 410) {
        const int low_mid = YM + P(9) + 2 * jaw, lhw = (hw * 92) / 100;
        begin();
        mv(P(160) - hw, YM);
        quad(P(160), up_mid, P(160) + hw, YM);
        ln(P(160) + lhw, YM + P(1));
        quad(P(160), low_mid, P(160) - lhw, YM + P(1));
        jim_close(&path);
        jim_fill_path_solid(c, &path, JIM_BLACK);
        if (mo > 1434) { /* the tongue, inside */
            const int low = YM + P(4.5) + jaw, tw = (hw * 45) / 100, th = ((mo - 1229) * P(20)) >> 12;
            const int h = th + P(1) < (low - up_mid) * 3 / 4 ? th + P(1) : (low - up_mid) * 3 / 4; /* stays inside */
            begin();
            ellipse(P(160), low + P(1), tw, h, 0x80000000u, 0x80000000u, 12, 0);
            jim_close(&path);
            jim_fill_path_solid(c, &path, TONGUE);
            stroke(c, BLUE, FINE, 220);
        }
        begin();
        curve(P(160) - lhw, YM + P(1), P(160), low_mid, P(160) + lhw, YM + P(1));
        stroke(c, BLUE, FINE + 2, 256);
    }
    begin();
    curve(P(160) - hw, YM, P(160), up_mid, P(160) + hw, YM);
    mv(P(160) - hw, YM); /* the corners turn up */
    ln(P(160) - hw - P(3), YM - P(2));
    mv(P(160) + hw, YM);
    ln(P(160) + hw + P(3), YM - P(2));
    stroke(c, BLUE, THICK, 256);

    /* the shallow water (green): the legs go under; the surface always shows, its ripples fade in with the murk */
    jim_fill(c, 0, 121, 320, ART_ROWS, JIM_BLACK);
    const uint32_t now = p->clock * 23251u; /* 1.5 rad a second */
    const int murk = 26 + ((230 * p->murk) >> 15); /* 0.1 .. 1 */
    begin();
    for (int x = 0; x <= 320; x += 8) {
        const int y = P(120) + ((P(0.7) * sin_of((uint32_t)x * 82029590u + now)) >> 15);
        if (x == 0) {
            mv(P(x), y);
        } else {
            ln(P(x), y);
        }
    }
    stroke(c, GREEN, LINE, 115 + ((141 * p->murk) >> 15));
    for (int k = 1; k <= 3; k++) {
        begin();
        for (int x = 4 + k * 10; x <= 316 - k * 10; x += 8) {
            const int y = P(120 + 4 * k) + ((P(0.6) * sin_of((uint32_t)x * 136715984u + now * 4 / 3 + (uint32_t)k * 683565275u)) >> 15);
            if (x == 4 + k * 10) {
                mv(P(x), y);
            } else {
                ln(P(x), y);
            }
        }
        stroke(c, GREEN, FINE, (murk * (100 - 22 * k)) / 100);
    }
    begin();
    const int wobble = (P(1.2) * sin_of(now * 4 / 3)) >> 15;
    static const int legs[4] = { 70, 112, 208, 250 };
    for (int l = 0; l < 4; l++) { /* rings where the legs go in */
        for (int k = 1; k <= 2; k++) {
            ellipse(P(legs[l]), P(121), P(8 + 5 * k) + wobble, P(1.6) + k * JIM_SUB, 0, 0xFFFFFFFFu, 16, 1);
        }
    }
    stroke(c, GREEN, FINE, (murk * 6) / 10);

    /* the flies (white): tiny dots and their trails, more of them with the buzz, faster as it gets louder */
    const int flies = (p->buzz * 18 + 16384) >> 15;
    if (flies) {
        const uint32_t f = p->flies >> 8; /* frames, of the flies' clock */
        for (int pass = 0; pass < 2; pass++) { /* their faint trails, then the flies: dots */
            begin();
            seed = 31u;
            for (int k = 0; k < flies; k++) {
                const int cx = P(20) + ((random_q15() * P(280)) >> 15), cy = P(10) + ((random_q15() * P(30)) >> 15);
                const int ax = P(8) + ((random_q15() * P(24)) >> 15), ay = P(3) + ((random_q15() * P(8)) >> 15);
                const uint32_t rate = 12400u + (uint32_t)((random_q15() * 24800) >> 15), ph = (uint32_t)random_q15() << 17;
                int x[2], y[2];
                for (int back = 0; back < 2; back++) { /* now, and 60 ms ago */
                    const uint32_t a = (f - (uint32_t)back * 2646u) * rate + ph;
                    x[back] = cx + ((ax * sin_of(a)) >> 15);
                    y[back] = cy + ((ay * sin_of(a * 23u / 10u + ph * 2u)) >> 15);
                }
                if (pass == 0) {
                    mv(x[1], y[1]);
                    ln(x[0], y[0]);
                } else {
                    mv(x[0] - P(0.3), y[0]);
                    ln(x[0] + P(0.3), y[0]);
                }
            }
            if (pass == 0) {
                stroke(c, WHITE, FINE, 90);
            } else {
                stroke(c, WHITE, P(1.8), 256); /* round caps: a dot */
            }
        }
    }
}
