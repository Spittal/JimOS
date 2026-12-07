/*
 * Collage's screen: Polaroid portraits, straight on, the group always centred (the owner's chosen mockup,
 * tools/mockups/engines.html; docs/drawing.md). Each photo is an oscillator, a person drawn in a few white lines. Each
 * part in its encoder's colour:
 *   blue    count: the photos' frames (the last fades in as the knob rises)
 *   green   spread: piled up (unison) or hung far apart, green yarn from pin to pin
 *   white   moves (the wave): how the people move: nod, sway, headbang, spin
 *   orange  energy: how hard they move; orange motion marks
 * They move only while it sounds (collage.c: the level heard, smoothed; the beat kept there, so turning the energy
 * never makes them jump). Coordinates are the mockup's pixels times JIM_SUB.
 */
#include "screen.h"

#include "jim/dsp/osc_sine.h"
#include "jim/gfx.h"
#include "jim/path.h"

#define P(v) ((int)((v) * JIM_SUB)) /* the mockup's pixels; a decimal only in a literal (folded at compile time) */
#define ART_ROWS 136

#define BLUE JIM_RGB(0x5b, 0x8d, 0xff)
#define GREEN JIM_RGB(0x1f, 0xe3, 0x9a)
#define WHITE JIM_RGB(0xee, 0xee, 0xee)
#define ORANGE JIM_RGB(0xff, 0xa6, 0x00)

#define FINE 18
#define LINE 22

#define TURN_PER_RAD 683565276u /* 2^32 / 2 pi */

static int16_t words[2048]; /* off the stack: one path at a time */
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
    s.alpha = alpha;
    s.join = JIM_JOIN_ROUND;
    s.cap = JIM_CAP_ROUND;
    jim_stroke(c, &path, &s);
}

/* ---- Where a point goes: in the person (tilted, bobbing), in the photo (turned, scaled 1.25), on the screen. ---- */

typedef struct photo {
    int x, y;       /* its middle, JIM_SUB */
    uint32_t turn;  /* how it hangs, a phase */
} photo;

static const photo *at_photo;
static int face, tilt_cos, tilt_sin, bob; /* face: in the person (tilt, bob, the face's own scale) */
static int pen_x, pen_y;

static void place(int x, int y, int *sx, int *sy)
{
    if (face) { /* the person: (x, y + bob) tilted, then scaled 0.95, up a pixel */
        const int fx = (x * tilt_cos - (y + bob) * tilt_sin) >> 15, fy = (x * tilt_sin + (y + bob) * tilt_cos) >> 15;
        x = (fx * 95) / 100;
        y = (fy * 95) / 100 - P(1);
    }
    const int c = cos_of(at_photo->turn), s = sin_of(at_photo->turn);
    *sx = at_photo->x + ((((x * c - y * s) >> 15) * 5) >> 2);
    *sy = at_photo->y + ((((x * s + y * c) >> 15) * 5) >> 2);
}

static void mv(int x, int y)
{
    place(x, y, &pen_x, &pen_y);
    jim_move(&path, pen_x, pen_y);
}

static void ln(int x, int y)
{
    place(x, y, &pen_x, &pen_y);
    jim_line_to(&path, pen_x, pen_y);
}

static void quad(int cx, int cy, int x, int y) /* a quadratic curve from the pen, as a cubic */
{
    int qx, qy, ex, ey;
    place(cx, cy, &qx, &qy);
    place(x, y, &ex, &ey);
    jim_curve_to(&path, pen_x + (2 * (qx - pen_x)) / 3, pen_y + (2 * (qy - pen_y)) / 3, ex + (2 * (qx - ex)) / 3,
                 ey + (2 * (qy - ey)) / 3, ex, ey);
    pen_x = ex;
    pen_y = ey;
}

static void ellipse(int cx, int cy, int rx, int ry, uint32_t a0, uint32_t span, int n)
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
}

/* ---- A person: shoulders, head, eyes, mouth, hair (the mockup's face()). ---- */

enum { BEANIE, BUN, AFRO, CAP, BOB, BALD, MULLET, BUCKET };

static void person(int kind, int open, int shut)
{
    mv(P(-8), P(13)); /* the shoulders */
    quad(P(-6), P(8.5), 0, P(8.5));
    quad(P(6), P(8.5), P(8), P(13));
    ellipse(0, 0, P(5), P(6.2), 0, 0xFFFFFFFFu, 16);
    if (shut) {
        mv(P(-3), P(-0.5));
        ln(P(-1.2), P(-0.5));
        mv(P(1.2), P(-0.5));
        ln(P(3), P(-0.5));
    } else { /* the eyes: dots */
        mv(P(-2.2), P(-0.5));
        ln(P(-1.8), P(-0.5));
        mv(P(1.8), P(-0.5));
        ln(P(2.2), P(-0.5));
    }
    if (open > 819) { /* the mouth, open as it sings */
        ellipse(0, P(3.4), P(1.2), P(0.3) + ((P(1.2) * open) >> 12), 0, 0xFFFFFFFFu, 8);
    } else {
        mv(P(-1.5), P(3.4));
        ln(P(1.5), P(3.4));
    }
    switch (kind) {
    case BEANIE:
        mv(P(-5.4), P(-3));
        quad(0, P(-13), P(5.4), P(-3));
        ln(P(-5.4), P(-3));
        ellipse(0, P(-9.6), P(1.2), P(1.2), 0, 0xFFFFFFFFu, 8);
        break;
    case BUN:
        ellipse(0, P(-9.5), P(2.4), P(2), 0, 0xFFFFFFFFu, 10);
        mv(P(-5), P(-1));
        quad(P(-4), P(-7.5), P(5), P(-1));
        break;
    case AFRO: ellipse(0, P(-3), P(8.6), P(7.8), 0x63D70A3Du, 0xB851EB85u, 18); break; /* 0.78 pi .. 2.22 pi */
    case CAP:
        mv(P(-5.2), P(-2.5));
        quad(0, P(-10), P(5.2), P(-2.5));
        mv(P(-5.2), P(-2.5));
        ln(P(8.5), P(-2.5));
        break;
    case BOB:
        mv(P(-6), P(4.5));
        quad(P(-7), P(-9), 0, P(-8.2));
        quad(P(7), P(-9), P(6), P(4.5));
        break;
    case BALD: /* a beard */
        mv(P(-4.6), P(2));
        quad(0, P(12), P(4.6), P(2));
        break;
    case MULLET:
        mv(P(-5.2), P(-1.5));
        quad(P(-1), P(-9), P(5.2), P(-1.5));
        mv(P(-5), P(1));
        ln(P(-6), P(7.5));
        mv(P(5), P(1));
        ln(P(6), P(7.5));
        break;
    default: /* a bucket hat */
        mv(P(-8), P(-3.2));
        ln(P(8), P(-3.2));
        mv(P(-5), P(-3.2));
        ln(P(-4), P(-8));
        ln(P(4), P(-8));
        ln(P(5), P(-3.2));
        break;
    }
}

/* ---- The collage. ---- */

static const int spots[8][2] = { { 44, 40 }, { 118, 82 }, { 92, 30 }, { 190, 92 },
                                 { 168, 34 }, { 250, 54 }, { 286, 100 }, { 292, 28 } };
/* Each photo's own jitter (the mockup's rng(21)), -0.5 .. 0.5 in 1/256: piled, its x and y; its hang. */
static const int8_t jitter[8][3] = { { 31, -77, 52 }, { -102, 18, -36 }, { 66, 95, -118 }, { -23, -51, 88 },
                                     { 114, 40, -9 }, { -70, -110, 71 }, { 9, 77, -96 }, { -45, -14, 120 } };

static photo photos[8]; /* off the stack */

void collage_draw_picture(const collage_picture *p, const struct jim_canvas *canvas)
{
    if (canvas->y0 >= ART_ROWS) {
        return;
    }
    jim_canvas art = *canvas;
    if (art.y0 + art.height > ART_ROWS) {
        art.height = ART_ROWS - art.y0;
    }
    const jim_canvas *c = &art;
    const int32_t at = p->count * 7;
    const int whole = 1 + (at >> 15), last = at & 0x7FFF;
    const int n = whole >= 8 ? 8 : whole + (last > 0);
    /* where each hangs: piled in the middle, or at its spot, as far as the spread says; then the group centred */
    int x0 = 1 << 30, x1 = -(1 << 30), y0 = 1 << 30, y1 = -(1 << 30);
    for (int k = 0; k < n; k++) {
        const int px = P(160) + jitter[k][0] * 22 * JIM_SUB / 256, py = P(64) + jitter[k][1] * 12 * JIM_SUB / 256;
        const int sx = P(spots[k][0]), sy = P(spots[k][1] + 4);
        photos[k].x = px + (((sx - px) * p->spread) >> 15);
        photos[k].y = py + (((sy - py) * p->spread) >> 15);
        const int hang = 31 + ((p->spread * 59) >> 15); /* 0.12 .. 0.35 rad, Q8 */
        photos[k].turn = (uint32_t)((jitter[k][2] * hang) >> 8) * (TURN_PER_RAD >> 8);
        x0 = photos[k].x < x0 ? photos[k].x : x0;
        x1 = photos[k].x > x1 ? photos[k].x : x1;
        y0 = photos[k].y < y0 ? photos[k].y : y0;
        y1 = photos[k].y > y1 ? photos[k].y : y1;
    }
    const int ox = P(160) - (x0 + x1) / 2, oy = P(70) - (y0 + y1) / 2;
    for (int k = 0; k < n; k++) {
        photos[k].x += ox;
        photos[k].y += oy;
    }
    const int fade_last = whole < 8 && last ? (last >> 7) : 256; /* the last photo's alpha, 0..256 */

    /* the yarn (green), pin to pin, sagging more as they hang apart; the pins */
    if (n > 1) {
        begin();
        for (int k = 1; k < n; k++) {
            const photo *a = &photos[k - 1], *b = &photos[k];
            const int ax = a->x, ay = a->y - P(25), bx = b->x, by = b->y - P(25);
            const int mx = (ax + bx) / 2, my = (ay > by ? ay : by) + P(6) + ((P(10) * p->spread) >> 15);
            jim_move(&path, ax, ay);
            jim_curve_to(&path, ax + (2 * (mx - ax)) / 3, ay + (2 * (my - ay)) / 3, bx + (2 * (mx - bx)) / 3,
                         by + (2 * (my - by)) / 3, bx, by);
        }
        stroke(c, GREEN, FINE, 230);
    }
    begin();
    for (int k = 0; k < n; k++) {
        jim_move(&path, photos[k].x - 6, photos[k].y - P(25));
        jim_line_to(&path, photos[k].x + 6, photos[k].y - P(25));
    }
    stroke(c, GREEN, 40, 256); /* round caps: dots, 2.5 px */

    /* each photo: its frame (blue), its person (white), its motion marks (orange) */
    const int dance = p->loud; /* 0..256: they move only while it sounds */
    const int style = (p->moves * 3 + 16384) >> 15; /* nod, sway, headbang, spin */
    const int energy = 64 + ((p->energy * 256) >> 15); /* 0.25 + energy, Q8 */
    for (int k = 0; k < n; k++) {
        const int alpha = k == n - 1 ? fade_last : 256;
        photo ph = photos[k];
        const uint32_t beat = p->beat + (uint32_t)k * 189041152u; /* each a little out of step (1.1 rad) */
        /* a wobble on its hang: 0.07 rad at full energy */
        ph.turn += (uint32_t)((((sin_of(beat * 4u / 3u) * ((p->energy * 18) >> 15)) >> 15) * dance) >> 8) *
                   (TURN_PER_RAD >> 8);
        at_photo = &ph;
        face = 0;
        jim_path_begin(&path, words, (int)(sizeof words / sizeof words[0]));
        mv(P(-15), P(-19)); /* the frame, the deep border at the bottom */
        ln(P(15), P(-19));
        ln(P(15), P(22));
        ln(P(-15), P(22));
        jim_close(&path);
        if (alpha >= 256) {
            jim_fill_path_solid(c, &path, JIM_BLACK);
        } else if (alpha > 0) { /* fading in: its backing too, or it would blot out the photos under it */
            jim_fill_path(c, &path, JIM_BLACK, alpha);
        }
        stroke(c, BLUE, LINE, alpha);
        begin();
        mv(P(-12), P(-16)); /* the picture's edge */
        ln(P(12), P(-16));
        ln(P(12), P(12));
        ln(P(-12), P(12));
        jim_close(&path);
        stroke(c, BLUE, FINE, (alpha * 140) >> 8);
        /* the person, moving in the style, as hard as the energy, while it sounds */
        const int e = (energy * dance) >> 8; /* Q8 */
        const int sb = sin_of(beat), cb = cos_of(beat);
        int tilt = 0, shut = 0;
        bob = 0;
        if (style == 0) {
            bob = (((P(1.2) * sb) >> 15) * e) >> 8;
        } else if (style == 1) {
            tilt = (((sb * 225) >> 15) * e) >> 8; /* 0.22 rad, Q10 */
        } else if (style == 2) {
            bob = (((P(2.6) * (sb < 0 ? -sb : sb)) >> 15) * e) >> 8;
            tilt = (123 * e) >> 8;
            shut = 1;
        } else {
            tilt = (((sin_of(beat * 17u / 10u) * 410) >> 15) * e) >> 8;
            bob = (((P(1) * cb) >> 15) * e) >> 8;
            shut = !(k & 1);
        }
        const uint32_t tt = (uint32_t)tilt * (TURN_PER_RAD >> 10);
        tilt_cos = cos_of(tt);
        tilt_sin = sin_of(tt);
        face = 1;
        const int s2 = sin_of(beat * 2u);
        const int open = (dance * (2048 + ((2048 * (s2 < 0 ? -s2 : s2)) >> 15))) >> 8; /* Q12 */
        begin();
        person(k, open, shut);
        stroke(c, WHITE, FINE, alpha);
        face = 0;
        if (p->energy > 1638 && dance > 8) { /* motion marks (orange) beside the person */
            begin();
            const int marks = 1 + ((p->energy * 4 + 16384) >> 15);
            for (int m = 0; m < marks; m++) {
                const int side = (m & 1) ? 1 : -1, yy = P(-7) + m * P(3);
                mv(side * P(7), yy);
                ln(side * (P(8.5) + ((P(2) * p->energy) >> 15)), yy - P(1.5));
            }
            stroke(c, ORANGE, FINE, (alpha * dance) >> 8);
        }
    }
}
