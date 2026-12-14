/*
 * Gears' screen: a clock movement floating on black, seen isometric, its gears solid as Bricks' bricks are (jim/iso.h):
 * their tops a faded tint of their colour, brighter as it sounds, their walls lit from the left (docs/further-reading/plans/engine-series.md, the owner's chosen mockup in tools/mockups/engines.html). Each encoder
 * owns a part in its colour (E176, the owner, 2026-12-07, as the mockup); turning one changes only its part (E177:
 * nothing dims):
 *   blue    shape: the driver, every gear's teeth the oscillator's wave (sine, saw, square, pulse); shift: sub, a big
 *           ring under the movement
 *   green   cutoff: how many gears the driver turns (1-6); shift: resonance, how filled the green gears' tops are
 *           (empty at none; the owner, 2026-12-12). The blue driver is always filled
 *   white   detune: the train pulled out of line, a zig-zag (no ghost: the owner, 2026-12-12)
 *   orange  grind: a ring round the driver's hub, and sparks where teeth meet: more, longer and white-hot as it rises
 *           (the owner, 2026-12-12)
 * The gears turn with the sound: process() turns the driver as loud as the voices are, the rest follow. Kept simple
 * (E175, E176, the owner: "the simplified look kinda looks better"): thick lines, three spokes, plain tinted walls,
 * two rings, a few sparks, so the picture draws in one refresh, 60 a second.
 *
 * Fixed point throughout: the plane and the screen in JIM_SUB units (1/16 pixel), turns of a circle as 32-bit
 * phases (2^32 a turn, the sine table's), the train's angles in 1/65536 of a turn. Called once per strip of the
 * screen (20 rows on the unit) with a 4 KB stack: a gear whose box misses the strip costs only its placing, and one
 * ring of points (448 bytes) is the biggest thing on the stack.
 */
#include "screen.h"

#include "jim/dsp/osc_sine.h"
#include "jim/gfx.h"
#include "jim/iso.h"
#include "jim/path.h"

#define PX(v) ((v) * JIM_SUB)
#define ART_ROWS 136   /* the bottom bar's rule is row 136 */
#define CENTRE_X PX(160) /* the art's middle: the camera's point is drawn here */
#define CENTRE_Y PX(68)
#define MARGIN PX(10)    /* the camera keeps this much round the gears */
#define ZOOM_MAX 512     /* 2x, Q8 */
#define PER_TOOTH 6
#define MAX_TEETH 14
#define RING (MAX_TEETH * PER_TOOTH)
#define TRAIN 7 /* the driver and up to six followers */

/* Line tints of the encoder colours (brighter for thin lines on black, the mockup's), the walls' grey. */
#define BLUE JIM_RGB(0x5b, 0x8d, 0xff)
#define GREEN JIM_RGB(0x1f, 0xe3, 0x9a)
#define WHITE JIM_RGB(0xee, 0xee, 0xee)
#define ORANGE JIM_RGB(0xff, 0xa6, 0x00)

/* Which encoder owns each part: blue the shape (the driver, whose teeth are the wave) and, with shift, the sub (the
 * ring underneath); green the cutoff (the followers) and, with shift, the resonance (their tops' fill); white the
 * detune (the train out of line); orange the grind (the hub's ring, the sparks). */
#define PART_DRIVER GEARS_PART_BLUE
#define PART_SUB GEARS_PART_BLUE
#define PART_TRAIN GEARS_PART_GREEN
#define PART_GRIND GEARS_PART_ORANGE

/* Widths, JIM_SUB units. */
/* E176 (the owner): thicker across the board, about 1.4x */
#define EDGE 20  /* 1.25 px */
#define ONE 22   /* 1.4 px */
#define AXLE 26  /* 1.6 px */
#define RIM 30   /* 1.9 px */
/* The light on a gear, of 256, as Bricks' (jim/iso.h): its top a faded tint of its colour, brighter as it sounds; the
 * walls facing left 5/8 of that, those facing right 3/8 (0.375 was the depth seen on the OP-1's screen, E176). */
#define TOP_STILL 104
#define TOP_MORE 72
/* The walls (the owner, 2026-12-12: the depth was too faint to see): their own light, not the top's share of it, so
 * the extrusion reads clearly as solid: the lit side brighter than the top, the shaded side about as bright. */
#define WALL_LIT 176
#define WALL_SHADE 104

typedef struct gear {
    int x, y;          /* the axle on the plane */
    int radius, depth; /* to the teeth's roots, and how far they stand out */
    int height;        /* the extrusion */
    int teeth;
    int32_t angle;     /* 1/65536 turn, continuous (it may pass a turn) */
    uint8_t part;
    int alpha;         /* 0..256: the last of the train fades in as the cutoff rises (E178) */
} gear;

/* The sine table read without interpolating: 1/512 of a turn is a quarter pixel at these radii. */
static int sin_of(uint32_t turn)
{
    return jim_sine_table[turn >> JIM_SINE_INDEX_SHIFT];
}

static int cos_of(uint32_t turn)
{
    return sin_of(turn + 0x40000000u);
}

/* The camera this picture is drawn with (main loop only, one picture at a time, as ring). */
static gears_camera view = { 256, 0, 0 };

/* A length on the plane as the camera shows it. */
static int zoomed(int v)
{
    return (v * view.zoom) >> 8;
}

/* Isometric, the plane flat: x runs down-right, y down-left, z up; then the camera. */
static jim_point project(int x, int y, int z)
{
    const int sx = x - y - view.x, sy = ((x + y) >> 1) - z - view.y;
    return (jim_point){ (int16_t)(CENTRE_X + zoomed(sx)), (int16_t)(CENTRE_Y + zoomed(sy)) };
}

/* A line's width as the camera shows it: half the zoom's change, so thin lines stay thin far out and grow in. */
static int widened(int width)
{
    return (width * (256 + view.zoom)) >> 9;
}

static jim_rgb565 dimmed(jim_rgb565 colour, int dim)
{
    jim_rgb565 c = JIM_BLACK;
    jim_blend(&c, colour, dim);
    return c;
}

/* A tooth's height at phase `ph` through it, 0..Q15_MAX: the oscillator's wave, as the shape morphs it. */
static int tooth(const gears_picture *p, uint32_t ph)
{
    const int saw = (int)(ph >> 17);
    const int tri = (int)((ph < 0x80000000u ? ph : ~ph) >> 16); /* up, then down */
    switch (p->span) {
    case 0: {
        const int sine = 16384 + (sin_of(ph) >> 1);
        return sine + (((tri - sine) * p->morph) >> 15);
    }
    case 1: return tri + (((saw - tri) * p->morph) >> 15);
    case 2: return saw + ((((ph < 0x80000000u ? Q15_MAX : 0) - saw) * p->morph) >> 15);
    default: return ph < p->width ? Q15_MAX : 0;
    }
}

static uint32_t step_of(int n)
{
    return 0xFFFFFFFFu / (uint32_t)n + 1u;
}

/* Where in a tooth its PER_TOOTH points sit (32-bit phases, a tooth 2^32): evenly, but for the square and the
 * pulse, at their edges, so a narrow tooth is never missed. */
static void tooth_points(const gears_picture *p, uint32_t *at)
{
    if (p->span < 3) {
        for (int j = 0; j < PER_TOOTH; j++) {
            at[j] = (uint32_t)j * step_of(PER_TOOTH);
        }
        return;
    }
    const uint32_t w = p->width, edge = 1u << 26; /* 1/64 of a tooth either side of an edge */
    at[0] = 0;
    at[1] = w >> 1;
    at[2] = w - edge;
    at[3] = w;
    at[4] = w + ((0u - w) >> 1);
    at[5] = 0u - edge;
}

/* The gear's outline at height z, on the screen. Returns the point count. E177: the points are fixed to the gear and
 * turn with it, each tooth sampled at the same places every frame; sampled at fixed angles as the gear turned under
 * them, a square or pulse tooth's points fell on and off it, and teeth flashed in and out. */
static int outline(const gears_picture *p, const gear *g, int32_t angle, int z, jim_point *ring)
{
    const int n = g->teeth * PER_TOOTH;
    const uint32_t tooth_turn = step_of(g->teeth), turn = (uint32_t)angle << 16;
    uint32_t at[PER_TOOTH], along[PER_TOOTH];
    tooth_points(p, at);
    for (int j = 0; j < PER_TOOTH; j++) {
        along[j] = at[j] / (uint32_t)g->teeth; /* the point's angle within its tooth */
    }
    int r[PER_TOOTH];
    for (int j = 0; j < PER_TOOTH; j++) {
        r[j] = g->radius + ((tooth(p, at[j]) * g->depth) >> 15);
    }
    for (int t = 0, k = 0; t < g->teeth; t++) {
        for (int j = 0; j < PER_TOOTH; j++, k++) {
            const uint32_t a = (uint32_t)t * tooth_turn + along[j] - turn;
            ring[k] = project(g->x + ((r[j] * cos_of(a)) >> 15), g->y + ((r[j] * sin_of(a)) >> 15), z);
        }
    }
    return n;
}

/* Points as a path (jim/path.h): stroked at `width` (JIM_SUB units), or filled when width is 0. Main loop only: one
 * buffer of words for every path the picture draws. */
static void trace(const jim_canvas *c, const jim_point *pts, int n, int closed, int width, jim_rgb565 colour, int alpha)
{
    jim_path path;
    jim_path_begin(&path, 0, 0); /* the library's words: one path at a time */
    jim_move(&path, pts[0].x, pts[0].y);
    for (int k = 1; k < n; k++) {
        jim_line_to(&path, pts[k].x, pts[k].y);
    }
    if (closed) {
        jim_close(&path);
    }
    if (!width) {
        jim_fill_path(c, &path, colour, alpha);
        return;
    }
    jim_style style = JIM_STYLE(colour);
    style.width = widened(width);
    style.alpha = alpha;
    style.join = JIM_JOIN_MITER;
    jim_stroke(c, &path, &style);
}

#define CIRCLE_MAX 48

/* A circle on the plane at height z, as `n` segments (at most CIRCLE_MAX); nothing if it misses the canvas's rows. */
static void circle(const jim_canvas *c, int x, int y, int r, int z, int n, int width, jim_rgb565 colour, int alpha)
{
    const jim_point centre = project(x, y, z);
    const int reach = ((zoomed(r) * 46341) >> 16) + widened(width); /* the ellipse's half height: r / sqrt 2 */
    if (!jim_canvas_rows(c, (centre.y - reach) >> 4, ((centre.y + reach) >> 4) + 1)) {
        return;
    }
    static jim_point points[CIRCLE_MAX]; /* not on the stack (E170, as ring) */
    const uint32_t step = step_of(n);
    for (int k = 0; k < n; k++) {
        const uint32_t a = (uint32_t)k * step;
        points[k] = project(x + ((r * cos_of(a)) >> 15), y + ((r * sin_of(a)) >> 15), z);
    }
    trace(c, points, n, 1, width, colour, alpha);
}

/* A segment, if it can touch the canvas's rows (a cheaper test than a call). */
static void segment(const jim_canvas *c, jim_point a, jim_point b, int width, jim_rgb565 colour, int alpha)
{
    const int top = c->y0 * JIM_SUB - width, bottom = (c->y0 + c->height) * JIM_SUB + width;
    if ((a.y < top && b.y < top) || (a.y >= bottom && b.y >= bottom)) {
        return;
    }
    const jim_point two[2] = { a, b };
    trace(c, two, 2, 0, width, colour, alpha);
}

/* Whether a gear (its teeth, its height, `margin` round it) can touch the canvas's rows. */
static int in_rows(const jim_canvas *c, const gear *g, int margin)
{
    const jim_point centre = project(g->x, g->y, 0);
    const int reach = ((zoomed(g->radius + g->depth + margin) * 46341) >> 16) + PX(2); /* the ellipse's half height */
    return jim_canvas_rows(c, (centre.y - reach - zoomed(g->height)) >> 4, ((centre.y + reach) >> 4) + 2);
}

static jim_rgb565 colour_of(uint8_t part)
{
    switch (part) {
    case GEARS_PART_BLUE: return BLUE;
    case GEARS_PART_GREEN: return GREEN;
    case GEARS_PART_WHITE: return WHITE;
    default: return ORANGE;
    }
}

/* A wall under a facing edge from a to b (on the screen, b left of a): each pixel column whose centre is in [b, a)
 * filled from the edge down `h`: the side of the extrusion, exactly, drawn once. */
static void wall(const jim_canvas *c, jim_point a, jim_point b, int h, jim_rgb565 colour)
{
    const int top = (a.y < b.y ? a.y : b.y) >> 4, bottom = ((a.y > b.y ? a.y : b.y) + h) >> 4;
    if (!jim_canvas_rows(c, top, bottom + 1)) {
        return;
    }
    int x0 = (b.x - JIM_SUB / 2 + JIM_SUB - 1) >> 4, x1 = (a.x - JIM_SUB / 2 + JIM_SUB - 1) >> 4;
    x0 = x0 < c->x0 ? c->x0 : x0;
    x1 = x1 > c->x0 + c->width ? c->x0 + c->width : x1;
    if (x0 >= x1) {
        return;
    }
    const int32_t slope = ((int32_t)(a.y - b.y) << 12) / (a.x - b.x); /* the top edge's y a unit of x, Q12 */
    int32_t y = ((int32_t)b.y << 12) + slope * (x0 * JIM_SUB + JIM_SUB / 2 - b.x);
    const int r_lo = c->y0, r_hi = c->y0 + c->height;
    int run = x0, run_r0 = 0, run_r1 = 0; /* columns covering the same rows: one fill (E180) */
    for (int x = x0; x < x1; x++, y += slope * JIM_SUB) {
        const int edge = (int)(y >> 12);
        int r0 = (edge - JIM_SUB / 2 + JIM_SUB - 1) >> 4, r1 = (edge + h - JIM_SUB / 2 + JIM_SUB - 1) >> 4;
        r0 = r0 < r_lo ? r_lo : r0;
        r1 = r1 > r_hi ? r_hi : r1;
        if (c->list) { /* written down, not drawn (jim/gfx.h, jim_list) */
            if (x > run && (r0 != run_r0 || r1 != run_r1)) {
                jim_fill(c, run, run_r0, x, run_r1, colour);
                run = x;
            }
            run_r0 = r0;
            run_r1 = r1;
            if (x + 1 == x1) {
                jim_fill(c, run, run_r0, x1, run_r1, colour);
            }
            continue;
        }
        jim_rgb565 *pixel = c->pixels + (r0 - c->y0) * c->stride + (x - c->x0);
        for (int r = r0; r < r1; r++, pixel += c->stride) {
            *pixel = colour;
        }
    }
}

/* A gear's walls. Every gear's walls go before any top (the owner, 2026-12-12: drawn whole, one gear covered the
 * other's teeth where they meet): the gears are one height, so the tops share a plane nothing is above. */
static void draw_walls(const jim_canvas *c, const gears_picture *p, const gear *g, jim_point *ring)
{
    const int h = g->height, a = g->alpha;
    const jim_rgb565 col = colour_of(g->part);
    const int n = outline(p, g, g->angle, h, ring);
    /* The walls, faded tints of the gear's colour: a wall faces us where the outline runs left on screen, and is lit
     * where it faces left (its top edge falls to the right). The top, drawn after, hides the rest. No edge lines on
     * them (E175, E176). */
    const jim_rgb565 lit = dimmed(col, (WALL_LIT * a) >> 8), shade = dimmed(col, (WALL_SHADE * a) >> 8);
    const int drop = zoomed(h); /* the wall's height on the screen */
    for (int k = 0; k < n; k++) {
        const int kn = k + 1 == n ? 0 : k + 1;
        if (ring[kn].x < ring[k].x) {
            wall(c, ring[k], ring[kn], drop, ring[kn].y < ring[k].y ? lit : shade);
        }
    }
}

static void draw_top(const jim_canvas *c, const gears_picture *p, const gear *g, jim_point *ring)
{
    const int h = g->height, a = g->alpha;
    const jim_rgb565 col = colour_of(g->part);
    const int n = outline(p, g, g->angle, h, ring);
    int glow = ((TOP_STILL + ((p->heard * TOP_MORE) >> 15)) * a) >> 8;
    if (g->part == PART_TRAIN) { /* the resonance fills the green tops: none, black; full, brighter than the driver */
        glow = (((glow * 3) >> 1) * p->resonance) >> 15;
    }
    const uint32_t turn = (uint32_t)g->angle << 16;
    /* The top: the brightest tint, its rim in the part's colour. Opaque, the rim covers the top's edge: a solid fill,
     * without the edge's shading (E180: a quarter of the frame's time went on the tops' edges, unseen under the rims). */
    if (a >= 256) {
        jim_path top;
        jim_path_begin(&top, 0, 0);
        jim_move(&top, ring[0].x, ring[0].y);
        for (int k = 1; k < n; k++) {
            jim_line_to(&top, ring[k].x, ring[k].y);
        }
        jim_close(&top);
        jim_fill_path_solid(c, &top, dimmed(col, glow));
    } else {
        trace(c, ring, n, 1, 0, JIM_BLACK, a); /* fading in: what is behind goes, then its own light comes */
        trace(c, ring, n, 1, 0, dimmed(col, (glow << 8) / a), a);
    }
    trace(c, ring, n, 1, RIM, col, a);
    /* The face: a hub ring, three spokes, the axle. */
    const int hub = (g->radius * 19005) >> 15, axle = (g->radius * 5243) >> 15; /* 0.58, 0.16 */
    circle(c, g->x, g->y, hub, h, 16, ONE, col, (230 * a) >> 8);

    for (int s = 0; s < 3; s++) {
        const uint32_t at = (uint32_t)s * step_of(3) - turn;
        const jim_point in = project(g->x + ((axle * cos_of(at)) >> 15), g->y + ((axle * sin_of(at)) >> 15), h);
        const jim_point out = project(g->x + ((hub * cos_of(at)) >> 15), g->y + ((hub * sin_of(at)) >> 15), h);
        segment(c, in, out, EDGE, col, (205 * a) >> 8);
    }
    circle(c, g->x, g->y, axle, h, 8, AXLE, col, a);
    /* Grind: an orange ring round the driver's hub. */
    if (g->part == PART_DRIVER && p->grind > 1638) {
        const int strength = (p->grind * 205) >> 15; /* 0.8 x: quieter (the owner, 2026-12-07) */
        circle(c, g->x, g->y, (g->radius * 24248) >> 15, h, 20, ONE, colour_of(PART_GRIND),
               strength > 256 ? 256 : strength);
    }
}

/* asin of s (Q15, |s| <= 0.85) as a 32-bit phase: s + s^3/6 + 3 s^5/40, radians, then turns. */
static uint32_t arcsine(int s)
{
    const int s2 = (s * s) >> 15, s3 = (s2 * s) >> 15, s5 = (s3 * s2) >> 15;
    const int radians = s + s3 / 6 + (s5 * 3) / 40;
    return (uint32_t)(radians * 20861); /* 2^32 / 2 pi / 2^15 */
}

int gears_picture_count(const gears_picture *p)
{
    return 2 + ((p->cutoff * 5 + 16384) >> 15);
}

/* The train: the driver, then a gear per step of the cutoff, each smaller, zig-zagging off the line with the
 * detune. The cutoff runs from one follower to six; the last one shown fades in over its step, 0 to full,
 * then the next begins (E178, the owner). Returns how many. */
static int place(const gears_picture *p, gear *train)
{
    static const int8_t jitter[TRAIN] = { 3, -5, 7, -2, 4, -6, 1 }; /* sixteenths, -0.5..0.5 */
    const int32_t followers = 32768 + p->cutoff * 5; /* Q15: 1..6 */
    const int count = (int)((followers + 32767) >> 15), part = (int)(followers & 32767);
    train[0] = (gear){ 0, 0, PX(30), PX(8), PX(12), 14, p->spin, PART_DRIVER, 256 }; /* deeper (2026-12-12) */
    int across = 0;
    const int tri_weight = p->span == 0 ? p->morph : p->span == 1 ? 32768 - p->morph : 0; /* how triangular the teeth */
    for (int k = 1; k <= count; k++) {
        const gear *a = &train[k - 1];
        gear *b = &train[k];
        int radius = (a->radius * 189) >> 8; /* 0.74 */
        radius = radius < PX(9) ? PX(9) : radius;
        int teeth = (radius * 10 + 176) / 352; /* a tooth to 2.2 pixels of radius */
        teeth = teeth < 7 ? 7 : teeth;
        int depth = (radius * 225) >> 10; /* 0.22 */
        depth = depth < 56 ? 56 : depth;  /* 3.5 px */
        const int dist = a->radius + radius + ((a->depth + depth) >> 1) + PX(1) / 2; /* the teeth half in: interleaved */
        /* The detune pulls each off the line, alternately, and a little at random: a zig-zag (E178; the owner,
         * 2026-12-12: the detune's, not the envelope's). */
        const int off = (((k & 1) ? 1 : -1) * p->detune * PX(28) + jitter[k - 1] * p->detune * 10) >> 15;
        int s = ((off - across) << 15) / dist;
        s = s > 27853 ? 27853 : s < -27853 ? -27853 : s; /* 0.85 */
        const uint32_t bend = arcsine(s);
        const uint32_t theta = bend - 0x20000000u; /* the train runs to the screen's right: -1/8 turn on the plane */
        across += (dist * sin_of(bend)) >> 15;
        const int32_t t16 = (int32_t)theta >> 16;
        /* Meshed: at the contact, b's phase through its tooth is minus a's, so a tip meets a root, for a sine, a
         * saw or a square; a triangle is its own mirror, so there it is half a tooth on (the owner, 2026-12-12:
         * tip met tip and the driver sat on the first gear). */
        const int32_t angle = -((t16 + a->angle) * a->teeth) / teeth - t16 - 32768 + ((tri_weight * (32768 / teeth)) >> 15);
        *b = (gear){ a->x + ((dist * cos_of(theta)) >> 15), a->y + ((dist * sin_of(theta)) >> 15), radius, depth,
                     PX(12), teeth, angle, PART_TRAIN, k == count && part ? part >> 7 : 256 };
    }
    return count + 1;
}

static uint32_t hash(uint32_t x)
{
    x *= 0x9E3779B1u;
    x ^= x >> 15;
    x *= 0x85EBCA77u;
    x ^= x >> 13;
    return x;
}

gears_camera gears_picture_aim(const gears_picture *p)
{
    static gear train[TRAIN]; /* not on the stack (E170): main loop only */
    const int count = place(p, train);
    int left = 0x7FFFFFFF, right = -0x7FFFFFFF, top = 0x7FFFFFFF, bottom = -0x7FFFFFFF;
    for (int i = 0; i < count; i++) { /* each gear's box on the screen, unzoomed: its ellipse, and its height above */
        const gear *g = &train[i];
        const int r = g->radius + g->depth, sx = g->x - g->y, sy = (g->x + g->y) >> 1;
        const int half_w = (r * 46341) >> 15, half_h = (r * 46341) >> 16; /* r sqrt 2, r / sqrt 2 */
        const int up = g->height;
        left = sx - half_w < left ? sx - half_w : left;
        right = sx + half_w > right ? sx + half_w : right;
        top = sy - half_h - up < top ? sy - half_h - up : top;
        bottom = sy + half_h > bottom ? sy + half_h : bottom;
    }
    const int32_t fit_w = ((int32_t)(PX(GEARS_ART_W) - 2 * MARGIN) << 8) / (right - left);
    const int32_t fit_h = ((int32_t)(PX(GEARS_ART_ROWS) - 2 * MARGIN) << 8) / (bottom - top);
    const int32_t zoom = fit_w < fit_h ? fit_w : fit_h;
    return (gears_camera){ zoom > ZOOM_MAX ? ZOOM_MAX : zoom, (left + right) >> 1, (top + bottom) >> 1 };
}

void gears_draw_picture(const gears_picture *p, const struct jim_canvas *canvas)
{
    if (canvas->y0 >= ART_ROWS) {
        return;
    }
    jim_canvas art = *canvas; /* the art owns rows 0-135; the bar is below */
    if (art.y0 + art.height > ART_ROWS) {
        art.height = ART_ROWS - art.y0;
    }
    const jim_canvas *c = &art;
    view = p->camera.zoom ? p->camera : gears_picture_aim(p);
    static gear train[TRAIN]; /* not on the stack (E170, as ring) */
    const int count = place(p, train);
    static jim_point ring[RING]; /* not on the stack: draw() runs in the present, on the unit's 4 KB stack shared with
                                  * the audio interrupt (E170); main loop only, one picture at a time */

    /* The sub: a big ring under the movement. */
    if (p->sub > 1638) {
        circle(c, 0, 0, PX(60), -PX(6), 32, ONE, colour_of(PART_SUB),
               64 + ((p->sub * 102) >> 15));
    }
    /* The gears, back to front. */
    static int order[TRAIN];
    for (int i = 0; i < count; i++) {
        int k = i;
        while (k > 0 && train[order[k - 1]].x + train[order[k - 1]].y > train[i].x + train[i].y) {
            order[k] = order[k - 1];
            k--;
        }
        order[k] = i;
    }
    for (int i = 0; i < count; i++) {
        const gear *g = &train[order[i]];
        if (g->alpha < 3 || !in_rows(c, g, 0)) {
            continue;
        }
        draw_walls(c, p, g, ring);
    }
    for (int i = 0; i < count; i++) {
        const gear *g = &train[order[i]];
        if (g->alpha < 3 || !in_rows(c, g, 0)) {
            continue;
        }
        draw_top(c, p, g, ring);
    }
    /* Grind: sparks where teeth meet, flying up and out while the sound is heard (E178: not when silent), more and
     * longer as it rises and as it sounds louder, each orange with a white-hot core (the owner, 2026-12-12: more
     * pronounced). */
    if (p->grind > GEARS_SPARKS && p->heard > 160) {
        const int heat = (p->grind * (16384 + (p->heard >> 1))) >> 15; /* the grind, louder when heard loud */
        const int sparks = 2 + ((heat * 7) >> 15);                      /* 2..9 a contact */
        for (int k = 1; k < count; k++) {
            const gear *a = &train[k - 1], *b = &train[k];
            const int t = (a->radius << 8) / (a->radius + b->radius);
            const jim_point m = project(a->x + (((b->x - a->x) * t) >> 8), a->y + (((b->y - a->y) * t) >> 8),
                                        b->height + PX(1));
            const int reach = zoomed(PX(3) + ((PX(14) * heat) >> 15));
            if (!jim_canvas_rows(c, ((m.y - reach) >> 4) - 2, (m.y >> 4) + 4)) {
                continue;
            }
            for (int s = 0; s < sparks; s++) {
                const uint32_t r = hash(p->frame * 977u + (uint32_t)k * 131u + (uint32_t)s * 7919u);
                const uint32_t direction = 0xC0000000u + ((r & 0xFFFFu) - 32768u) * 45000u; /* up, +-0.34 turn */
                const int length = (reach * (int)(8192 + ((r >> 17) & 0x5FFF))) >> 15; /* a quarter to all of it */
                const int dx = cos_of(direction), dy = sin_of(direction);
                const int from_at = zoomed(PX(1));
                const jim_point from = { (int16_t)(m.x + ((dx * from_at) >> 15)), (int16_t)(m.y + ((dy * from_at) >> 15)) };
                const jim_point to = { (int16_t)(m.x + ((dx * length) >> 15)), (int16_t)(m.y + ((dy * length) >> 15)) };
                const jim_point core = { (int16_t)(m.x + ((dx * (length >> 1)) >> 15)),
                                         (int16_t)(m.y + ((dy * (length >> 1)) >> 15)) };
                segment(c, from, to, RIM, colour_of(PART_GRIND), b->alpha);
                segment(c, from, core, ONE, JIM_RGB(0xff, 0xf0, 0xc0), b->alpha);
            }
        }
    }
}

uint32_t gears_picture_key(const gears_picture *p)
{
    const uint32_t fields[] = { p->span, (uint32_t)p->morph, p->width, (uint32_t)p->cutoff, (uint32_t)p->detune,
                                (uint32_t)p->grind, (uint32_t)p->sub, (uint32_t)p->resonance, p->turning };
    uint32_t key = 2166136261u; /* FNV-1a over the words */
    for (unsigned i = 0; i < sizeof fields / sizeof fields[0]; i++) {
        key = (key ^ fields[i]) * 16777619u;
    }
    return key;
}
