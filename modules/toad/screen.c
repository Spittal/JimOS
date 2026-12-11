/*
 * Toad's screen: a frog as late Picasso might have painted him, too big for the screen and running off three sides
 * of it (the owner, 2026-12-11: "like a later picasso with lots of buldging eyes and weird porportions"; "the
 * parameters can change the proportions"; E368). From some twenty of his paintings of 1960 to 1971:
 *   - the subject is plain to see (two eyes up on his head, a mouth wider than his face, a throat, a hand); what is
 *     bent is the face: square on and in profile at once, a nose like a 7 down the middle of it;
 *   - eyes wide open and staring, an outline and a great dot, lashes as ticks, never a matched pair;
 *   - a fast black brush line, thick and thin; loops and a spiral for his nostrils and eardrum;
 *   - colour in loose patches that do not keep to the lines, dabs of pale paint on top; stripes, dots, scribbles.
 * What the synth does to him:
 *   blue    the vowel: the profile, a blue line: at u the lips pushed out, at i flat and the nose long
 *   green   murk: where the profile falls; the near half of his face, greener, spreads across it
 *   white   buzz: the great eye, bigger, its ring white; turned well up, more eyes open on him
 *   orange  size: his throat's stripes, fatter and further apart
 *   the sound: his mouth. Shut in silence, it opens as far as it is loud, his tongue in it.
 *
 * Drawn in three passes: the colour (patches, stripes, the mouth's inside, the eyes' discs), then the brush, then
 * what lies on the brush (the blue line, pupils, the lights in the eyes, the dabs). A brush stroke is a smooth curve
 * through a few points (jim/spline.h) cut into pieces, each at its own width: thin where the brush lands, fat in the
 * middle, thinner where it lifts. Every piece is drawn with strokes no wider than 2.5 px (the fast path), a wide one
 * as two or three side by side; all the black is one colour, so they are gathered into three paths.
 */
#include "screen.h"

#include "jim/dsp/osc_sine.h"
#include "jim/gfx.h"
#include "jim/path.h"
#include "jim/spline.h"

#define P(v) ((int)((v) * JIM_SUB))
#define ART_ROWS 136 /* the art's rows; the bottom bar is below */
#define THIN P(2.5) /* the widest stroke on the fast path (docs/drawing.md, speed 5) */
#define DEG(d) ((uint32_t)(d) * 11930465u) /* degrees as a turn of 2^32, clockwise from the right */

#define INK JIM_RGB(0x07, 0x08, 0x0a)
#define OLIVE JIM_RGB(0x4b, 0x4e, 0x2a)
#define LEAF JIM_RGB(0x73, 0x7a, 0x36)
#define DARK JIM_RGB(0x23, 0x26, 0x1a)
#define SAND JIM_RGB(0x5f, 0x5c, 0x40)
#define OCHRE JIM_RGB(0xb3, 0x92, 0x2e)
#define RUST JIM_RGB(0x8a, 0x3f, 0x22)
#define CREAM JIM_RGB(0xec, 0xe6, 0xc4)
#define WALL JIM_RGB(0x77, 0x77, 0x4e)
#define MOUTH JIM_RGB(0x17, 0x0b, 0x08)
#define COPPER JIM_RGB(0x6b, 0x3d, 0x14)
#define GOLD JIM_RGB(0xf0, 0xc0, 0x50)
/* The encoders' colours (docs/drawing.md). */
#define BLUE JIM_RGB(0x5b, 0x8d, 0xff)
#define ORANGE JIM_RGB(0xff, 0xa6, 0x00)
#define WHITE JIM_RGB(0xee, 0xee, 0xee)

typedef jim_pt16 pt;
#define Q(x, y) { (int16_t)P(x), (int16_t)P(y) }
#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

static int16_t words[1024]; /* off the stack (docs/drawing.md, speed 8): one path at a time */
static jim_path path;
static const jim_canvas *cv;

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
    jim_path_begin(&path, words, COUNT(words));
}

static void stroke_path(const jim_path *p, jim_rgb565 colour, int width, int alpha)
{
    jim_style style = JIM_STYLE(colour);
    style.width = width;
    style.alpha = alpha;
    style.join = JIM_JOIN_ROUND;
    style.cap = JIM_CAP_ROUND;
    jim_stroke(cv, p, &style);
}

static void stroke(jim_rgb565 colour, int width, int alpha)
{
    stroke_path(&path, colour, width, alpha);
}

/* A small shape, its edge shaded. */
static void fill(jim_rgb565 colour)
{
    jim_fill_path(cv, &path, colour, 256);
}

/* A great patch of colour, filled plain: a third of a shaded fill's cost (docs/drawing.md, speed 5; E370). Most of
 * its edge is under the brush or off the screen. */
static void patch(const pt *p, int n, jim_rgb565 colour)
{
    jim_path_begin(&path, words, COUNT(words));
    jim_spline(&path, p, n, 1, 0, n, 1);
    jim_close(&path);
    jim_fill_path_solid(cv, &path, colour);
}

/* The colour `t` (Q15) of the way from one to another. */
static jim_rgb565 mix(int r0, int g0, int b0, int r1, int g1, int b1, int t)
{
    return JIM_RGB((unsigned)(r0 + (((r1 - r0) * t) >> 15)), (unsigned)(g0 + (((g1 - g0) * t) >> 15)),
                   (unsigned)(b0 + (((b1 - b0) * t) >> 15)));
}

static void closed(const pt *p, int n)
{
    jim_spline(&path, p, n, 1, 0, n, 1);
    jim_close(&path);
}

static void run(const pt *p, int n)
{
    jim_spline(&path, p, n, 0, 0, n - 1, 1);
}

static void lines(const pt *p, int n)
{
    jim_move(&path, p[0].x, p[0].y);
    for (int k = 1; k < n; k++) {
        jim_line_to(&path, p[k].x, p[k].y);
    }
}

static void disc(jim_path *to, int cx, int cy, int rx, int ry)
{
    for (int k = 0; k < 12; k++) {
        const uint32_t a = (uint32_t)k * DEG(30);
        const int x = cx + ((rx * cos_of(a)) >> 15), y = cy + ((ry * sin_of(a)) >> 15);
        if (k == 0) {
            jim_move(to, x, y);
        } else {
            jim_line_to(to, x, y);
        }
    }
    jim_close(to);
}

/* ---- The brush. Its black is gathered by width: three widths, a path each, stroked when full and at the end. ---- */

#define WIDTHS 3

static const int16_t ink_width[WIDTHS] = { P(1.3), P(1.9), THIN };
static int16_t ink_words[WIDTHS][512];
static jim_path ink[WIDTHS];

static void ink_begin(void)
{
    for (int k = 0; k < WIDTHS; k++) {
        jim_path_begin(&ink[k], ink_words[k], COUNT(ink_words[k]));
    }
}

static void ink_flush(void)
{
    for (int k = 0; k < WIDTHS; k++) {
        if (ink[k].used) {
            stroke_path(&ink[k], INK, ink_width[k], 256);
            jim_path_begin(&ink[k], ink_words[k], COUNT(ink_words[k]));
        }
    }
}

/* The path for a piece `width` wide (the nearest of the three), with room for `need` more words. */
static jim_path *ink_for(int width, int need)
{
    int k = 0;
    while (k < WIDTHS - 1 && width > (ink_width[k] + ink_width[k + 1]) / 2) {
        k++;
    }
    if (ink[k].used + need > ink[k].max) {
        stroke_path(&ink[k], INK, ink_width[k], 256);
        jim_path_begin(&ink[k], ink_words[k], COUNT(ink_words[k]));
    }
    return &ink[k];
}

/* A piece of the brush `width` wide, a line from x[0], x[1] to x[2], x[3]. Up to THIN it is
 * one stroke. Wider, it is two or three THIN strokes side by side, moved off the piece along its chord's normal: a
 * wide stroke goes through the filler, strip after strip, at many times the cost (E370), and this way a piece's
 * width is whatever it is, not the nearest of a few. */
static void piece(int width, const int *x)
{
    const int copies = width <= P(3.1) ? 1 : width > P(5) ? 3 : 2; /* a little over THIN: still one */
    int nx = 0, ny = 0;
    if (copies > 1) {
        const int dx = x[2] - x[0], dy = x[3] - x[1];
        const int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
        const int len = ax > ay ? ax + (ay * 3) / 8 : ay + (ax * 3) / 8; /* near enough: within 7 % */
        const int off = (width - THIN) / 2;
        if (len > 0) {
            nx = (-dy * off) / len;
            ny = (dx * off) / len;
        }
    }
    for (int c = 0; c < copies; c++) {
        const int ox = c == 0 ? nx : c == 1 ? -nx : 0, oy = c == 0 ? ny : c == 1 ? -ny : 0;
        jim_path *to = ink_for(width, 6);
        jim_move(to, x[0] + ox, x[1] + oy);
        jim_line_to(to, x[2] + ox, x[3] + oy);
    }
}

/* The width of piece `j` of `m` along a stroke `width` wide: it lands at `land`/256 of that and is full a quarter of
 * the way on; from 0.6 of the way it thins to `lift`/256. */
static int piece_width(int width, int j, int m, int land, int lift)
{
    const int t = ((2 * j + 1) * 256) / (2 * m);
    const int in = t * 4 > 256 ? 256 : t * 4, out = ((256 - t) * 5) / 2 > 256 ? 256 : ((256 - t) * 5) / 2;
    return (((width * (land + (((256 - land) * in) >> 8))) >> 8) * (lift + (((256 - lift) * out) >> 8))) >> 8;
}

/* A stroke of the brush through `p`: smooth (each stretch of the curve in two pieces) or straight from point to
 * point. The brush is loaded: a quarter wider than it is called. */
static void brush(const pt *p, int n, int width, int smooth, int land, int lift)
{
    width += width / 4;
    if (!smooth) {
        for (int k = 0; k < n - 1; k++) {
            const int x[4] = { p[k].x, p[k].y, p[k + 1].x, p[k + 1].y };
            piece(piece_width(width, k, n - 1, land, lift), x);
        }
        return;
    }
    const int m = 2 * (n - 1);
    for (int k = 0; k < n - 1; k++) {
        const pt a = p[k > 0 ? k - 1 : 0], b = p[k], c = p[k + 1], d = p[k + 2 < n ? k + 2 : n - 1];
        /* The stretch's middle, as a Bezier's (jim/spline.h): (b + 3 c1 + 3 c2 + c) / 8. Two straight pieces a
         * stretch are round enough at this size, and a third of the work of its curve (E370). */
        const int hx = (b.x + c.x) / 2 + ((c.x - a.x) - (d.x - b.x)) / 16;
        const int hy = (b.y + c.y) / 2 + ((c.y - a.y) - (d.y - b.y)) / 16;
        const int first[4] = { b.x, b.y, hx, hy }, second[4] = { hx, hy, c.x, c.y };
        piece(piece_width(width, 2 * k, m, land, lift), first);
        piece(piece_width(width, 2 * k + 1, m, land, lift), second);
    }
}

#define BRUSH(p, width) brush(p, COUNT(p), P(width), 1, 90, 128)

/* A circle drawn by hand: it begins at `start`, goes round a little unevenly, and runs on past where it began. */
static void ring(int cx, int cy, int r, int width, uint32_t start)
{
    static const int8_t uneven[15] = { 0, 6, 7, 1, -6, -7, -2, 5, 8, 3, -4, -8, -4, 3, 8 }; /* 3 % of r, /256 */
    pt at[15];
    for (int k = 0; k < 15; k++) {
        const uint32_t a = start + (uint32_t)k * 336609353u; /* 395 degrees in 14 steps */
        at[k].x = (int16_t)(cx + (((r + ((r * uneven[k]) >> 8)) * cos_of(a)) >> 15));
        at[k].y = (int16_t)(cy + ((r * sin_of(a)) >> 15));
    }
    brush(at, 15, width, 1, 90, 128);
}

/* Lashes: ticks of the brush outward from an ellipse (rx, ry) about (cx, cy), each `lx` by `ly` long. */
static void lashes(int cx, int cy, int rx, int ry, int lx, int ly, const uint16_t *degrees, int n)
{
    for (int k = 0; k < n; k++) {
        const uint32_t a = DEG(degrees[k]);
        const int x = cx + ((rx * cos_of(a)) >> 15), y = cy + ((ry * sin_of(a)) >> 15);
        const pt tick[2] = { { (int16_t)x, (int16_t)y },
                             { (int16_t)(x + ((lx * cos_of(a)) >> 15)), (int16_t)(y + ((ly * sin_of(a)) >> 15)) } };
        brush(tick, 2, P(2), 0, 256, 128);
    }
}

/* ---- The picture's fixed points, in pixels. The patches' edges were set wandering once, by hand. ---- */

static const pt back[6] = { Q(231.8, 49.2), Q(263.8, 24.2), Q(337.0, 8.0), Q(342.4, 73.5), Q(250.3, 100.7), Q(235.2, 73.3) };
static const pt shoulder[3] = { Q(251.2, 91.7), Q(341.4, 61.9), Q(338.4, 113.7) };
static const pt flank[4] = { Q(240.0, 101.7), Q(340.4, 113.1), Q(339.5, 147.0), Q(230.4, 145.2) };
static const pt far_half[10] = { Q(97.0, 27.4),   Q(149.5, 21.5), Q(202.6, 34.3), Q(228.7, 55.9), Q(244.2, 82.3),
                                 Q(252.3, 101.3), Q(243.3, 146.0), Q(67.1, 145.5), Q(72.4, 87.7), Q(80.6, 41.7) };
/* The near half: its last five points along the profile move with it (by `near_moves`/2 of its shift). */
static const pt near_half[10] = { Q(-5.5, 120.4), Q(0.2, 79.0),   Q(17.5, 52.2),  Q(41.1, 29.5),   Q(92.0, 28.5),
                                  Q(111.5, 29.4), Q(124.8, 57.6), Q(120.5, 98.0), Q(112.7, 148.7), Q(-8.7, 146.3) };
static const uint8_t near_moves[10] = { 0, 0, 0, 0, 0, 1, 2, 2, 2, 0 };
static const pt throat[5] = { Q(34.4, 102.6), Q(123.1, 102.0), Q(222.0, 96.5), Q(240.8, 147.8), Q(20.9, 146.4) };
static const pt near_dome[6] = { Q(49.3, 15.2), Q(83.0, 8.5), Q(103.6, 23.5), Q(97.1, 54.2), Q(70.5, 61.7), Q(47.4, 48.9) };
static const pt eye_wander[8] = { Q(3.4, -4.4), Q(4.5, -2.9), Q(2.7, -3.4), Q(2.7, -2.9),
                                  Q(0.9, -1.4), Q(1.0, -0.6), Q(0.6, -0.6), Q(4.5, -2.0) };
static const pt dots[13] = { Q(264.4, 45.5), Q(282.5, 40.9), Q(299.5, 37.9), Q(317.8, 32.7), Q(256.7, 61.7),
                             Q(274.3, 57.3), Q(292.7, 53.5), Q(309.1, 51.0), Q(327.3, 46.9), Q(269.0, 76.2),
                             Q(285.0, 71.1), Q(303.4, 67.8), Q(322.2, 63.9) };
static const uint8_t dot_r[13] = { 35, 30, 38, 30, 30, 38, 40, 30, 37, 40, 42, 35, 43 }; /* JIM_SUB units */

static const pt scribble[6] = { Q(4, 30), Q(12, 8), Q(16, 28), Q(25, 6), Q(29, 24), Q(38, 4) };
static const pt spine[4] = { Q(226, 58), Q(262, 28), Q(300, 20), Q(334, 16) };
static const pt nape[4] = { Q(236, 70), Q(246, 98), Q(238, 124), Q(240, 142) };
static const pt wedge_top[3] = { Q(244, 97), Q(290, 84), Q(336, 72) };
static const pt wedge_low[3] = { Q(246, 99), Q(292, 106), Q(336, 113) };
static const pt hatching[10] = { Q(262, 122), Q(270, 110), Q(274, 124), Q(282, 112), Q(286, 126),
                                 Q(294, 114), Q(298, 128), Q(306, 116), Q(310, 130), Q(318, 118) };
static const pt jaw_near[4] = { Q(2, 118), Q(8, 82), Q(26, 52), Q(50, 36) };
static const pt crown[3] = { Q(96, 30), Q(124, 26), Q(150, 29) };
static const pt jaw_far[4] = { Q(204, 40), Q(226, 56), Q(240, 78), Q(246, 100) };
static const pt almond_top[5] = { Q(52, 39), Q(62, 27), Q(76, 23), Q(90, 28), Q(98, 36) };
static const pt almond_low[5] = { Q(98, 36), Q(86, 47), Q(72, 50), Q(60, 46), Q(52, 39) };
static const pt cheek_top[4] = { Q(30, 74), Q(42, 65), Q(56, 66), Q(64, 73) };
static const pt cheek_low[4] = { Q(64, 73), Q(52, 80), Q(40, 80), Q(30, 74) };
static const pt arm_top[3] = { Q(336, 124), Q(306, 122), Q(288, 118) };
static const pt arm_low[3] = { Q(336, 140), Q(310, 136), Q(292, 132) };
static const pt finger_tip[4] = { Q(252, 102), Q(244, 115), Q(247, 129), Q(258, 140) };
/* Dabs of pale paint: from, by, width (JIM_SUB), alpha. */
static const int16_t dabs[5][6] = { { P(28), P(58), P(12), -P(12), 38, 230 }, { P(150), P(50), -P(8), P(10), 35, 180 },
                                    { P(196), P(84), P(14), -P(3), 32, 154 }, { P(270), P(34), P(16), -P(4), 35, 180 },
                                    { P(60), P(14), P(14), -P(4), 32, 230 } };

#define NEAR_X 74 /* the near eye, in its dome */
#define NEAR_Y 36
#define GREAT_X 178 /* the great eye */
#define GREAT_Y 34
#define MOUTH_L 14 /* the mouth's ends */
#define MOUTH_R 226

void toad_draw_picture(const toad_picture *p, const struct jim_canvas *canvas)
{
    if (canvas->y0 >= ART_ROWS) {
        return;
    }
    jim_canvas art = *canvas; /* the art owns rows 0-135; the bar is below */
    if (art.y0 + art.height > ART_ROWS) {
        art.height = ART_ROWS - art.y0;
    }
    cv = &art;

    /* The controls as proportions. */
    const int murk = p->murk < 0 ? 0 : p->murk, buzz = p->buzz < 0 ? 0 : p->buzz, size = p->size < 0 ? 0 : p->size;
    const int vowel = p->vowel <= 0 ? 0 : p->vowel >= (4 << 16) ? 32767 : (int)(p->vowel >> 3);
    const int loud = p->loud > 256 ? 256 : p->loud < 0 ? 0 : (int)p->loud;
    const int shift = ((murk - 16384) * P(52)) >> 15;        /* the profile, moved across his face: 26 px either way */
    const int nose = P(6) + ((P(18) * vowel) >> 15);         /* how far the profile's nose stands out */
    const int lips = P(13) - ((P(11) * vowel) >> 15);        /* and its lips */
    const int r = P(20.25) + ((P(14.85) * buzz) >> 15);      /* the great eye */
    const int more = (buzz > 19660) + (buzz > 28836);        /* eyes beyond his two: past 0.6, past 0.88 */
    const int gape = (P(20) * loud) >> 8;                    /* how far his mouth is open */
    const int mx = P(126) + shift;                           /* where his mouth crosses the profile */
    const int gx = P(GREAT_X), gy = P(GREAT_Y);

    /* ---- The colour: loose patches that do not keep to the drawing. ---- */
    patch(back, COUNT(back), LEAF);
    patch(shoulder, COUNT(shoulder), RUST);
    patch(flank, COUNT(flank), DARK);
    patch(far_half, COUNT(far_half), OLIVE);
    pt near[10];
    for (int k = 0; k < 10; k++) {
        near[k].x = (int16_t)(near_half[k].x + (shift * near_moves[k]) / 2);
        near[k].y = near_half[k].y;
    }
    patch(near, 10, mix(0x98, 0x94, 0x6a, 0x2f, 0x9a, 0x6c, (murk * 4) / 5)); /* pale, greener with the murk */
    patch(throat, COUNT(throat), SAND);
    patch(near_dome, COUNT(near_dome), OCHRE);
    pt dome[8];
    for (int k = 0; k < 8; k++) {
        const uint32_t a = (uint32_t)k * DEG(45);
        dome[k].x = (int16_t)(gx + ((((r * 287) >> 8) * cos_of(a)) >> 15) + eye_wander[k].x);
        dome[k].y = (int16_t)(gy + ((((r * 287) >> 8) * sin_of(a)) >> 15) + eye_wander[k].y);
    }
    patch(dome, 8, LEAF);
    begin(); /* the wall, what little shows: scribbled */
    lines(scribble, COUNT(scribble));
    stroke(WALL, P(1.6), 256);

    /* The throat's stripes (orange), a sailor's jersey: fatter and further apart as it is blown. */
    begin(); /* wider than THIN at its thinnest: a thin stroke shows its pieces on a bright colour. Straight pieces,
              * two a stretch as the brush's: a quarter of the curve's pieces through the filler (E370). */
    for (int y = P(106) + ((P(2) * size) >> 15); y < P(150); y += P(7.5) + ((P(7) * size) >> 15)) {
        const int sag = P(5) + ((P(7) * size) >> 15), out = (P(6) * size) >> 15;
        const pt stripe[5] = { { (int16_t)(P(36) - out), (int16_t)(y - P(2)) },
                               { (int16_t)P(84), (int16_t)(y + (sag * 7) / 10) },
                               { (int16_t)P(128), (int16_t)(y + sag) },
                               { (int16_t)P(178), (int16_t)(y + (sag * 6) / 10) },
                               { (int16_t)(P(228) + out), (int16_t)(y - P(3)) } };
        jim_move(&path, stripe[0].x, stripe[0].y);
        for (int k = 0; k < 4; k++) {
            const pt a = stripe[k > 0 ? k - 1 : 0], b = stripe[k], c = stripe[k + 1], d = stripe[k + 2 < 5 ? k + 2 : 4];
            jim_line_to(&path, (b.x + c.x) / 2 + ((c.x - a.x) - (d.x - b.x)) / 16,
                        (b.y + c.y) / 2 + ((c.y - a.y) - (d.y - b.y)) / 16);
            jim_line_to(&path, c.x, c.y);
        }
    }
    stroke(ORANGE, P(2.6) + ((P(2.6) * size) >> 15), 256);

    /* His mouth (the sound): wider than his face, one line through both halves. Open, it is dark inside, with his
     * tongue. */
    const int xl = P(MOUTH_L), xr = P(MOUTH_R);
    const pt upper[7] = { { (int16_t)xl, (int16_t)P(87) },
                          { (int16_t)(xl + ((mx - xl) * 3) / 10), (int16_t)P(97) },
                          { (int16_t)(xl + ((mx - xl) * 3) / 4), (int16_t)P(97) },
                          { (int16_t)mx, (int16_t)P(86) },
                          { (int16_t)(mx + ((xr - mx) * 7) / 20), (int16_t)P(96) },
                          { (int16_t)(mx + ((xr - mx) * 3) / 4), (int16_t)P(96) },
                          { (int16_t)xr, (int16_t)P(86) } };
    static const int16_t drop[7] = { 0, 179, 256, 294, 256, 179, 0 }; /* how far the lower lip falls along it, /256 */
    pt lower[7], back_along[7];
    for (int k = 0; k < 7; k++) {
        lower[k].x = upper[k].x;
        lower[k].y = (int16_t)(upper[k].y + ((gape * drop[k]) >> 8));
        back_along[6 - k] = lower[k];
    }
    if (gape > P(1.5)) {
        begin();
        run(upper, 7);
        jim_spline(&path, back_along, 7, 0, 0, 6, 0);
        jim_close(&path);
        jim_fill_path_solid(cv, &path, MOUTH);
        if (gape > P(7)) {
            const pt tongue[5] = { { (int16_t)(mx - P(36)), (int16_t)(lower[2].y - P(2)) },
                                   { (int16_t)(mx - P(8)), (int16_t)(lower[3].y - (gape * 11) / 20) },
                                   { (int16_t)(mx + P(28)), (int16_t)(lower[4].y - (gape * 9) / 20) },
                                   { (int16_t)(mx + P(46)), (int16_t)(lower[4].y - P(2)) },
                                   { (int16_t)mx, (int16_t)(lower[3].y - P(1)) } };
            begin();
            closed(tongue, 5);
            fill(RUST);
        }
    }

    /* The eyes' discs: the great one's ring (white as the buzz comes up) and its copper; the one on his back. */
    begin(); /* its edge is under the inner ring: plain */
    disc(&path, gx, gy + P(1), (r * 7) / 10, (r * 7) / 10);
    jim_fill_path_solid(cv, &path, mix(0x98, 0x94, 0x6a, 0xee, 0xee, 0xee, 6553 + (buzz * 4) / 5));
    begin();
    disc(&path, gx + P(1), gy + P(2), (r * 46) / 100, (r * 46) / 100);
    fill(COPPER);
    if (more >= 1) {
        begin();
        disc(&path, P(298), P(50), P(8), P(8));
        fill(JIM_RGB(0x98, 0x94, 0x6a));
    }

    /* ---- The drawing, over it: one fast black brush. ---- */
    ink_begin();
    BRUSH(spine, 3.4);
    BRUSH(nape, 3.2);
    BRUSH(wedge_top, 2.8);
    BRUSH(wedge_low, 2.4);
    brush(hatching, COUNT(hatching), P(1.8), 0, 90, 128);
    BRUSH(jaw_near, 3.6);
    BRUSH(crown, 3);
    BRUSH(jaw_far, 3.6);
    /* The profile: a nose like a 7 down the middle of his face. */
    const pt profile[6] = { { (int16_t)(P(118) + (shift * 2) / 5), (int16_t)P(24) },
                            { (int16_t)(P(121) + (shift * 4) / 5), (int16_t)P(44) },
                            { (int16_t)(P(124) + nose + shift), (int16_t)P(63) },
                            { (int16_t)(P(125) + shift), (int16_t)P(68) },
                            { (int16_t)(P(122) + lips + shift), (int16_t)P(77) },
                            { (int16_t)mx, (int16_t)P(86) } };
    brush(profile, 6, P(4.6), 0, 160, 205);
    /* His nostrils, loops, one each side of it; his eardrum, a spiral. */
    disc(ink_for(P(1.9), 40), P(113) + nose / 2 + shift, P(63), P(2.6), P(2.6));
    disc(ink_for(P(1.9), 40), P(140) + (nose * 3) / 5 + (shift * 4) / 5, P(62), P(3), P(2.1));
    pt spiral[15];
    for (int k = 0; k < 15; k++) {
        const uint32_t a = (uint32_t)k * 512676529u; /* 0.75 of a radian a step */
        const int rr = P(7) - k * P(0.42);
        spiral[k].x = (int16_t)(P(217) + ((rr * cos_of(a)) >> 15));
        spiral[k].y = (int16_t)(P(66) + ((rr * sin_of(a)) >> 15));
    }
    brush(spiral, 15, P(2.2), 1, 90, 128);
    /* His mouth's lips, and the hook at its far corner. */
    if (gape > P(1.5)) {
        brush(lower, 7, P(2.6), 1, 90, 128);
    }
    brush(upper, 7, P(4.4), 1, 102, 154);
    const pt hook[3] = { { (int16_t)(xr - P(3)), (int16_t)P(88) }, { (int16_t)(xr + P(8)), (int16_t)P(78) },
                         { (int16_t)(xr + P(3)), (int16_t)P(70) } };
    brush(hook, 3, P(3.4), 1, 90, 128);
    /* His eyes, staring, never a pair. The near one in its dome: an almond, lashes. */
    static const uint16_t near_lash[5] = { 210, 238, 265, 292, 318 }, great_lash[6] = { 200, 228, 255, 282, 310, 338 };
    ring(P(NEAR_X), P(NEAR_Y), P(24), P(3.2), DEG(200));
    BRUSH(almond_top, 2.6);
    BRUSH(almond_low, 2);
    lashes(P(NEAR_X), P(NEAR_Y - 2), P(20), P(15), P(5.5), P(6.5), near_lash, 5);
    /* The great one, square on and higher: ring in ring. */
    ring(gx, gy, r, P(3.6), DEG(200));
    ring(gx, gy + P(1), (r * 7) / 10, P(2.2), DEG(20));
    lashes(gx, gy + P(1), (r * 76) / 100, (r * 76) / 100, (r * 22) / 100, (r * 22) / 100, great_lash, 6);
    if (more >= 1) { /* more eyes: one on his back, */
        ring(P(298), P(50), P(9.5), P(2.4), DEG(200));
    }
    if (more >= 2) { /* one on the near cheek */
        BRUSH(cheek_top, 2.2);
        BRUSH(cheek_low, 1.8);
    }
    /* His hand: fingers like a comb, each a loop of the brush. */
    BRUSH(arm_top, 3);
    BRUSH(arm_low, 3);
    for (int k = 0; k < 4; k++) {
        const int bx = P(290), by = P(114) + k * P(6.5), tx = finger_tip[k].x, ty = finger_tip[k].y;
        const pt loop[5] = { { (int16_t)bx, (int16_t)(by - P(3)) }, { (int16_t)tx, (int16_t)(ty - P(3.4)) },
                             { (int16_t)(tx - P(3)), (int16_t)ty }, { (int16_t)tx, (int16_t)(ty + P(3.4)) },
                             { (int16_t)bx, (int16_t)(by + P(3)) } };
        brush(loop, 5, P(2.4), 1, 90, 128);
    }
    ink_flush();

    /* ---- On the drawing: the black dots, the fingers' colour, the blue line, the lights, the dabs. ---- */
    begin();
    for (int k = 0; k < COUNT(dots); k++) {
        disc(&path, dots[k].x, dots[k].y, dot_r[k], dot_r[k]);
    }
    disc(&path, P(NEAR_X + 6), P(NEAR_Y + 0.5), P(7.6), P(7.6)); /* the pupils: great dots */
    disc(&path, gx + P(1.5), gy + P(2.5), (r * 3) / 10, (r * 3) / 10);
    if (more >= 1) {
        disc(&path, P(299.5), P(49), P(4.4), P(4.4));
    }
    if (more >= 2) {
        disc(&path, P(49), P(72.6), P(4), P(4));
    }
    fill(INK);
    for (int k = 0; k < 4; k++) { /* 4 px of colour down each finger: two strokes of THIN */
        begin();
        for (int c = -1; c <= 1; c += 2) {
            jim_move(&path, P(290), P(114) + k * P(6.5) + c * P(0.75));
            jim_line_to(&path, finger_tip[k].x + P(2), finger_tip[k].y + c * P(0.75));
        }
        stroke(k & 1 ? OLIVE : LEAF, THIN, 256);
    }
    begin(); /* the profile's blue (the vowel shapes it) */
    lines(profile, 6);
    stroke(BLUE, P(1.7), 256);
    begin(); /* a gold ring in each pupil */
    disc(&path, P(NEAR_X + 6), P(NEAR_Y + 0.5), P(4.6), P(4.6));
    disc(&path, gx + P(1.5), gy + P(2.5), (r * 3) / 10, (r * 3) / 10);
    stroke(GOLD, P(1), 256);
    begin(); /* and the light */
    disc(&path, P(NEAR_X + 3.4), P(NEAR_Y - 2.4), P(1.5), P(1.5));
    disc(&path, gx - (r * 14) / 100, gy - (r * 12) / 100, P(1.8), P(1.8));
    if (more >= 1) {
        disc(&path, P(298), P(47.6), P(1), P(1));
    }
    fill(JIM_RGB(0xff, 0xff, 0xff));
    for (int k = 0; k < 5; k++) {
        begin();
        jim_move(&path, dabs[k][0], dabs[k][1]);
        jim_line_to(&path, dabs[k][0] + dabs[k][2], dabs[k][1] + dabs[k][3]);
        stroke(CREAM, dabs[k][4], dabs[k][5]);
    }
}
