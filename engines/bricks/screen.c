/*
 * Bricks' screen: a hand building with toy bricks, seen side on (docs/drawing.md). Each operator is a brick in an
 * encoder's colour, 1 blue, 2 green, 3 white, 4 orange; a brick resting on another modulates it, bricks side by side on
 * the plate are heard. The hand holds the top brick, 4, the one that feeds back.
 *   blue    algorithm: how the bricks are put together (the plate under them is blue)
 *   green   depth: the modulators' bricks stand taller
 *   white   ratio: a modulator's studs, one a harmonic (half a stud: 0.5)
 *   orange  feedback: a loop round the top brick
 *   shift   blue detune pushes the bricks out of line; white mod sustain sets the modulators' height at rest; orange
 *           top ratio, the top brick's studs (a half stud: a ratio between harmonics); green mod decay, in words
 * Motion follows the sound: the carriers' bricks light with their level, the modulators' swell as each note strikes
 * and settle as the index decays, and the hand presses the top brick home as the sound gets louder, lifting it again
 * when it stops.
 *
 * Coordinates in JIM_SUB units (1/16 pixel). A few rectangles and one hand: well under the frame's budget.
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
#define LINE 22 /* 1.4 px */
#define RIM 26  /* 1.6 px: a brick's outline */

#define CENTRE_X PX(126)  /* the build's middle; the hand reaches in from the right */
#define PLATE_TOP PX(125) /* the plate: its top, under its studs */
#define PLATE_H PX(6)
#define STUD_H PX(4)
#define CARRIER_H PX(24)
#define MOD_MIN PX(11)     /* a modulator's brick at no depth; up to 14 px more */
#define MOD_MORE PX(14)
#define GAP PX(5)          /* between bricks side by side */
#define LIFT PX(6)         /* the top brick held above its place, silent */

static const jim_rgb565 colours[BRICKS_OPS] = { BLUE, GREEN, WHITE, ORANGE };

/* Where each brick goes: its column and how many it spans; a brick rests on the highest brick already placed under
 * any of its columns, else on the plate. */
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
static const int column_w[5] = { 0, PX(84), PX(70), PX(60), PX(52) };

/* Detune pushes 2 right, 3 left, 4 right by half (the operators' own spread, bricks.c), up to 6 px. */
static const int8_t spread[BRICKS_OPS] = { 0, 2, -2, 1 };

typedef struct brick {
    int x, y, w, h; /* the body: left, top, width, height */
} brick;

static int16_t words[1536]; /* off the stack (drawing.md, speed 8): one path at a time */
static jim_path path;

static void begin(void)
{
    jim_path_begin(&path, words, (int)(sizeof words / sizeof words[0]));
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

/* A rectangle, x0..x1, y0..y1 (JIM_SUB), as a closed subpath. */
static void rect(int x0, int y0, int x1, int y1)
{
    jim_move(&path, x0, y0);
    jim_line_to(&path, x1, y0);
    jim_line_to(&path, x1, y1);
    jim_line_to(&path, x0, y1);
    jim_close(&path);
}

/* The studs along a brick's top: `n` whole ones and, if `half`, a last one half as tall, evenly across it. Filled
 * (opaque: their outline covers the edge) in `tint`, then outlined. */
static void studs(const jim_canvas *c, const brick *b, int n, int half, jim_rgb565 colour, jim_rgb565 tint)
{
    const int count = n + (half ? 1 : 0);
    if (count <= 0) {
        return;
    }
    const int pitch = b->w / count;
    int sw = (pitch * 9) >> 4;
    sw = sw > PX(10) ? PX(10) : sw < PX(2) ? PX(2) : sw;
    begin();
    for (int k = 0; k < count; k++) {
        const int x = b->x + pitch * k + ((pitch - sw) >> 1);
        const int h = k == n ? STUD_H / 2 : STUD_H;
        rect(x, b->y - h, x + sw, b->y);
    }
    jim_fill_path_solid(c, &path, tint);
    begin();
    for (int k = 0; k < count; k++) {
        const int x = b->x + pitch * k + ((pitch - sw) >> 1);
        const int h = k == n ? STUD_H / 2 : STUD_H;
        jim_move(&path, x, b->y);
        jim_line_to(&path, x, b->y - h);
        jim_line_to(&path, x + sw, b->y - h);
        jim_line_to(&path, x + sw, b->y);
    }
    stroke(c, FINE, colour, 256);
}

/* A brick: its body filled with a tint of its colour (brighter as it sounds), its outline, and its studs. */
static void draw_brick(const jim_canvas *c, const brick *b, jim_rgb565 colour, int glow, int n, int half)
{
    const jim_rgb565 tint = dimmed(colour, glow);
    begin();
    rect(b->x, b->y, b->x + b->w, b->y + b->h);
    jim_fill_path_solid(c, &path, tint);
    stroke(c, RIM, colour, 256);
    studs(c, b, n, half, colour, tint);
}

/* The plate the heard bricks stand on, the algorithm's: blue, its studs all along. */
static void draw_plate(const jim_canvas *c, int x0, int x1)
{
    const jim_rgb565 tint = dimmed(BLUE, 72);
    const brick plate = { x0, PLATE_TOP, x1 - x0, PLATE_H };
    begin();
    rect(plate.x, plate.y, plate.x + plate.w, plate.y + plate.h);
    jim_fill_path_solid(c, &path, tint);
    stroke(c, LINE, BLUE, 200);
    const int n = (plate.w + PX(4)) / PX(8);
    begin();
    for (int k = 0; k < n; k++) {
        const int x = plate.x + PX(2) + k * PX(8);
        jim_move(&path, x, plate.y);
        jim_line_to(&path, x, plate.y - PX(2));
        jim_line_to(&path, x + PX(4), plate.y - PX(2));
        jim_line_to(&path, x + PX(4), plate.y);
    }
    stroke(c, FINE, BLUE, 150);
}

/* Feedback: a loop out of the top brick's left end and back into it, larger and brighter as it rises. */
static void draw_loop(const jim_canvas *c, const brick *b, q15 feedback)
{
    if (feedback < 700) {
        return;
    }
    const int r = PX(4) + ((feedback * PX(7)) >> 15);
    const int cx = b->x - PX(1), cy = b->y + (b->h >> 1);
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
    const int cols = columns[alg], w = column_w[cols];
    const int total = cols * w + (cols - 1) * GAP, left = CENTRE_X - total / 2;

    /* The modulators' height: the depth, times their envelope: at rest its sustain, struck up to full. */
    const int swell = p->bright > p->sustain ? p->bright : p->sustain;
    const int mod_h = MOD_MIN + ((((p->depth * MOD_MORE) >> 15) * (11469 + ((swell * 21299) >> 15))) >> 15);
    const int amp_glow = 80 + ((p->amp * 120) >> 15);
    const int mod_glow = 80 + ((((p->bright * p->amp) >> 15) * 120) >> 15);

    draw_plate(c, left - PX(10), left + total + PX(10));

    static brick bricks[BRICKS_OPS];
    for (int op = 0; op < BRICKS_OPS; op++) {
        const place *at = &layouts[alg][op];
        const int heard = (p->carriers >> op) & 1;
        brick *b = &bricks[op];
        b->x = left + at->col * (w + GAP) + ((spread[op] * ((p->detune * PX(3)) >> 15)));
        b->w = at->span * w + (at->span - 1) * GAP;
        b->h = heard ? CARRIER_H : mod_h;
        int bottom = PLATE_TOP - STUD_H;
        for (int j = 0; j < op; j++) {
            const place *under = &layouts[alg][j];
            if (under->col < at->col + at->span && at->col < under->col + under->span && bricks[j].y - STUD_H < bottom) {
                bottom = bricks[j].y - STUD_H;
            }
        }
        b->y = bottom - b->h;
    }
    /* The top brick held above its place, pressed home as the sound gets louder. */
    bricks[3].y -= ((256 - p->loud) * LIFT) >> 8;

    for (int op = 0; op < BRICKS_OPS; op++) {
        const int heard = (p->carriers >> op) & 1;
        int n, half;
        if (heard && !(op > 0 && alg == BRICKS_PARALLEL)) {
            n = 2 * layouts[alg][op].span; /* a heard brick at the note: plain studs, two a column */
            half = 0;
        } else {
            n = p->ratio[op] >> 8; /* a stud a harmonic; a part left over, half a stud */
            half = (p->ratio[op] & 255) != 0;
        }
        draw_brick(c, &bricks[op], colours[op], heard ? amp_glow : mod_glow, n, half);
    }
    draw_loop(c, &bricks[3], p->feedback);
    const int thumb = (bricks[3].h >> 5) + 1; /* the thumb's tip halfway down the brick's end */
    draw_hand(c, bricks[3].x + bricks[3].w, bricks[3].y, thumb);

    if (p->word) { /* a value the picture doesn't show, while it turns: top left, in its encoder's colour */
        static const jim_rgb565 part[] = { WHITE, BLUE, GREEN, WHITE, ORANGE };
        jim_text(c, 6, 4, 1, p->word, part[p->word_part <= BRICKS_PART_ORANGE ? p->word_part : 0]);
    }
}
