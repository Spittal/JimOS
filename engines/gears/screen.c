/*
 * Gears' screen: a clock movement floating on black, seen isometric, its gears extruded with dark grey walls
 * (docs/plans/engine-series.md, the owner's chosen mockup in tools/mockups/engines.html). Each encoder owns a part in
 * its colour, and while one turns the others dim:
 *   blue    cutoff: how many gears the driver turns (1-6); shift: grind, a ring round the driver's hub and sparks
 *           where teeth meet
 *   green   resonance: rings round the last gear; shift: grind after the filter (named)
 *   white   shape: the driver, every gear's teeth the oscillator's wave (sine, saw, square, pulse); shift: the
 *           filter envelope
 *   orange  sub: a big ring under the movement; shift: detune, the train pulled out of line, and a ghost of the
 *           driver slipped round and lifted off it
 * The gears turn with the sound: process() turns the driver as loud as the voices are, the rest follow.
 *
 * Fixed point throughout: the plane and the screen in JIM_SUB units (1/16 pixel), turns of a circle as 32-bit
 * phases (2^32 a turn, the sine table's), the train's angles in 1/65536 of a turn. Called once per strip of the
 * screen (20 rows on the unit) with a 4 KB stack: a gear whose box misses the strip costs only its placing, and one
 * ring of points (448 bytes) is the biggest thing on the stack.
 */
#include "screen.h"

#include "jim/dsp/osc_sine.h"
#include "jim/gfx.h"
#include "jim/path.h"

#define PX(v) ((v) * JIM_SUB)
#define ART_ROWS 136   /* the bottom bar's rule is row 136 */
#define CENTRE_X PX(58) /* where the driver's axle is on screen */
#define CENTRE_Y PX(72)
#define PER_TOOTH 6
#define MAX_TEETH 14
#define RING (MAX_TEETH * PER_TOOTH)
#define TRAIN 7 /* the driver and up to six followers */
#define DIM 72  /* 0.28: a part not being turned, while another is */

/* Line tints of the encoder colours (brighter for thin lines on black, the mockup's), the walls' grey. */
#define BLUE JIM_RGB(0x5b, 0x8d, 0xff)
#define GREEN JIM_RGB(0x1f, 0xe3, 0x9a)
#define WHITE JIM_RGB(0xee, 0xee, 0xee)
#define ORANGE JIM_RGB(0xff, 0xa6, 0x00)
#define FACE JIM_RGB(0x2c, 0x2c, 0x2c)

/* Which encoder owns each part (the owner, 2026-12-06): blue the cutoff (the followers) and, with shift, the grind
 * (the hub's ring, the sparks); green the resonance (the rings); white the shape (the driver, whose teeth lead);
 * orange the sub (the ring underneath) and, with shift, the detune (the train out of line, the ghost). */
#define PART_TRAIN GEARS_PART_BLUE
#define PART_GRIND GEARS_PART_BLUE
#define PART_RINGS GEARS_PART_GREEN
#define PART_DRIVER GEARS_PART_WHITE
#define PART_SUB GEARS_PART_ORANGE
#define PART_DETUNE GEARS_PART_ORANGE

/* Widths, JIM_SUB units. */
#define THIN 13  /* 0.8 px */
#define EDGE 14  /* 0.9 px */
#define ONE 16
#define AXLE 18  /* 1.1 px */
#define RIM 22   /* 1.4 px */
#define BOLD 26  /* 1.6 px */

typedef struct gear {
    int x, y;          /* the axle on the plane */
    int radius, depth; /* to the teeth's roots, and how far they stand out */
    int height;        /* the extrusion */
    int teeth;
    int32_t angle;     /* 1/65536 turn, continuous (it may pass a turn) */
    uint8_t part;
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

/* Isometric, the plane flat: x runs down-right, y down-left, z up. */
static jim_point project(int x, int y, int z)
{
    return (jim_point){ (int16_t)(CENTRE_X + (((x - y) * 14189) >> 14)), (int16_t)(CENTRE_Y + ((x + y) >> 1) - z) };
}

static int scaled(int alpha, int dim)
{
    return (alpha * dim) >> 8;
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
    switch (p->span) {
    case 0: {
        const int sine = 16384 + (sin_of(ph) >> 1);
        return sine + (((saw - sine) * p->morph) >> 15);
    }
    case 1: return saw + ((((ph < 0x80000000u ? Q15_MAX : 0) - saw) * p->morph) >> 15);
    default: return ph < p->width ? Q15_MAX : 0;
    }
}

static uint32_t step_of(int n)
{
    return 0xFFFFFFFFu / (uint32_t)n + 1u;
}

/* The gear's outline at height z, on the screen. Returns the point count. */
static int outline(const gears_picture *p, const gear *g, int32_t angle, int z, jim_point *ring)
{
    const int n = g->teeth * PER_TOOTH;
    const uint32_t step = step_of(n), turn = (uint32_t)angle << 16;
    for (int k = 0; k < n; k++) {
        const uint32_t a = (uint32_t)k * step;
        const int r = g->radius + ((tooth(p, (a + turn) * (uint32_t)g->teeth) * g->depth) >> 15);
        ring[k] = project(g->x + ((r * cos_of(a)) >> 15), g->y + ((r * sin_of(a)) >> 15), z);
    }
    return n;
}

static void shift(jim_point *ring, int n, int dy)
{
    for (int k = 0; k < n; k++) {
        ring[k].y = (int16_t)(ring[k].y + dy);
    }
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
    style.width = width;
    style.alpha = alpha;
    style.join = JIM_JOIN_MITER;
    jim_stroke(c, &path, &style);
}

#define CIRCLE_MAX 48

/* A circle on the plane at height z, as `n` segments (at most CIRCLE_MAX); nothing if it misses the canvas's rows. */
static void circle(const jim_canvas *c, int x, int y, int r, int z, int n, int width, jim_rgb565 colour, int alpha)
{
    const jim_point centre = project(x, y, z);
    const int reach = ((r * 46341) >> 16) + width; /* the ellipse's half height: r / sqrt 2 */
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
    const int reach = (((g->radius + g->depth) * 46341) >> 16) + margin; /* the ellipse's half height: r / sqrt 2 */
    return jim_canvas_rows(c, (centre.y - reach - g->height) >> 4, ((centre.y + reach) >> 4) + 2);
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

static int dim_for(const gears_picture *p, uint8_t part)
{
    return p->turning && p->turning != part ? DIM : 256;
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
    for (int x = x0; x < x1; x++, y += slope * JIM_SUB) {
        const int edge = (int)(y >> 12);
        int r0 = (edge - JIM_SUB / 2 + JIM_SUB - 1) >> 4, r1 = (edge + h - JIM_SUB / 2 + JIM_SUB - 1) >> 4;
        r0 = r0 < r_lo ? r_lo : r0;
        r1 = r1 > r_hi ? r_hi : r1;
        if (c->list) { /* written down, not drawn (jim/gfx.h, jim_list) */
            jim_fill(c, x, r0, x + 1, r1, colour);
            continue;
        }
        jim_rgb565 *pixel = c->pixels + (r0 - c->y0) * c->stride + (x - c->x0);
        for (int r = r0; r < r1; r++, pixel += c->stride) {
            *pixel = colour;
        }
    }
}

static void draw_gear(const jim_canvas *c, const gears_picture *p, const gear *g, jim_point *ring)
{
    const int dim = dim_for(p, g->part), h = g->height;
    const jim_rgb565 col = colour_of(g->part);
    const int n = outline(p, g, g->angle, h, ring);
    /* The walls, in the walls' grey: a wall faces us where the outline runs left on screen. The top's black face,
     * drawn after, hides the rest. */
    const jim_rgb565 face = dimmed(FACE, dim);
    for (int k = 0; k < n; k++) {
        const int kn = k + 1 == n ? 0 : k + 1;
        if (ring[kn].x < ring[k].x) {
            wall(c, ring[k], ring[kn], h, face);
        }
    }
    shift(ring, n, h);
    /* The walls' edges: where a tooth turns, up the wall; along the bottom. */
    const uint32_t step = step_of(n), turn = (uint32_t)g->angle << 16;
    const int edge_alpha = scaled(205, dim);
    int before = tooth(p, ((uint32_t)(n - 1) * step + turn) * (uint32_t)g->teeth);
    int here = tooth(p, turn * (uint32_t)g->teeth);
    int run = -1; /* the facing run of the bottom edge being followed: where it starts */

    for (int k = 0; k < n; k++) {
        const int kn = k + 1 == n ? 0 : k + 1, kp = k == 0 ? n - 1 : k - 1;
        const int next = tooth(p, ((uint32_t)kn * step + turn) * (uint32_t)g->teeth);
        const int bend = (here - before) - (next - here);
        if ((bend > 9830 || bend < -9830) && ring[kn].x < ring[kp].x) { /* a turn of more than 0.3 of the depth */
            const jim_point up = { ring[k].x, (int16_t)(ring[k].y - h) };
            segment(c, ring[k], up, EDGE, col, edge_alpha);
        }
        const int facing = ring[kn].x < ring[k].x;
        if (facing && run < 0) {
            run = k;
        }
        if (run >= 0 && (!facing || kn == 0)) { /* the run ends: its points run..k, and k+1 if it faces */
            const int last = facing ? kn : k;
            if (last == 0) { /* through the ring's end: the wrap's segment on its own */
                trace(c, ring + run, n - run, 0, ONE, col, edge_alpha);
                segment(c, ring[n - 1], ring[0], ONE, col, edge_alpha);
            } else {
                trace(c, ring + run, last - run + 1, 0, ONE, col, edge_alpha);
            }
            run = -1;
        }
        before = here;
        here = next;
    }
    /* The top: black, its rim in the part's colour. */
    shift(ring, n, -h);
    trace(c, ring, n, 1, 0, JIM_BLACK, 256);
    trace(c, ring, n, 1, RIM, col, dim);
    /* The face: a hub ring, six spokes, the axle. */
    const int hub = (g->radius * 19005) >> 15, axle = (g->radius * 5243) >> 15; /* 0.58, 0.16 */
    circle(c, g->x, g->y, hub, h, 28, ONE, col, scaled(230, dim));

    for (int s = 0; s < 6; s++) {
        const uint32_t a = (uint32_t)s * step_of(6) - turn;
        const jim_point in = project(g->x + ((axle * cos_of(a)) >> 15), g->y + ((axle * sin_of(a)) >> 15), h);
        const jim_point out = project(g->x + ((hub * cos_of(a)) >> 15), g->y + ((hub * sin_of(a)) >> 15), h);
        segment(c, in, out, EDGE, col, scaled(205, dim));
    }
    circle(c, g->x, g->y, axle, h, 12, AXLE, col, dim);
    /* Grind: an orange ring round the driver's hub. */
    if (g->part == PART_DRIVER && p->grind > 1638) {
        const int strength = (p->grind * 358) >> 15; /* 1.4 x */
        circle(c, g->x, g->y, (g->radius * 24248) >> 15, h, 32, BOLD, colour_of(PART_GRIND),
               scaled(strength > 256 ? 256 : strength, dim_for(p, PART_GRIND)));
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

/* The train: the driver, then a gear per step of the cutoff, each smaller, set off the line by the detune. Returns
 * how many. */
static int place(const gears_picture *p, gear *train)
{
    static const int8_t jitter[TRAIN] = { 3, -5, 7, -2, 4, -6, 1 }; /* sixteenths, -0.5..0.5 */
    const int count = gears_picture_count(p) - 1;
    train[0] = (gear){ 0, 0, PX(30), PX(8), PX(9), 14, p->spin, PART_DRIVER };
    int across = 0;
    for (int k = 1; k <= count; k++) {
        const gear *a = &train[k - 1];
        gear *b = &train[k];
        int radius = (a->radius * 189) >> 8; /* 0.74 */
        radius = radius < PX(9) ? PX(9) : radius;
        int teeth = (radius * 10 + 176) / 352; /* a tooth to 2.2 pixels of radius */
        teeth = teeth < 7 ? 7 : teeth;
        int depth = (radius * 225) >> 10; /* 0.22 */
        depth = depth < 56 ? 56 : depth;  /* 3.5 px */
        const int dist = a->radius + radius + PX(6);
        /* The detune pulls each off the line, alternately, and a little at random. */
        const int off = (((k & 1) ? 1 : -1) * p->detune * PX(28) + jitter[k - 1] * p->detune * 10) >> 15;
        int s = ((off - across) << 15) / dist;
        s = s > 27853 ? 27853 : s < -27853 ? -27853 : s; /* 0.85 */
        const uint32_t bend = arcsine(s);
        const uint32_t theta = bend - 0x20000000u; /* the train runs to the screen's right: -1/8 turn on the plane */
        across += (dist * sin_of(bend)) >> 15;
        const int32_t t16 = (int32_t)theta >> 16;
        /* Meshed: at the contact, b's phase through its tooth is minus a's, so a tip meets a root. */
        const int32_t angle = -((t16 + a->angle) * a->teeth) / teeth - t16 - 32768;
        *b = (gear){ a->x + ((dist * cos_of(theta)) >> 15), a->y + ((dist * sin_of(theta)) >> 15), radius, depth,
                     PX(6), teeth, angle, PART_TRAIN };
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
    static gear train[TRAIN]; /* not on the stack (E170, as ring) */
    const int count = place(p, train);
    static jim_point ring[RING]; /* not on the stack: draw() runs in the present, on the unit's 4 KB stack shared with
                                  * the audio interrupt (E170); main loop only, one picture at a time */

    /* The sub: a big ring under the movement. */
    if (p->sub > 1638) {
        circle(c, 0, 0, PX(60), -PX(6), 48, ONE, colour_of(PART_SUB),
               scaled(64 + ((p->sub * 102) >> 15), dim_for(p, PART_SUB)));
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
        const int last = order[i] == count - 1 && count > 1;
        const int rings = last && p->resonance > 1638 ? (((p->resonance * PX(15)) >> 15) + PX(2)) : 0;
        if (!in_rows(c, g, rings)) {
            continue;
        }
        draw_gear(c, p, g, ring);
        if (rings) { /* resonance: the last gear rings */
            const int dim = dim_for(p, PART_RINGS), alpha = (p->resonance * 179) >> 15;
            for (int e = 1; e <= 3; e++) {
                circle(c, g->x, g->y, g->radius + g->depth + ((e * PX(5) * p->resonance) >> 15), 0, 40, THIN, colour_of(PART_RINGS),
                       scaled(alpha / e, dim));
            }
        }
    }
    /* Detune: a ghost of the driver, slipped round and lifted off it. */
    if (p->detune > 983) {
        gear ghost = train[0];
        const int lift = ghost.height + PX(4) + ((p->detune * PX(10)) >> 15);
        ghost.height = lift;
        if (in_rows(c, &ghost, 0)) {
            const int n = outline(p, &ghost, ghost.angle + ((p->detune * 10430) >> 15), lift, ring);
            trace(c, ring, n, 1, EDGE, colour_of(PART_DETUNE), scaled(218, dim_for(p, PART_DETUNE)));
        }
    }
    /* Grind: sparks where teeth meet, upward. */
    if (p->grind > GEARS_SPARKS) {
        const int sparks = (p->grind * 7 + 16384) >> 15, dim = dim_for(p, PART_GRIND);
        for (int k = 1; k < count; k++) {
            const gear *a = &train[k - 1], *b = &train[k];
            const int t = (a->radius << 8) / (a->radius + b->radius);
            const jim_point m = project(a->x + (((b->x - a->x) * t) >> 8), a->y + (((b->y - a->y) * t) >> 8), PX(7));
            if (!jim_canvas_rows(c, (m.y >> 4) - 14, (m.y >> 4) + 3)) {
                continue;
            }
            for (int s = 0; s < sparks; s++) {
                const uint32_t r = hash(p->frame * 977u + (uint32_t)k * 131u + (uint32_t)s * 7919u);
                const uint32_t direction = 0xC0000000u + ((r & 0xFFFFu) - 32768u) * 25035u; /* up, +-0.19 turn */
                const int length = PX(3) + (int)(((r >> 16) * (uint32_t)((PX(8) * p->grind) >> 15)) >> 16);
                const int dx = cos_of(direction), dy = sin_of(direction);
                const jim_point from = { (int16_t)(m.x + ((dx * PX(2)) >> 15)), (int16_t)(m.y + ((dy * PX(2)) >> 15)) };
                const jim_point to = { (int16_t)(m.x + ((dx * length) >> 15)), (int16_t)(m.y + ((dy * length) >> 15)) };
                segment(c, from, to, EDGE, colour_of(PART_GRIND), dim);
            }
        }
    }
    /* While a part with a name turns: the name, top left, in its colour. */
    if (p->word && p->turning) {
        const int width = jim_text_width(1, p->word);
        jim_fill(c, 3, 2, 3 + width + 5, 13, JIM_BLACK);
        jim_text(c, 6, 4, 1, p->word, colour_of(p->turning));
    }
}

uint32_t gears_picture_key(const gears_picture *p)
{
    const uint32_t fields[] = { p->span, (uint32_t)p->morph, p->width, (uint32_t)p->cutoff, (uint32_t)p->detune,
                                (uint32_t)p->grind, (uint32_t)p->sub, (uint32_t)p->resonance, p->turning, p->word ? (uint32_t)p->word[0] | (uint32_t)p->word[1] << 8 : 0u };
    uint32_t key = 2166136261u; /* FNV-1a over the words */
    for (unsigned i = 0; i < sizeof fields / sizeof fields[0]; i++) {
        key = (key ^ fields[i]) * 16777619u;
    }
    return key;
}
