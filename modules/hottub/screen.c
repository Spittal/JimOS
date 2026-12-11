/*
 * Hot Tub's screen: a Russian Blue up to his neck in a barrel of hot water, seen from the side and close, turned half
 * away and at peace. The barrel's rim runs off both edges and only a strip of its staves shows along the bottom; the
 * rest is the cat. Drawn in flat tones, as a woodblock print (the owner's choice, 2026-12-11, in place of the
 * isometric tub): the side of his head, his face turned to the light, the shade under his jaw, a bright edge down the
 * lit profile. What the synth does to him:
 *   orange  lo-fi: his eyes. None, wide open; turned up they close; all the way, shut
 *   white   detune: ripples going out from his neck. None at none
 *   green   resonance: the green in his eyes, grey at none
 *   blue    cutoff: how long his whiskers are
 *   the sound: steam off the water, more of it and taller the louder it is, rising as fast as it is loud (hottub.c,
 *   idle); the ripples go out with it too. Silent, there is no steam and everything stands still.
 *
 * His shapes are smooth curves through a few points each (a Catmull-Rom spline, as cubic Beziers): the points are
 * the tables below, in pixels. The head's edge is one closed loop; the tone of its far side and the lines along it
 * are runs of that same loop, so they lie exactly on it. Drawn back to front: the barrel's far half and the water,
 * steam, his neck, his head, the water round him, the barrel's near half, steam.
 */
#include "screen.h"

#include "jim/dsp/osc_sine.h"
#include "jim/gfx.h"
#include "jim/path.h"
#include "jim/spline.h"

#define P(v) ((int)((v) * JIM_SUB))
#define ART_ROWS HOTTUB_ART_ROWS

/* His coat's tones and lines. */
#define SIDE JIM_RGB(0x22, 0x2b, 0x38)   /* the side of his head, his neck */
#define FACE JIM_RGB(0x34, 0x41, 0x54)   /* his face, turned to the light */
#define HOLLOW JIM_RGB(0x2b, 0x36, 0x46) /* the eye's socket, under the cheekbone */
#define SHADE JIM_RGB(0x0d, 0x11, 0x18)  /* under his jaw, inside his ears */
#define LIGHT JIM_RGB(0x4a, 0x5a, 0x72)  /* the bridge of his nose, the whisker pad, the brow */
#define EDGE JIM_RGB(0xd4, 0xe0, 0xf2)   /* the lit edge */
#define DIM JIM_RGB(0x5d, 0x6c, 0x82)    /* the edge behind */
#define INK JIM_RGB(0x06, 0x08, 0x0c)    /* lids, nose, mouth */
/* The encoders' colours (docs/drawing.md). */
#define BLUE JIM_RGB(0x5b, 0x8d, 0xff)
#define WHITE JIM_RGB(0xee, 0xee, 0xee)
/* The barrel and the water. */
#define RIM_TOP JIM_RGB(0x3b, 0x28, 0x12)
#define RIM_LINE JIM_RGB(0xb9, 0x80, 0x40)
#define STAVE JIM_RGB(0xa8, 0x70, 0x2e)
#define WALL JIM_RGB(0x1a, 0x11, 0x09)
#define WALL_IN JIM_RGB(0x0c, 0x08, 0x05)
#define HOOP JIM_RGB(0x6d, 0x7d, 0x94)
#define POOL JIM_RGB(0x04, 0x07, 0x0c)
#define WATER JIM_RGB(0x9f, 0xb8, 0xd8)
#define GLINT JIM_RGB(0x7f, 0x9c, 0xc0)
#define STEAM JIM_RGB(0xc4, 0xd2, 0xe6)

/* The barrel, in pixels: its middle, and the three ellipses of its top (the rim's outside and inside, the water). */
#define CX 152
#define OUT_Y 111.5
#define OUT_RX 150
#define OUT_RY 16
#define IN_Y 111
#define IN_RX 142
#define IN_RY 13
#define POOL_Y 113.5
#define POOL_RX 139
#define POOL_RY 11.5
#define WATER_Y 117 /* the water's line on his coat */
#define NECK_X 138  /* the ripples' middle */

#define FAR 0x80000000u /* an ellipse's far half begins here (angles: 0 the right, a quarter turn the front) */

typedef jim_pt16 pt;
#define Q(x, y) { (int16_t)P(x), (int16_t)P(y) }
#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

static int16_t words[2048]; /* off the stack (docs/drawing.md, speed 8): one path at a time */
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

static uint32_t hash(uint32_t x)
{
    x *= 0x9E3779B1u;
    x ^= x >> 15;
    x *= 0x85EBCA77u;
    x ^= x >> 13;
    return x;
}

static void begin(void)
{
    jim_path_begin(&path, words, COUNT(words));
}

static void stroke(jim_rgb565 colour, int width, int alpha)
{
    jim_style style = JIM_STYLE(colour);
    style.width = width;
    style.alpha = alpha > 256 ? 256 : alpha;
    style.join = JIM_JOIN_ROUND;
    style.cap = JIM_CAP_ROUND;
    if (style.alpha > 0) {
        jim_stroke(cv, &path, &style);
    }
}

/* A fill whose edge a line will cover, and one whose edge shows. */
static void solid(jim_rgb565 colour)
{
    jim_fill_path_solid(cv, &path, colour);
}

static void fill(jim_rgb565 colour)
{
    jim_fill_path(cv, &path, colour, 256);
}

/* Stretches of the smooth curve through `p` (jim/spline.h), on this screen's one path. */
static int lift; /* how far the cat is lifted by his breath, JIM_SUB; 0 for everything else */

static void spline(const pt *p, int n, int loop, int from, int count, int move)
{
    if (!lift) {
        jim_spline_lines(&path, p, n, loop, from, count, move);
        return;
    }
    static pt lifted[40]; /* the longest table: his head, 37 points */
    n = n > COUNT(lifted) ? COUNT(lifted) : n;
    for (int k = 0; k < n; k++) {
        lifted[k].x = p[k].x;
        lifted[k].y = (int16_t)(p[k].y - lift);
    }
    jim_spline_lines(&path, lifted, n, loop, from, count, move);
}

static void closed(const pt *p, int n)
{
    spline(p, n, 1, 0, n, 1);
    jim_close(&path);
}

static void run(const pt *p, int n)
{
    spline(p, n, 0, 0, n - 1, 1);
}

/* An ellipse's arc from angle a0 over `span`, in `n` lines; `move`: begin a subpath, else a line on from the pen. */
static void arc(int cx, int cy, int rx, int ry, uint32_t a0, uint32_t span, int n, int move)
{
    for (int k = 0; k <= n; k++) {
        const uint32_t a = a0 + (span / (uint32_t)n) * (uint32_t)k;
        const int x = cx + ((rx * cos_of(a)) >> 15), y = cy + ((ry * sin_of(a)) >> 15);
        if (k == 0 && move) {
            jim_move(&path, x, y);
        } else {
            jim_line_to(&path, x, y);
        }
    }
}

static void ellipse(int cx, int cy, int rx, int ry, int n)
{
    arc(cx, cy, rx, ry, 0, 0xFFFFFFFFu - 0xFFFFFFFFu % (uint32_t)n, n, 1);
    jim_close(&path);
}

/* Short level lines along the row y from x0 to x1 (pixels), their lengths `scale`/256 of 8..27 px, placed by `seed`:
 * the light on the water. Not where `skip` says (the cat is there). */
static void dashes(int y, int x0, int x1, int scale, uint32_t seed, int skip)
{
    int x = x0 + (int)(hash(seed) % 10u);
    for (int k = 0; x < x1; k++) {
        const uint32_t r = hash(seed + (uint32_t)k * 977u + 1u);
        int run = ((8 + (int)(r % 20u)) * scale) >> 8;
        run = x + run > x1 ? x1 - x : run;
        const int middle = x + run / 2;
        if (run > 1 && !(skip && middle > 92 && middle < 196)) {
            jim_move(&path, P(x), y);
            jim_line_to(&path, P(x + run), y);
        }
        x += run + 5 + (int)((r >> 8) % 14u);
    }
}

/* ---- The barrel. ---- */

/* Its far half: the rim's top all round (the near half is drawn again in front of him), the inside of the far wall
 * with its staves, then the water and the light on it. */
static void barrel_far(void)
{
    begin();
    ellipse(P(CX), P(OUT_Y), P(OUT_RX), P(OUT_RY), 48);
    solid(RIM_TOP);
    begin();
    arc(P(CX), P(OUT_Y), P(OUT_RX), P(OUT_RY), FAR, FAR, 28, 1);
    stroke(RIM_LINE, 21, 230);
    begin();
    ellipse(P(CX), P(IN_Y), P(IN_RX), P(IN_RY), 48);
    solid(WALL_IN);
    begin(); /* the staves' seams, from the rim down to the water */
    for (int k = 1; k < 16; k++) {
        const uint32_t a = FAR + (uint32_t)k * (FAR / 16u);
        jim_move(&path, P(CX) + ((P(IN_RX) * cos_of(a)) >> 15), P(IN_Y) + ((P(IN_RY) * sin_of(a)) >> 15));
        jim_line_to(&path, P(CX) + ((P(POOL_RX) * cos_of(a)) >> 15), P(POOL_Y) + ((P(POOL_RY) * sin_of(a)) >> 15));
    }
    stroke(STAVE, 16, 90);
    begin();
    arc(P(CX), P(IN_Y), P(IN_RX), P(IN_RY), FAR, FAR, 28, 1);
    stroke(STAVE, 18, 256);
    begin();
    ellipse(P(CX), P(POOL_Y), P(POOL_RX), P(POOL_RY), 48);
    solid(POOL);
    begin();
    arc(P(CX), P(POOL_Y), P(POOL_RX), P(POOL_RY), FAR, FAR, 28, 1);
    stroke(WATER, 18, 115);
    /* The light on the water: five rows, each as wide as the water is there, longer and brighter the nearer. */
    static const struct {
        int16_t y, half, scale, alpha;
    } rows[5] = { { P(105.5), 98, 216, 45 }, { P(108.5), 123, 264, 54 }, { P(112), 135, 320, 65 },
                  { P(116), 133, 384, 77 }, { P(120.5), 108, 456, 91 } };
    for (int r = 0; r < 5; r++) {
        begin();
        dashes(rows[r].y, CX - rows[r].half, CX + rows[r].half, rows[r].scale, 0xD45u + (uint32_t)r * 7919u,
               rows[r].y < P(119));
        stroke(GLINT, 18, rows[r].alpha);
    }
}

/* Its near half, in front of him: the rim's top, the wall below it with its staves, and a hoop. */
static void barrel_near(void)
{
    begin();
    arc(P(CX), P(OUT_Y), P(OUT_RX), P(OUT_RY), 0, FAR, 28, 1);
    for (int k = 28; k >= 0; k--) { /* back along the inside */
        const uint32_t a = (uint32_t)k * (FAR / 28u);
        jim_line_to(&path, P(CX) + ((P(IN_RX) * cos_of(a)) >> 15), P(IN_Y) + ((P(IN_RY) * sin_of(a)) >> 15));
    }
    jim_close(&path);
    solid(RIM_TOP);
    begin();
    arc(P(CX), P(OUT_Y), P(OUT_RX), P(OUT_RY), 0, FAR, 28, 1);
    jim_line_to(&path, P(CX - OUT_RX), P(ART_ROWS + 1));
    jim_line_to(&path, P(CX + OUT_RX), P(ART_ROWS + 1));
    jim_close(&path);
    solid(WALL);
    begin(); /* the staves: closer together toward the barrel's sides, each a seam across the rim and down the wall */
    for (int k = 1; k < 26; k++) {
        const uint32_t a = (uint32_t)k * (FAR / 26u);
        const int x = P(CX) + ((P(OUT_RX) * cos_of(a)) >> 15), y = P(OUT_Y) + ((P(OUT_RY) * sin_of(a)) >> 15);
        jim_move(&path, P(CX) + ((P(IN_RX) * cos_of(a)) >> 15), P(IN_Y) + ((P(IN_RY) * sin_of(a)) >> 15));
        jim_line_to(&path, x, y);
        jim_line_to(&path, x, P(ART_ROWS + 1));
    }
    stroke(STAVE, 16, 140);
    begin();
    arc(P(CX), P(OUT_Y), P(OUT_RX), P(OUT_RY), 0, FAR, 28, 1);
    stroke(RIM_LINE, 21, 230);
    begin();
    arc(P(CX), P(IN_Y), P(IN_RX), P(IN_RY), 0, FAR, 28, 1);
    stroke(STAVE, 18, 256);
    begin();
    arc(P(CX), P(OUT_Y + 8), P(OUT_RX), P(OUT_RY), 0, FAR, 28, 1);
    stroke(HOOP, 35, 256);
}

/* ---- The steam (the sound): wisps off the water, more of them and taller the louder it is; none in silence. Each a
 * slow wave rising, its points every 3 px on the wave and moving up with it (style 9); the upper part fainter. ---- */

static int wisp_x(int x0, int t, int scroll, int lambda)
{
    const int at = ((t - scroll) % lambda + lambda) % lambda;
    const uint32_t phase = (uint32_t)((at * 65536) / lambda) << 16;
    return x0 + (((P(1) + t / 22) * sin_of(phase)) >> 15);
}

static void steam(const hottub_picture *p, const pt *at, int n, int alpha)
{
    const int loud = p->loud > 256 ? 256 : p->loud < 0 ? 0 : (int)p->loud;
    const int many = loud < 6 ? 0 : (loud * n + 255) >> 8;
    const int stepping = P(5); /* a piece every 5 px up a wisp: its wave is 30 px long or more */
    for (int part = 0; part < 2 && many; part++) {
        begin();
        for (int w = 0; w < many; w++) {
            const uint32_t r = hash(0x57EAu + (uint32_t)at[w].x * 131u);
            const int base = at[w].y;
            const int tall = P(12) + (((P(74) * loud) >> 8) * (190 + (int)((r >> 4) & 63u))) / 256;
            const int from = part ? (tall * 11) / 20 : 0, to = part ? tall : (tall * 11) / 20 + P(1);
            const int lambda = P(30) + (int)((r >> 10) & 127u); /* the wave's length up the wisp */
            /* risen: about 6 px a second at full loudness (the rise is Q8 frames), its own start */
            const int scroll = (int)((p->rise / 117600u + ((r >> 17) & 1023u)) % (uint32_t)(lambda * stepping));
            const int x0 = at[w].x;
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
        stroke(STEAM, 21, part ? alpha / 2 : alpha);
    }
}

/* ---- The cat. ---- */

/* The head's edge, clockwise: the near ear from its outer root (8 points), the crown (2), the far ear (7), the
 * profile from the brow to the chin (12), the jaw back to the ear (8). He is turned half away: the muzzle stands out
 * past the brow, and the far eye sits behind the bridge of the nose. */
enum { EAR_NEAR = 0, CROWN = 8, EAR_FAR = 10, PROFILE = 17, JAW = 29, HEAD_N = 37 };
static const pt head[HEAD_N] = {
    Q(110.6, 50), Q(110, 38),   Q(110.4, 25),  Q(112.5, 15.5), Q(114, 15.5), Q(121, 20),     Q(131, 27),   Q(140, 34),
    Q(148, 32),   Q(155, 31),
    Q(160, 31),   Q(166, 22),   Q(173, 12.5),  Q(174.8, 12.2), Q(178, 19),   Q(180.4, 28),   Q(182.4, 36),
    Q(185.4, 43), Q(188.6, 49.5), Q(190.6, 55), Q(191.8, 62),  Q(192, 68),   Q(194.5, 74),   Q(197, 78.5), Q(197.7, 82.5),
    Q(196.6, 86.5), Q(195.2, 90.5), Q(191, 95.8), Q(185, 100.5),
    Q(172, 104),  Q(156, 105),  Q(140, 102),   Q(126, 96),     Q(116, 86),   Q(111.5, 75),   Q(110.4, 65), Q(110.5, 57),
};
/* Where his face turns into the side of his head: from the near ear's inner root down to the jaw. */
static const pt turn[6] = { Q(140, 34), Q(146, 48), Q(149, 62), Q(151, 78), Q(160, 96), Q(172, 104) };

static const pt neck[10] = { Q(118, 86), Q(111, 100), Q(100, 110), Q(86, 118), Q(86, 124),
                             Q(186, 124), Q(181, 117), Q(177, 110), Q(180, 100), Q(150, 96) };
static const pt under_jaw[8] = { Q(120, 92), Q(140, 102), Q(158, 105.5), Q(180, 102.5),
                                 Q(178, 109), Q(181, 117), Q(118, 117), Q(115, 104) };
static const pt nape[4] = { Q(117, 90), Q(111, 100), Q(100, 110), Q(87, 117) };
static const pt throat[3] = { Q(181, 102.5), Q(177.5, 110), Q(181, 116.5) };

static const pt in_ear_near[7] = { Q(115.5, 48), Q(113.2, 36), Q(113.8, 21.5), Q(121, 24.5),
                                   Q(129, 30.5), Q(135.5, 36.5), Q(126, 44.5) };
static const pt in_ear_far[6] = { Q(164.5, 31), Q(169, 22), Q(173.5, 16), Q(176.5, 23), Q(177.5, 32), Q(171, 34) };
static const pt ear_hair[5] = { Q(118, 46), Q(121.5, 44), Q(125, 42.5), Q(128.5, 41.5), Q(119.5, 38) };
static const pt ear_fold[3] = { Q(161, 31.5), Q(166, 27), Q(173.5, 14) };

static const pt socket[5] = { Q(170, 60.5), Q(176, 59.5), Q(180, 68), Q(177, 73), Q(172.5, 70) };
static const pt cheek[5] = { Q(154, 76), Q(166, 75), Q(174, 82), Q(172, 92), Q(162, 92) };
static const pt pad[6] = { Q(176.5, 81), Q(185, 79), Q(191, 85), Q(189.5, 92), Q(181, 94.5), Q(174.5, 89) };
static const pt brow_light[6] = { Q(152, 56), Q(160, 52.5), Q(169, 53), Q(174, 57), Q(165, 58), Q(156, 60.5) };
static const pt brow[4] = { Q(153, 57.5), Q(161, 54), Q(170, 55), Q(175, 58.5) };
static const pt under_eye[3] = { Q(160.5, 72.6), Q(166, 73.4), Q(171, 72.4) };

static const pt bridge[7] = { Q(175.5, 59.5), Q(183, 57), Q(186.4, 65), Q(189.8, 72),
                              Q(193.5, 77.3), Q(187.5, 79), Q(181.5, 71) };
static const pt bridge_far[4] = { Q(183, 57), Q(186.4, 65), Q(189.8, 72), Q(193.5, 77.3) };
static const pt bridge_near[3] = { Q(175.5, 60), Q(181.5, 71), Q(187, 79) };

static const pt nose[6] = { Q(187.2, 79), Q(192, 77.4), Q(196.6, 79.4), Q(195.6, 83), Q(192.6, 85.2), Q(189.2, 83.2) };
static const pt mouth[4] = { Q(192.2, 88.4), Q(189.4, 90.4), Q(185.5, 90.9), Q(182, 90.2) };
static const pt pores[5] = { Q(180.5, 84), Q(183.8, 84.6), Q(179.5, 86.8), Q(182.8, 87.6), Q(186, 87.8) };

/* His whiskers and the long hairs of his brows, at full length: each from its root, the first point. */
static const pt whiskers[8][4] = {
    { Q(181, 84.5), Q(166, 84), Q(150, 87), Q(135, 94) },    { Q(180, 87.5), Q(166, 91), Q(153, 98), Q(142, 108) },
    { Q(182, 90), Q(171, 97), Q(163, 105), Q(158, 113) },    { Q(196, 85.5), Q(203, 86.5), Q(210, 90), Q(210, 90) },
    { Q(195.8, 88), Q(202, 91.5), Q(207, 97), Q(207, 97) },  { Q(162, 55.5), Q(158, 48), Q(152, 43), Q(152, 43) },
    { Q(167, 55.5), Q(165, 48), Q(161, 42.5), Q(161, 42.5) }, { Q(189, 56), Q(192, 50), Q(196, 46), Q(196, 46) },
};
static const uint8_t whisker_points[8] = { 4, 4, 4, 3, 3, 3, 3, 3 };

/* All of the cat rises and sinks with his breath (E371): from here to the end of cat(), every point put on the path
 * is `lift` higher. */
#define jim_move(p, x, y) (jim_move)(p, x, (y) - lift)
#define jim_line_to(p, x, y) (jim_line_to)(p, x, (y) - lift)
#define jim_curve_to(p, x1, y1, x2, y2, x3, y3) (jim_curve_to)(p, x1, (y1) - lift, x2, (y2) - lift, x3, (y3) - lift)
#define ellipse(cx, cy, rx, ry, n) (ellipse)(cx, (cy) - lift, rx, ry, n)

/* An eye, between its corners (`outer`, `inner`). Wide open its upper lid stands `reach` above their line and the
 * lower lid hangs `drop` below; `open` (Q15) brings the upper lid down onto the lower. The eye is drawn wide open (the
 * iris, the pupil at `px`, `rx` by `ry`), then the lid over it in his face's tone, then the lids' lines. */
static void eye(pt outer, pt inner, int reach, int drop, int px, int rx, int ry, int open, jim_rgb565 iris)
{
    const int dx = inner.x - outer.x, dy = inner.y - outer.y;
    const pt a = { (int16_t)(outer.x + dx * 3 / 10), (int16_t)(outer.y + dy * 3 / 10) };  /* toward the outer corner */
    const pt b = { (int16_t)(outer.x + dx * 17 / 25), (int16_t)(outer.y + dy * 17 / 25) }; /* toward the inner */
    const int top_a = a.y - reach * 9 / 10, top_b = b.y - reach, low = drop + P(0.3);
    const int lid_a = a.y + low + (((top_a - a.y - low) * open) >> 15);
    const int lid_b = b.y + low + (((top_b - b.y - low) * open) >> 15);
    const pt whole[6] = { outer, { a.x, (int16_t)top_a }, { b.x, (int16_t)top_b }, inner,
                          { b.x, (int16_t)(b.y + low) }, { a.x, (int16_t)(a.y + low) } };
    if (open > 1200) {
        begin();
        closed(whole, 6);
        fill(iris);
        begin();
        ellipse(px, P(66.6), rx, ry, 10);
        fill(JIM_BLACK);
        if (open > 16384 && rx > P(1.5)) { /* the light in it, once it is more open than shut */
            begin();
            ellipse(px + P(1.1), P(65.2), P(0.7), P(0.7), 6);
            fill(WHITE);
        }
        /* The lid: from where it stands wide open (and a little above: the iris's edge is under it) down to where it
         * is now. */
        const pt cover[8] = { { (int16_t)(outer.x - P(1)), outer.y },
                              { a.x, (int16_t)(top_a - P(1.2)) },
                              { b.x, (int16_t)(top_b - P(1.2)) },
                              { (int16_t)(inner.x + P(1)), inner.y },
                              inner,
                              { b.x, (int16_t)lid_b },
                              { a.x, (int16_t)lid_a },
                              outer };
        begin();
        spline(cover, 4, 0, 0, 3, 1);
        jim_line_to(&path, inner.x, inner.y);
        spline(cover + 4, 4, 0, 0, 3, 0);
        jim_close(&path);
        fill(FACE);
        begin(); /* the lower lid */
        run(whole + 3, 3);
        jim_curve_to(&path, a.x - dx / 10, a.y + low, outer.x + dx / 12, outer.y + low / 2, outer.x, outer.y);
        stroke(INK, 19, 256);
    }
    const pt lid[4] = { { (int16_t)(outer.x - P(0.7)), (int16_t)(outer.y + P(0.2)) },
                        { a.x, (int16_t)(lid_a - P(0.4)) },
                        { b.x, (int16_t)(lid_b - P(0.4)) },
                        { (int16_t)(inner.x + P(0.6)), inner.y } };
    begin();
    run(lid, 4);
    stroke(INK, 27, 256);
    const int up = P(2.2) + ((P(1.2) * (32767 - open)) >> 15); /* the lid's fold: more lid shows as it comes down */
    const pt fold[3] = { { (int16_t)(lid[0].x - P(0.3)), (int16_t)(lid[0].y - up) },
                         { (int16_t)(lid[1].x - P(0.3)), (int16_t)(lid[1].y - up) },
                         { (int16_t)(lid[2].x - P(0.3)), (int16_t)(lid[2].y - up) } };
    begin();
    run(fold, 3);
    stroke(LIGHT, 16, 256);
}

static void cat(const hottub_picture *p)
{
    lift = p->breath;
    /* His neck and the top of his shoulders, in the shade of his head. */
    begin();
    closed(neck, COUNT(neck));
    solid(SIDE);
    begin();
    closed(under_jaw, COUNT(under_jaw));
    fill(SHADE);
    begin();
    run(nape, COUNT(nape));
    stroke(DIM, 18, 256);
    begin();
    run(throat, COUNT(throat));
    stroke(EDGE, 18, 180);

    /* His head in the face's tone, then the side turned from the light: the loop from the jaw round the near ear,
     * and back down where the face turns. */
    begin();
    closed(head, HEAD_N);
    solid(FACE);
    begin();
    spline(head, HEAD_N, 1, JAW, HEAD_N - JAW + CROWN - 1, 1);
    spline(turn, COUNT(turn), 0, 0, COUNT(turn) - 1, 0);
    jim_close(&path);
    solid(SIDE); /* plain (E370: a third of a shaded fill): its outside is under the edge's line, and where the face
                  * turns a thin line in its own tone shades it */
    begin();
    run(turn, COUNT(turn));
    stroke(SIDE, 19, 256);
    /* Inside the ears, dark; the hair across the near one; the far one's fold. */
    begin();
    closed(in_ear_near, COUNT(in_ear_near));
    closed(in_ear_far, COUNT(in_ear_far));
    fill(SHADE);
    begin();
    for (int k = 0; k < COUNT(ear_hair); k++) {
        jim_move(&path, ear_hair[k].x, ear_hair[k].y);
        jim_curve_to(&path, ear_hair[k].x + P(0.9), ear_hair[k].y - P(3), ear_hair[k].x + P(1.8), ear_hair[k].y - P(6.2),
                     ear_hair[k].x + P(2.6), ear_hair[k].y - P(9.5));
    }
    stroke(DIM, 16, 205);
    /* The hollows (the eye's socket against the nose, under the cheekbone), then the light (the whisker pad, the
     * brow over the near eye). */
    begin();
    closed(socket, COUNT(socket));
    closed(cheek, COUNT(cheek));
    fill(HOLLOW);
    begin();
    closed(pad, COUNT(pad));
    closed(brow_light, COUNT(brow_light));
    fill(LIGHT);

    /* The edge: dim behind, from the jaw round the near ear and over the crown; bright down the lit profile. */
    begin();
    spline(head, HEAD_N, 1, JAW + 3, HEAD_N - (JAW + 3) + EAR_FAR + 1, 1);
    stroke(DIM, 19, 256);
    begin();
    spline(head, HEAD_N, 1, JAW - 1, 4, 1);
    stroke(DIM, 18, 205);
    begin();
    spline(head, HEAD_N, 1, EAR_FAR + 1, JAW - 1 - (EAR_FAR + 1), 1);
    stroke(EDGE, 21, 256);
    begin();
    run(ear_fold, COUNT(ear_fold));
    stroke(DIM, 16, 230);

    /* His eyes. Lo-fi (orange) shuts them: none, wide open; all the way, shut. Resonance (green) is the green in
     * them, from grey. The far one first: the bridge of his nose stands in front of its corner. */
    const int lofi = p->lofi < 0 ? 0 : p->lofi, open_q15 = 32767 - lofi;
    const int g = p->resonance < 0 ? 0 : p->resonance;
    const jim_rgb565 iris = JIM_RGB((unsigned)(0x66 + (((0x1f - 0x66) * g) >> 15)),
                                    (unsigned)(0x74 + (((0xe3 - 0x74) * g) >> 15)),
                                    (unsigned)(0x8a + (((0x9a - 0x8a) * g) >> 15)));
    eye((pt)Q(185.6, 68.2), (pt)Q(190.9, 67.6), P(4.4), P(1.2), P(188.8), P(1.2), P(2.2), open_q15, iris);
    begin();
    closed(bridge, COUNT(bridge));
    fill(LIGHT);
    begin();
    run(bridge_far, COUNT(bridge_far));
    stroke(EDGE, 16, 205);
    begin();
    run(bridge_near, COUNT(bridge_near));
    stroke(FACE, 18, 256);
    eye((pt)Q(157.2, 67.9), (pt)Q(172.4, 68), P(5.4), P(2.4), P(166), P(2.1), P(2.9), open_q15, iris);
    begin();
    run(under_eye, COUNT(under_eye));
    stroke(SIDE, 18, 256);
    begin();
    run(brow, COUNT(brow));
    stroke(DIM, 16, 115);

    /* His nose and his mouth, level. */
    begin();
    closed(nose, COUNT(nose));
    fill(INK);
    stroke(EDGE, 13, 256);
    begin();
    jim_move(&path, P(192.6), P(85.2));
    jim_line_to(&path, P(192.2), P(88.4));
    run(mouth, COUNT(mouth));
    jim_move(&path, P(192.2), P(88.4));
    jim_line_to(&path, P(194.8), P(89.6));
    stroke(INK, 19, 256);
    begin();
    for (int k = 0; k < COUNT(pores); k++) {
        ellipse(pores[k].x, pores[k].y, P(0.55), P(0.55), 6);
    }
    fill(INK);

    /* His whiskers (blue): as long as the cutoff is open, from 0.3 to 1.3 of the table's. */
    const int reach = 77 + (((p->cutoff < 0 ? 0 : p->cutoff) * 256) >> 15);
    begin();
    for (int w = 0; w < 8; w++) {
        pt at[4];
        for (int k = 0; k < whisker_points[w]; k++) {
            at[k].x = (int16_t)(whiskers[w][0].x + (((whiskers[w][k].x - whiskers[w][0].x) * reach) >> 8));
            at[k].y = (int16_t)(whiskers[w][0].y + (((whiskers[w][k].y - whiskers[w][0].y) * reach) >> 8));
        }
        run(at, whisker_points[w]);
    }
    stroke(BLUE, 16, 256);
    lift = 0;
}

#undef jim_move
#undef jim_line_to
#undef jim_curve_to
#undef ellipse

/* The water round him: its line on his coat, his shape broken on it, and the ripples (white): up to four with the
 * detune, none at none, going out from his neck while it sounds. Their near halves: the far are behind him. */
static void water(const hottub_picture *p)
{
    begin();
    jim_move(&path, P(86), P(WATER_Y));
    jim_curve_to(&path, P(104), P(WATER_Y + 2.5), P(168), P(WATER_Y + 2.5), P(188), P(WATER_Y));
    stroke(WATER, 24, 256);
    begin();
    dashes(P(120.3), 100, 178, 150, 0xCA7u, 0);
    stroke(FACE, 22, 230);
    begin();
    dashes(P(123), 110, 168, 150, 0xCA8u, 0);
    stroke(FACE, 22, 150);

    if (p->detune < 330) {
        return;
    }
    const int many = 1 + ((p->detune * 3 + 16384) >> 15);
    const int strength = 77 + ((p->detune * 153) >> 15);
    for (int k = 0; k < many; k++) {
        const uint32_t t = ((((p->rise >> 8) * 3u) >> 3) + (uint32_t)k * (65536u / (uint32_t)many)) & 0xFFFFu; /* Q16 */
        const int rx = P(54) + (int)((P(62) * t) >> 16), ry = (rx * 19) >> 8;
        const int born = t < 8192u ? (int)(t >> 5) : 256, dying = (int)((65536u - t) >> 7);
        const int alpha = (strength * (born < dying ? born : dying > 256 ? 256 : dying)) >> 8;
        if (alpha < 8) {
            continue;
        }
        begin();
        arc(P(NECK_X), P(WATER_Y + 1), rx, ry, 0xF8000000u, FAR + 0x10000000u, 24, 1);
        stroke(WHITE, 18, alpha);
    }
}

void hottub_draw_picture(const hottub_picture *p, const struct jim_canvas *canvas)
{
    static const pt behind[4] = { Q(228, 108), Q(70, 106), Q(262, 104), Q(38, 104) };
    static const pt before[3] = { Q(214, 122), Q(52, 120), Q(246, 121) };
    if (canvas->y0 >= ART_ROWS) {
        return;
    }
    jim_canvas art = *canvas; /* the art owns rows 0-135; the bar is below */
    if (art.y0 + art.height > ART_ROWS) {
        art.height = ART_ROWS - art.y0;
    }
    cv = &art;
    barrel_far();
    steam(p, behind, COUNT(behind), 90);
    cat(p);
    water(p);
    barrel_near();
    steam(p, before, COUNT(before), 140);
}
