/*
 * Bricks' screen: a hand building towers of toy bricks on a plate, seen from above at an angle (isometric, after the
 * stack page's field of towers; docs/drawing.md). Each operator is a brick in an encoder's colour, 1 blue, 2 green,
 * 3 white, 4 orange; a brick resting on another modulates it, bricks standing on the plate are heard. The hand holds
 * the top brick, 4, the one that feeds back.
 *   blue    algorithm: how the bricks are put together (the plate under them is blue)
 *   green   depth: the modulators' bricks stand taller
 *   white   ratio: a modulator's studs, one a harmonic (a small stud: 0.5)
 *   orange  feedback: a loop round the top brick
 *   shift   blue detune pushes the bricks out of line; white mod sustain sets the modulators' height at rest; orange
 *           top ratio, the top brick's studs (a small stud: a ratio between harmonics); green mod decay, in words
 * Motion follows the sound: each brick's height is its level (the carriers' with their envelope, the modulators' with
 * the depth and theirs) and its faces light as it sounds; the hand presses the top brick home as the sound gets
 * louder, lifting it again when it stops.
 *
 * Each brick is a box: three faces filled opaque in faded tints of its colour (the top the brightest, the depth of
 * drawing.md 4; the stack's towers are glass, but here bricks stand in front of bricks), its outline and front edges
 * in one stroke, its studs (small round pegs) on its top. A brick resting on another stands a little above it, so the
 * studs between them show. Drawn back to front: the plate, then 1 to 4 (every stacking lists them in that order).
 *
 * Coordinates in JIM_SUB units (1/16 pixel). World x runs down to the right, y down to the left, z up:
 * screen x = x - y, screen y = (x + y) / 2 - z.
 */
#include "screen.h"

#include "jim/gfx.h"
#include "jim/path.h"

#define PX(v) ((v) * JIM_SUB)
#define ART_ROWS BRICKS_ART_ROWS

#define BLUE JIM_RGB(0x5b, 0x8d, 0xff)
#define GREEN JIM_RGB(0x1f, 0xe3, 0x9a)
#define WHITE JIM_RGB(0xee, 0xee, 0xee)
#define ORANGE JIM_RGB(0xff, 0xa6, 0x00)
#define SKIN JIM_RGB(0xe8, 0xd6, 0xa8) /* the hand: no encoder's, a warm tan */

#define FINE 18 /* 1.1 px */
#define LINE 22 /* 1.4 px: a brick's outline, as the stack's towers */

#define CENTRE_X PX(128)  /* the build's middle; the hand reaches in from the right */
#define BOTTOM PX(133)    /* the plate's lowest corner */
#define FOOT PX(24)       /* a column's footprint, square: its top 48 px across */
#define GAP PX(8)         /* between columns */
#define MARGIN PX(6)      /* the plate past the bricks */
#define PLATE_H PX(4)
#define PLATE_PITCH PX(5) /* the plate's grid */
#define RAISE PX(5)       /* a brick above the one it rests on: its studs show between */
#define STUD_H PX(3)
#define CARRIER_MIN PX(12) /* a heard brick, silent; up to 8 px more with its level */
#define CARRIER_MORE PX(8)
#define MOD_MIN PX(8)      /* a modulator's brick at no depth; up to 10 px more */
#define MOD_MORE PX(10)
#define LIFT PX(6)         /* the top brick held above its place, silent */

static const jim_rgb565 colours[BRICKS_OPS] = { BLUE, GREEN, WHITE, ORANGE };

/* Where each brick goes: its column and how many it spans; a brick rests on the highest brick already placed under
 * any of its columns, else on the plate. In each stacking a brick comes after every brick behind or under it, so
 * this is also the order they are drawn in. */
typedef struct place {
    uint8_t col, span;
} place;

static const place layouts[BRICKS_ALGORITHMS][BRICKS_OPS] = {
    [BRICKS_STACK] = { { 0, 1 }, { 0, 1 }, { 0, 1 }, { 0, 1 } },
    [BRICKS_BRANCH] = { { 0, 2 }, { 0, 1 }, { 1, 1 }, { 1, 1 } },
    [BRICKS_THREE] = { { 0, 3 }, { 0, 1 }, { 1, 1 }, { 2, 1 } },
    [BRICKS_PAIRS] = { { 0, 1 }, { 0, 1 }, { 1, 1 }, { 1, 1 } },
    [BRICKS_FAN] = { { 0, 1 }, { 1, 1 }, { 2, 1 }, { 0, 3 } },
    [BRICKS_PARALLEL] = { { 0, 1 }, { 1, 1 }, { 2, 1 }, { 3, 1 } },
};
static const uint8_t columns[BRICKS_ALGORITHMS] = { 1, 2, 3, 2, 3, 4 };

/* Detune pushes 2 back, 3 forward, 4 back by half (the operators' own spread, bricks.c), up to 6 px. */
static const int8_t spread[BRICKS_OPS] = { 0, -2, 2, -1 };

typedef struct brick {
    int x, y, z, lx, ly, h; /* the box: its back corner on the floor, its length along x and y, its height */
} brick;

typedef struct pt {
    int x, y;
} pt;

static int16_t words[1536]; /* off the stack (drawing.md, speed 8): one path at a time */
static jim_path path;
static int ox, oy; /* the screen point of the world's origin */

static void begin(void)
{
    jim_path_begin(&path, words, (int)(sizeof words / sizeof words[0]));
}

static pt iso(int x, int y, int z)
{
    return (pt){ ox + x - y, oy + ((x + y) >> 1) - z };
}

static void move(pt p)
{
    jim_move(&path, p.x, p.y);
}

static void line(pt p)
{
    jim_line_to(&path, p.x, p.y);
}

static void stroke(const jim_canvas *c, int width, jim_rgb565 colour, int alpha)
{
    jim_style style = JIM_STYLE(colour);
    style.width = width;
    style.alpha = alpha;
    style.join = JIM_JOIN_ROUND;
    style.cap = JIM_CAP_ROUND;
    jim_stroke(c, &path, &style);
}

static jim_rgb565 dimmed(jim_rgb565 colour, int alpha)
{
    jim_rgb565 c = JIM_BLACK;
    jim_blend(&c, colour, alpha);
    return c;
}

/* A quadrilateral, filled opaque (its edges under the outline: drawing.md, speed 5). */
static void face(const jim_canvas *c, pt a, pt b, pt d, pt e, jim_rgb565 tint)
{
    begin();
    move(a);
    line(b);
    line(d);
    line(e);
    jim_close(&path);
    jim_fill_path_solid(c, &path, tint);
}

/* A box: its top and two front faces filled, the top brightest, then its outline and front edges in one stroke. */
static void draw_box(const jim_canvas *c, const brick *b, jim_rgb565 colour, int glow, int width, int alpha)
{
    const int x1 = b->x + b->lx, y1 = b->y + b->ly, top = b->z + b->h;
    const pt t0 = iso(b->x, b->y, top), t1 = iso(x1, b->y, top), t2 = iso(x1, y1, top), t3 = iso(b->x, y1, top);
    const pt b1 = iso(x1, b->y, b->z), b2 = iso(x1, y1, b->z), b3 = iso(b->x, y1, b->z);
    face(c, t3, t2, b2, b3, dimmed(colour, glow * 5 / 8)); /* the left face, lit from the left */
    face(c, t2, t1, b1, b2, dimmed(colour, glow * 3 / 8)); /* the right, in shade */
    face(c, t0, t1, t2, t3, dimmed(colour, glow));
    begin();
    move(t0); /* the silhouette */
    line(t1);
    line(b1);
    line(b2);
    line(b3);
    line(t3);
    jim_close(&path);
    move(t3); /* the top's front edges and the front corner */
    line(t2);
    line(t1);
    move(t2);
    line(b2);
    stroke(c, width, colour, alpha);
}

/* The studs on a brick's top: `n` whole ones and, if `half`, a last one half the size, in a grid across it. Each a
 * short round peg (an octagon: round at this size). They never overlap, so one fill takes all their silhouettes and
 * one stroke their outlines with the front edges of their tops added. */
typedef struct stud_grid {
    const brick *b;
    int n, per_row, px, py, r;
} stud_grid;

/* Stud k's top ring and bottom ring, from 0 degrees (+x) round by 45: 3 is its leftmost point, 7 its rightmost. */
static void stud_rings(const stud_grid *g, int k, pt *ring, pt *low)
{
    static const int8_t dx[8] = { 2, 1, 0, -1, -2, -1, 0, 1 }, dy[8] = { 0, 1, 2, 1, 0, -1, -2, -1 };
    const brick *b = g->b;
    const int cx = b->x + g->px * (k % g->per_row) + (g->px >> 1), cy = b->y + g->py * (k / g->per_row) + (g->py >> 1);
    const int r = k == g->n ? g->r >> 1 : g->r, d = (r * 181) >> 8; /* cos 45 degrees, Q8 */
    const int top = b->z + b->h, h = k == g->n ? STUD_H >> 1 : STUD_H;
    for (int q = 0; q < 8; q++) {
        const int ux = dx[q] == 2 ? r : dx[q] == -2 ? -r : dx[q] * d;
        const int uy = dy[q] == 2 ? r : dy[q] == -2 ? -r : dy[q] * d;
        ring[q] = iso(cx + ux, cy + uy, top + h);
        low[q] = iso(cx + ux, cy + uy, top);
    }
}

/* Whether the brick `c` hides the point: the line from it toward the eye, along (1, 1, 1), passes through the box. */
static int hides(const brick *c, int x, int y, int z)
{
    int lo = c->x - x, hi = c->x + c->lx - x;
    lo = c->y - y > lo ? c->y - y : lo;
    lo = c->z - z > lo ? c->z - z : lo;
    hi = c->y + c->ly - y < hi ? c->y + c->ly - y : hi;
    hi = c->z + c->h - z < hi ? c->z + c->h - z : hi;
    return lo <= hi && hi > 0;
}

/* Whether a brick drawn after it, `above[0..count-1]`, hides the whole stud: every corner of the box round it (what
 * a box hides is convex). Under a brick only the studs by its front edges show (drawing.md, speed 6). */
static int stud_hidden(const stud_grid *g, int k, const brick *above, int count)
{
    const brick *b = g->b;
    const int cx = b->x + g->px * (k % g->per_row) + (g->px >> 1), cy = b->y + g->py * (k / g->per_row) + (g->py >> 1);
    const int r = g->r, top = b->z + b->h;
    for (int j = 0; j < count; j++) {
        int all = 1;
        for (int q = 0; q < 8 && all; q++) {
            all = hides(&above[j], cx + (q & 1 ? r : -r), cy + (q & 2 ? r : -r), top + (q & 4 ? STUD_H : 0));
        }
        if (all) {
            return 1;
        }
    }
    return 0;
}

static void studs(const jim_canvas *c, const brick *b, int n, int half, jim_rgb565 colour, jim_rgb565 tint,
                  const brick *above, int above_count)
{
    const int count = n + (half ? 1 : 0);
    if (count <= 0) {
        return;
    }
    const int across = b->lx / FOOT; /* columns the brick spans, near enough */
    int rows = count <= 2 * across ? 1 : count <= 6 * across ? 2 : count <= 12 * across ? 3 : 4;
    rows = count == 4 && across == 1 ? 2 : rows; /* the brick's own 2 x 2 */
    stud_grid g = { b, n, (count + rows - 1) / rows, 0, b->ly / rows, 0 };
    g.px = b->lx / g.per_row;
    g.r = ((g.px < g.py ? g.px : g.py) * 5) >> 4; /* under a pitch / 2.8: neighbours' outlines never touch */
    g.r = g.r > PX(3) ? PX(3) : g.r;
    static pt ring[8], low[8];
    static uint8_t shown[16]; /* 14 at most: the top ratio's */
    int any = 0;
    for (int k = 0; k < count; k++) {
        shown[k] = (uint8_t)!stud_hidden(&g, k, above, above_count);
        any |= shown[k];
    }
    if (!any) {
        return;
    }
    begin();
    for (int k = 0; k < count; k++) { /* the top's back half, down the right, the bottom's front half, up the left */
        if (!shown[k]) {
            continue;
        }
        stud_rings(&g, k, ring, low);
        move(ring[3]);
        for (int q = 4; q <= 7; q++) {
            line(ring[q]);
        }
        line(low[7]);
        for (int q = 0; q <= 3; q++) {
            line(low[q]);
        }
        jim_close(&path);
    }
    jim_fill_path_solid(c, &path, tint);
    for (int k = 0; k < count; k++) { /* each top's front edge */
        if (!shown[k]) {
            continue;
        }
        stud_rings(&g, k, ring, low);
        move(ring[7]);
        for (int q = 0; q <= 3; q++) {
            line(ring[q]);
        }
    }
    stroke(c, FINE, colour, 256);
}

/* The plate the heard bricks stand on, the algorithm's: blue, a faint grid across its top. */
static void draw_plate(const jim_canvas *c, int lx, int ly)
{
    const brick plate = { -MARGIN, -MARGIN, -PLATE_H, lx + 2 * MARGIN, ly + 2 * MARGIN, PLATE_H };
    draw_box(c, &plate, BLUE, 72, LINE, 200);
    begin();
    for (int x = PLATE_PITCH; x < plate.lx; x += PLATE_PITCH) {
        move(iso(plate.x + x, plate.y, 0));
        line(iso(plate.x + x, plate.y + plate.ly, 0));
    }
    for (int y = PLATE_PITCH; y < plate.ly; y += PLATE_PITCH) {
        move(iso(plate.x, plate.y + y, 0));
        line(iso(plate.x + plate.lx, plate.y + y, 0));
    }
    jim_style st = JIM_STYLE(dimmed(BLUE, 120)); /* dim, opaque: blending cost more (the stack's grid) */
    st.width = 16;
    jim_stroke(c, &path, &st);
}

/* Feedback: a loop out of the top brick's left corner and back into it, larger and brighter as it rises. */
static void draw_loop(const jim_canvas *c, const brick *b, q15 feedback)
{
    if (feedback < 700) {
        return;
    }
    const int r = PX(4) + ((feedback * PX(7)) >> 15);
    const pt left = iso(b->x, b->y + b->ly, b->z + (b->h >> 1));
    const int cx = left.x - PX(1), cy = left.y;
    const int alpha = 80 + ((feedback * 176) >> 15);
    begin();
    jim_arc(&path, cx, cy, r, JIM_DEG(270), JIM_DEG(90)); /* up, round the left, down */
    stroke(c, LINE, ORANGE, alpha);
    begin(); /* an arrowhead at its end, pointing back into the brick */
    jim_move(&path, cx - PX(2), cy + r - PX(2));
    jim_line_to(&path, cx + PX(1), cy + r);
    jim_line_to(&path, cx - PX(2), cy + r + PX(2));
    stroke(c, LINE, ORANGE, alpha);
}

/* The hand, side on from the thumb's side, holding a brick by its top right corner (gx, gy): the index finger bent
 * over its studs, the thumb against its end `thumb` pixels down, the web between them, the back of the hand with the
 * other fingers' knuckles, a cuff at the wrist, the arm off to the top right. In pixels from the corner, times
 * JIM_SUB. */
#define H(x, y) gx + PX(x), gy + PX(y)
static void draw_hand(const jim_canvas *c, int gx, int gy, int thumb)
{
    const int t = thumb;
    begin();
    /* The index finger's tip, its top edge over the middle joint to the knuckle, the back of the hand, the arm. */
    jim_move(&path, H(-25, -5));
    jim_curve_to(&path, H(-30, -6), H(-30, -12), H(-24, -13));
    jim_curve_to(&path, H(-16, -14), H(-8, -16), H(-2, -19));
    jim_curve_to(&path, H(3, -22), H(8, -24), H(14, -25));
    jim_curve_to(&path, H(19, -26), H(22, -26), H(25, -27));
    jim_curve_to(&path, H(29, -28), H(33, -29), H(37, -29));
    jim_curve_to(&path, H(48, -31), H(58, -33), H(66, -35));
    jim_line_to(&path, H(124, -52));
    /* Under the arm to the wrist, the heel of the palm, down the thumb, round its tip at the brick's end, up its inside
     * into the web, under the finger back to its tip. */
    jim_move(&path, H(130, -30));
    jim_line_to(&path, H(86, -17));
    jim_curve_to(&path, H(70, -13), H(56, -11), H(44, -10));
    jim_curve_to(&path, H(32, -9), H(20, t - 4), H(12, t + 4));
    jim_curve_to(&path, H(8, t + 7), H(2, t + 5), H(2, t + 1));
    jim_curve_to(&path, H(2, t - 4), H(6, -2), H(8, -6));
    jim_curve_to(&path, H(4, -8), H(-6, -6), H(-14, -5));
    jim_line_to(&path, H(-25, -5));
    /* The cuff. */
    jim_move(&path, H(66, -35));
    jim_curve_to(&path, H(73, -30), H(80, -24), H(85, -17));
    jim_move(&path, H(75, -38));
    jim_curve_to(&path, H(82, -33), H(89, -27), H(94, -20));
    stroke(c, LINE, SKIN, 256);
    begin();
    /* The nail, the finger's middle joint, the other fingers' knuckles, the thumb's nail. */
    jim_move(&path, H(-27, -10));
    jim_curve_to(&path, H(-25, -12), H(-22, -12), H(-20, -11));
    jim_move(&path, H(-6, -15));
    jim_curve_to(&path, H(-4, -13), H(-4, -11), H(-5, -9));
    jim_move(&path, H(24, -26));
    jim_curve_to(&path, H(25, -23), H(24, -20), H(22, -17));
    jim_move(&path, H(36, -29));
    jim_curve_to(&path, H(37, -26), H(36, -23), H(34, -20));
    jim_move(&path, H(5, t + 4));
    jim_curve_to(&path, H(8, t + 3), H(10, t + 1), H(11, t - 2));
    stroke(c, FINE, SKIN, 190);
}

void bricks_draw_picture(const bricks_picture *p, const struct jim_canvas *canvas)
{
    if (canvas->y0 >= ART_ROWS) {
        return;
    }
    jim_canvas art = *canvas; /* the art owns rows 0-135; the bar is below */
    if (art.y0 + art.height > ART_ROWS) {
        art.height = ART_ROWS - art.y0;
    }
    const jim_canvas *c = &art;
    const uint8_t alg = p->algorithm < BRICKS_ALGORITHMS ? p->algorithm : 0;
    const int cols = columns[alg], lx = cols * FOOT + (cols - 1) * GAP;
    /* the plate's lowest corner at BOTTOM, the whole centred on CENTRE_X */
    ox = CENTRE_X - ((lx - FOOT) >> 1);
    oy = BOTTOM - PLATE_H - ((lx + FOOT + 2 * MARGIN) >> 1);

    /* The heights: a carrier's its level, a modulator's the depth times its envelope (at rest its sustain, struck up
     * to full). */
    const int swell = p->bright > p->sustain ? p->bright : p->sustain;
    const int mod_h = MOD_MIN + ((((p->depth * MOD_MORE) >> 15) * (11469 + ((swell * 21299) >> 15))) >> 15);
    const int carrier_h = CARRIER_MIN + ((p->amp * CARRIER_MORE) >> 15);
    const int amp_glow = 96 + ((p->amp * 104) >> 15);
    const int mod_glow = 96 + ((((p->bright * p->amp) >> 15) * 104) >> 15);

    draw_plate(c, lx, FOOT);

    static brick bricks[BRICKS_OPS];
    for (int op = 0; op < BRICKS_OPS; op++) {
        const place *at = &layouts[alg][op];
        const int heard = (p->carriers >> op) & 1;
        brick *b = &bricks[op];
        b->x = at->col * (FOOT + GAP);
        b->y = spread[op] * ((p->detune * PX(3)) >> 15);
        b->lx = at->span * FOOT + (at->span - 1) * GAP;
        b->ly = FOOT;
        b->h = heard ? carrier_h : mod_h;
        int floor = 0;
        for (int j = 0; j < op; j++) {
            const place *under = &layouts[alg][j];
            const int up = bricks[j].z + bricks[j].h + RAISE;
            if (under->col < at->col + at->span && at->col < under->col + under->span && up > floor) {
                floor = up;
            }
        }
        b->z = floor;
    }
    /* The top brick held above its place, pressed home as the sound gets louder. */
    bricks[3].z += ((256 - p->loud) * LIFT) >> 8;

    for (int op = 0; op < BRICKS_OPS; op++) {
        const int heard = (p->carriers >> op) & 1;
        int n, half;
        if (heard && !(op > 0 && alg == BRICKS_PARALLEL)) {
            n = 4 * layouts[alg][op].span; /* a heard brick at the note: plain studs, 2 x 2 a column */
            half = 0;
        } else {
            n = p->ratio[op] >> 8; /* a stud a harmonic; a part left over, a small stud */
            half = (p->ratio[op] & 255) != 0;
        }
        const int glow = heard ? amp_glow : mod_glow;
        draw_box(c, &bricks[op], colours[op], glow, LINE, 256);
        studs(c, &bricks[op], n, half, colours[op], dimmed(colours[op], glow), &bricks[op + 1], BRICKS_OPS - 1 - op);
    }
    draw_loop(c, &bricks[3], p->feedback);
    const brick *top = &bricks[3];
    const pt grip = iso(top->x + top->lx, top->y, top->z + top->h); /* its top right corner */
    draw_hand(c, grip.x, grip.y, (top->h >> 5) + 1);                 /* the thumb's tip halfway down its end */

    if (p->word) { /* a value the picture doesn't show, while it turns: top left, in its encoder's colour */
        static const jim_rgb565 part[] = { WHITE, BLUE, GREEN, WHITE, ORANGE };
        jim_text(c, 6, 4, 1, p->word, part[p->word_part <= BRICKS_PART_ORANGE ? p->word_part : 0]);
    }
}
