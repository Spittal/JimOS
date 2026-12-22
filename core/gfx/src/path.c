/*
 * Paths (jim/path.h, issue #32, E158 and E165): an exact-area anti-aliased filler and a stroker, in integers.
 *
 * The filler is the signed-area accumulation font rasterizers use: each edge adds, to every pixel cell it crosses,
 * its signed height there times the share of the cell to the right of it; a running sum along a row then gives each
 * pixel's exact coverage (nonzero winding, clamped at one). Cells are kept for a band of rows of the shape's box at a
 * time, in one static buffer. Each row remembers the columns it touched, so the sweep reads only those, and clears
 * them as it reads. Where an edge crosses a row's boundary depends only on the edge, never on where a band or a strip
 * begins, so a shape drawn in strips is the shape drawn whole, pixel for pixel.
 *
 * The stroker turns each subpath into its outline, accumulated into the same cells: two offset sides, a join at each
 * sharp vertex (miter, round or bevel), a cap at each open end (butt, round, square), all wound the same way. Shared
 * edges cancel exactly; where two parts overlap inside a turn the sum is clamped at one.
 *
 * Units: the path's JIM_SUB (1/16 px); inside, Q8 (1/256 px); coverage Q16 (65536: a whole pixel). 32-bit products
 * only (an edge longer than 128 px is split), no floats, and no switch (its table would be read-only data, in L1).
 *
 * Speed (E168): the simulator charges a taken or mispredicted branch 4-8 cycles (PRM 4-21) and a 32-bit multiply 3, so
 * the hot code divides with the DIVQ primitive, finds a direction without a square root, keeps 16-bit products and
 * few branches, and walks a shape that fits its band without clipping.
 */
#include "jim/path.h"
#include "jim/gfx_work.h"

#include "list.h"

#define LIMIT (1024 * JIM_SUB) /* a point further out isn't drawn, as shapes.c */
#define Q8_ONE 256
#define LONG (128 * Q8_ONE) /* an edge longer than this is split: products stay in 32 bits */
#define TOL 24              /* flatness, Q8: about 0.1 px */
#define MAX_W 510           /* a band's width in cells: 64 groups of 8, less the two past the right edge */
#ifndef JIM_PATH_CELLS
#define JIM_PATH_CELLS 4096 /* 16 KB (E165): a shape up to 202 px wide in a 20-row strip in one band */
#endif
#define MAX_ROWS 64

/* E170: the stroker's working state, written all the time, in L1 on the unit: SDRAM is cached write-through there
 * (E156), so each store to it goes out to SDRAM. */
#if defined(__bfin__)
#define FAST_DATA __attribute__((section(".l1a_bss")))
#else
#define FAST_DATA
#endif
#if defined(__GNUC__)
#define HOT static inline __attribute__((always_inline))
#define COLD static __attribute__((noinline)) /* out of the hot code: it stays short, its branches near */
#define UNLIKELY(c) __builtin_expect(!!(c), 0)
#else
#define HOT static inline
#define COLD static
#define UNLIKELY(c) (c)
#endif

enum { P_MOVE = 1, P_LINE, P_CUBIC, P_CLOSE };

/* E234 (ADR 0019): everything drawing writes besides the canvas and the path, reached through `wk`, which points at
 * the core's own (below, `CORE_AT`) or, while an isolated module draws, at a work area in its draw window
 * (jim_path_work_use, jim/gfx_work.h): the module then runs this very code in its user mode, writing only that. `wk`
 * itself is the core's (a module can read it, never write it). */
struct band;
struct thin;
struct sink;
struct solid_rows;
typedef struct path_at {
    struct sink *k, *ks;                /* draw()'s shape, jim_fill_path_solid's */
    struct thin *thin;                  /* a thin stroke's box */
    struct band *cells;                 /* the filler's band */
    int32_t (*edge)[4], (*run)[4], (*cubic)[9]; /* the halves waiting (E200) */
    struct solid_rows *solid;           /* a solid fill's crossings */
    int16_t *words;                     /* jim_path_begin(p, 0, 0)'s */
    int words_max;
    int32_t *own_cells;                 /* the cells unless jim_path_scratch lent others */
    uint32_t own_cap;
    int *own_clear;                     /* own_cells are all zero */
    int32_t *pts;                       /* chain()'s points */
} path_at;
static path_at wk; /* defined with the core's own at the end of this file */

/* ---------------------------------------------------------------- building */

static int far(int v)
{
    return v <= -LIMIT || v >= LIMIT;
}

/* An op and n points; a point too far out or no room spoils the path. */
static void put(jim_path *p, int op, const int *xy, int n)
{
    if (p->bad || p->used + 1 + 2 * n > p->max) {
        p->bad = 1;
        return;
    }
    int16_t *w = p->words + p->used;
    *w++ = (int16_t)op;
    for (int i = 0; i < 2 * n; i += 2) {
        if (far(xy[i]) || far(xy[i + 1])) {
            p->bad = 1;
            return;
        }
        w[i] = (int16_t)xy[i];
        w[i + 1] = (int16_t)xy[i + 1];
        p->box[0] = w[i] < p->box[0] ? w[i] : p->box[0];
        p->box[1] = w[i + 1] < p->box[1] ? w[i + 1] : p->box[1];
        p->box[2] = w[i] > p->box[2] ? w[i] : p->box[2];
        p->box[3] = w[i + 1] > p->box[3] ? w[i + 1] : p->box[3];
    }
    p->used += 1 + 2 * n;
    if (n) {
        p->x = (int16_t)xy[2 * n - 2];
        p->y = (int16_t)xy[2 * n - 1];
    }
}

#define OWN_WORDS 1024
static int16_t own_words[OWN_WORDS]; /* a path built with no words of its own (main loop: one at a time) */

void jim_path_begin(jim_path *p, int16_t *words, int max_words)
{
    if (!words) {
        words = wk.words;
        max_words = wk.words_max;
    }
    *p = (jim_path){ .words = words, .max = max_words, .box = { INT16_MAX, INT16_MAX, INT16_MIN, INT16_MIN } };
}

__attribute__((cold)) int jim_path_check(jim_path *p) /* an isolated module's drawing: not the hot path */
{
    p->box[0] = p->box[1] = INT16_MAX;
    p->box[2] = p->box[3] = INT16_MIN;
    if (p->used < 0 || p->max < 0 || p->used > p->max || (p->used && !p->words)) {
        p->bad = 1;
        return 0;
    }
    int at = 0, open = 0;
    while (at < p->used) {
        const int op = p->words[at];
        const int n = op == P_MOVE || op == P_LINE ? 1 : op == P_CUBIC ? 3 : op == P_CLOSE ? 0 : -1;
        if (n < 0 || at + 1 + 2 * n > p->used || (op != P_MOVE && !open)) {
            p->bad = 1;
            return 0;
        }
        const int16_t *w = p->words + at + 1;
        for (int i = 0; i < 2 * n; i += 2) {
            if (far(w[i]) || far(w[i + 1])) {
                p->bad = 1;
                return 0;
            }
            p->box[0] = w[i] < p->box[0] ? w[i] : p->box[0];
            p->box[1] = w[i + 1] < p->box[1] ? w[i + 1] : p->box[1];
            p->box[2] = w[i] > p->box[2] ? w[i] : p->box[2];
            p->box[3] = w[i + 1] > p->box[3] ? w[i + 1] : p->box[3];
        }
        if (op == P_MOVE) {
            p->sx = w[0];
            p->sy = w[1];
        }
        if (n) {
            p->x = w[2 * n - 2];
            p->y = w[2 * n - 1];
        } else {
            p->x = p->sx;
            p->y = p->sy;
        }
        open = op != P_CLOSE;
        at += 1 + 2 * n;
    }
    p->open = open;
    return !p->bad;
}

void jim_move(jim_path *p, int x, int y)
{
    const int xy[2] = { x, y };
    put(p, P_MOVE, xy, 1);
    p->sx = p->x;
    p->sy = p->y;
    p->open = 1;
}

/* After a close, the pen is the subpath's start and drawing goes on from there; with no pen yet, a move. */
static int pen_down(jim_path *p, int x, int y)
{
    if (p->open) {
        return 1;
    }
    const int had = p->used > 0;
    jim_move(p, had ? p->x : x, had ? p->y : y);
    return had;
}

void jim_line_to(jim_path *p, int x, int y)
{
    if (pen_down(p, x, y)) {
        const int xy[2] = { x, y };
        put(p, P_LINE, xy, 1);
    }
}

void jim_curve_to(jim_path *p, int x1, int y1, int x2, int y2, int x3, int y3)
{
    pen_down(p, x1, y1);
    const int xy[6] = { x1, y1, x2, y2, x3, y3 };
    put(p, P_CUBIC, xy, 3);
}

void jim_close(jim_path *p)
{
    if (p->open) {
        put(p, P_CLOSE, 0, 0);
        p->x = p->sx;
        p->y = p->sy;
        p->open = 0;
    }
}

/* sin of a (1/65536 turn), Q15: the quarter wave as a Taylor polynomial to x^9 (within 2e-4). */
static int32_t sin15(int a)
{
    const uint32_t u = (uint32_t)a & 0xFFFFu;
    int32_t x = (int32_t)(u & 0x3FFFu) * 2; /* Q15 of a quarter turn */
    if (u & 0x4000u) {
        x = 32768 - x;
    }
    const int32_t x2 = (x * x) >> 15;
    int32_t t = 153 - ((x2 * 5) >> 15);
    t = 2611 - ((x2 * t) >> 15);
    t = 21167 - ((x2 * t) >> 15);
    t = 51472 - ((x2 * t) >> 15); /* pi/2, Q15 */
    const int32_t s = (x * t) >> 15;
    return u & 0x8000u ? -s : s;
}

static int scale(int r, int32_t q15)
{
    return (int)((r * q15 + 16384) >> 15);
}

/* In cubics of at most a quarter turn each: a control point k r along the tangent, k = 4/3 tan(angle / 4). */
void jim_arc(jim_path *p, int cx, int cy, int r, int a0, int a1)
{
    int span = a1 - a0;
    span = span > JIM_TURN ? JIM_TURN : span < -JIM_TURN ? -JIM_TURN : span;
    r = r < 0 ? 0 : r > LIMIT ? LIMIT : r;
    const int x0 = cx + scale(r, sin15(a0 + JIM_TURN / 4)), y0 = cy + scale(r, sin15(a0));
    if (!p->open) {
        jim_move(p, x0, y0);
    } else if (x0 != p->x || y0 != p->y) {
        jim_line_to(p, x0, y0);
    }
    const int n = ((span < 0 ? -span : span) + JIM_TURN / 4 - 1) / (JIM_TURN / 4);
    if (!n || !r) {
        return;
    }
    const int quarter = span / n / 4; /* a quarter of each piece, within +-22.5 degrees */
    const int32_t k = (sin15(quarter) * 4 * 32768) / (3 * sin15(quarter + JIM_TURN / 4)); /* Q15 */
    const int kr = scale(r, k);
    int a = a0;
    int32_t c = sin15(a + JIM_TURN / 4), s = sin15(a);
    for (int i = 1; i <= n; i++) {
        const int b = a0 + (int)((int32_t)span * i / n);
        const int32_t cb = sin15(b + JIM_TURN / 4), sb = sin15(b);
        const int xa = cx + scale(r, c), ya = cy + scale(r, s), xb = cx + scale(r, cb), yb = cy + scale(r, sb);
        jim_curve_to(p, xa - scale(kr, s), ya + scale(kr, c), xb + scale(kr, sb), yb - scale(kr, cb), xb, yb);
        a = b;
        c = cb;
        s = sb;
    }
}

void jim_circle(jim_path *p, int cx, int cy, int r)
{
    jim_move(p, cx + r, cy);
    jim_arc(p, cx, cy, r, 0, JIM_TURN);
    jim_close(p);
}

void jim_rect_path(jim_path *p, int x, int y, int w, int h, int radius)
{
    const int most = (w < h ? w : h) / 2;
    radius = radius > most ? most : radius;
    if (radius <= 0) {
        jim_move(p, x, y);
        jim_line_to(p, x + w, y);
        jim_line_to(p, x + w, y + h);
        jim_line_to(p, x, y + h);
    } else {
        const int q = JIM_TURN / 4;
        jim_move(p, x + radius, y);
        jim_arc(p, x + w - radius, y + radius, radius, -q, 0);
        jim_arc(p, x + w - radius, y + h - radius, radius, 0, q);
        jim_arc(p, x + radius, y + h - radius, radius, q, 2 * q);
        jim_arc(p, x + radius, y + radius, radius, 2 * q, 3 * q);
    }
    jim_close(p);
}

/* ---------------------------------------------------------------- arithmetic */

static inline int32_t iabs(int32_t v)
{
    return v < 0 ? -v : v;
}

/* Floor division whose quotient fits 16 bits (|n| < d x 2^16, 0 < d < 2^16), with its remainder (0..d-1). The
 * library's division takes 32 steps a call (about 200 cycles in the simulator), and GCC calls it again for a
 * remainder written as n - q x d (E158). On the Blackfin, the divide primitive (PRM 15-19..15-24): DIVS on a positive
 * dividend and divisor shifts it left one and clears AQ, then 16 DIVQ leave the unsigned quotient in its low half, a
 * cycle each with no branch (a divisor up to 0x7FFF; |n| < d x 2^16 keeps the dividend under 2^31). Elsewhere, and
 * for a larger divisor, sixteen steps of shift and subtract: the same quotient. */
COLD uint32_t udiv16_steps(uint32_t un, uint32_t d)
{
    uint32_t ud = d << 15, q = 0;
    for (int i = 0; i < 16; i++) {
        q <<= 1;
        if (un >= ud) {
            un -= ud;
            q |= 1u;
        }
        ud >>= 1;
    }
    return q;
}

HOT uint32_t udiv16(uint32_t un, uint32_t d)
{
#if defined(__bfin__)
    if (__builtin_expect(d <= 0x7FFFu, 1)) {
        uint32_t r = un;
        __asm__("DIVS (%0, %1);\n\t"
                "DIVQ (%0, %1);\n\tDIVQ (%0, %1);\n\tDIVQ (%0, %1);\n\tDIVQ (%0, %1);\n\t"
                "DIVQ (%0, %1);\n\tDIVQ (%0, %1);\n\tDIVQ (%0, %1);\n\tDIVQ (%0, %1);\n\t"
                "DIVQ (%0, %1);\n\tDIVQ (%0, %1);\n\tDIVQ (%0, %1);\n\tDIVQ (%0, %1);\n\t"
                "DIVQ (%0, %1);\n\tDIVQ (%0, %1);\n\tDIVQ (%0, %1);\n\tDIVQ (%0, %1);"
                : "+d"(r)
                : "d"(d));
        return r & 0xFFFFu;
    }
#endif
    return udiv16_steps(un, d);
}

static inline int32_t div16(int32_t n, int32_t d, int32_t *rem)
{
    const uint32_t un = n < 0 ? (uint32_t)-n : (uint32_t)n, q = udiv16(un, (uint32_t)d);
    const uint32_t r = un - (uint32_t)(uint16_t)q * (uint32_t)(uint16_t)d; /* a 16-bit multiply */
    if (n >= 0) {
        *rem = (int32_t)r;
        return (int32_t)q;
    }
    *rem = r ? d - (int32_t)r : 0;
    return r ? -(int32_t)q - 1 : -(int32_t)q;
}

/* ---------------------------------------------------------------- the accumulation */

typedef struct span {
    int32_t lo, hi;    /* the cells touched */
    uint8_t group[64]; /* each 8 cells touched: the sweep skips the rest (a ring's inside) */
} span;

typedef struct band {
    int32_t *acc;  /* the cells, zero between shapes (each sweep clears what it read) */
    uint32_t cap;  /* how many */
    int stride;
    int32_t ox, oy, w, h; /* Q8, the band's origin and size */
    int rows, ready;
    int inside; /* the shape is inside the band: no clipping */
    int32_t top, bottom; /* E385: the rows (Q8) a stroke's segment can't reach the band from beyond; set by draw() */
    span spans[MAX_ROWS];
} band;

static band core_cells; /* main loop only; on the unit in cached SDRAM with the rest of core/gfx's state (op1.ld) */
static int32_t own_cells[JIM_PATH_CELLS]; /* the cells unless jim_path_scratch lent others */
static int own_clear; /* every sweep clears what it read: once cleared, its own cells stay so (E173) */

/* E385: cold (in SDRAM on the unit): called once at start, and L1's code is nearly full. */
__attribute__((cold)) void jim_path_scratch(void *p, uint32_t bytes)
{
    band *const cells = wk.cells;
    if (p && bytes >= 1024u) {
        cells->acc = p;
        cells->cap = bytes / 4u;
        for (uint32_t i = 0; i < cells->cap; i++) {
            cells->acc[i] = 0;
        }
    } else {
        cells->acc = wk.own_cells;
        cells->cap = wk.own_cap;
        if (!*wk.own_clear) {
            for (uint32_t i = 0; i < cells->cap; i++) {
                cells->acc[i] = 0;
            }
            *wk.own_clear = 1;
        }
    }
}

/* A 16-bit multiply (both factors within int16): one cycle, a 32-bit one three (the simulator, as the PRM's). */
HOT int32_t mul16(int32_t a, int32_t b)
{
    return (int32_t)(int16_t)a * (int32_t)(int16_t)b;
}

HOT void touch(span *r, int lo, int hi)
{
    r->group[lo >> 3] = r->group[hi >> 3] = 1;
    for (int g = (lo >> 3) + 1; g < hi >> 3; g++) { /* most often none */
        r->group[g] = 1;
    }
    r->lo = lo < r->lo ? lo : r->lo;
    r->hi = hi > r->hi ? hi : r->hi;
}

/* An edge's slope |dy/dx| (Q8, under 2^16: a steeper edge's part in a column is all of its piece's height),
 * worked out only if a piece of it crosses a column. Until E168 it was capped at 256, which gave a steep edge's
 * piece across a column too little height in the first column and too much in the second. */
typedef struct slope {
    uint32_t g;
    int32_t adx, dy;
} slope;

static uint32_t slope_of(slope *s)
{
    if (s->g == UINT32_MAX) {
        s->g = s->dy >= s->adx << 8 ? 0xFFFFu : udiv16((uint32_t)s->dy << 8, (uint32_t)s->adx);
    }
    return s->g;
}

/* A piece across cells ca..cb (ca < cb) of a row, from x a to x b, height |d| (m: 0 or -1, d's sign): split at each
 * column, each part's height from the slope; the last takes what is left, so the heights sum to |d| exactly and the
 * row's sum returns to zero. */
static void across(span *r, int32_t *a, int32_t xa, int32_t xb, int ad, int32_t m, slope *sl)
{
    const uint32_t g = slope_of(sl);
    const int ca = (int)(xa >> 8), cb = (int)((xb - 1) >> 8);
    const int u0 = (int)((ca + 1) * Q8_ONE - xa); /* 1..256 */
    int dy = (int)((g * (uint32_t)u0) >> 8);
    dy = dy > ad ? ad : dy;
    int t = mul16(dy, u0) >> 1;
    a[ca] += (t ^ m) - m;
    a[ca + 1] += ((dy * Q8_ONE - t) ^ m) - m;
    int used = dy;
    const int full = (int)g;
    for (int k = ca + 1; k < cb; k++) {
        const int f = used + full > ad ? ad - used : full;
        const int32_t h = ((f * (Q8_ONE / 2)) ^ m) - m;
        used += f;
        a[k] += h;
        a[k + 1] += h;
    }
    dy = ad - used;
    const int v1 = (int)(xb - cb * Q8_ONE); /* 1..256 */
    t = mul16(dy, v1) >> 1;
    a[cb] += ((dy * Q8_ONE - t) ^ m) - m;
    a[cb + 1] += (t ^ m) - m;
    touch(r, ca, cb + 1);
}

/* A piece of an edge inside one row (its cells a, its span r): from x a to x b (Q8, inside [0, w]), height h (Q8,
 * 0..256) of sign m. Most pieces of a thin line are inside one cell: that is inline and has no branch. */
HOT void piece(int32_t *a, span *r, int32_t xa, int32_t xb, int h, int32_t m, slope *sl)
{
    const int32_t lo = xa < xb ? xa : xb, hi = xa < xb ? xb : xa;
    const int ca = (int)(lo >> 8), cb = (int)((hi - 1) >> 8);
    if (UNLIKELY(cb > ca)) {
        across(r, a, lo, hi, h, m, sl);
        return;
    }
    /* one cell: its share right of the piece's middle */
    const int fx = (int)(((lo + hi) >> 1) - ca * Q8_ONE), d = (h ^ m) - m;
    a[ca] += mul16(d, Q8_ONE - fx);
    a[ca + 1] += mul16(d, fx);
    r->group[ca >> 3] = 1;
    r->group[(ca + 1) >> 3] = 1;
    r->lo = ca < r->lo ? ca : r->lo;
    r->hi = ca + 1 > r->hi ? ca + 1 : r->hi;
}

/* An edge inside the band's columns (0 <= x <= w) and no longer than LONG either way, band-relative Q8, in its
 * direction (down adds coverage, up takes it), walked down its rows. */
static void walk_rows(band *b, int32_t x0, int32_t y0, int32_t x1, int32_t y1)
{
    int32_t dy = y1 - y0;
    if (dy == 0) {
        return;
    }
    const int32_t m = dy < 0 ? -1 : 0; /* up: the heights' sign */
    if (m) {
        int32_t t = x0;
        x0 = x1;
        x1 = t;
        t = y0;
        y0 = y1;
        y1 = t;
        dy = -dy;
    }
    const int32_t dx = x1 - x0;
    slope sl = { UINT32_MAX, iabs(dx), dy };
    const int first = (int)(y0 >> 8), last = (int)((y1 - 1) >> 8); /* rows, floor */
    int row = first, end = last;
    int32_t xa = x0, xb = x1, yt = y0, rem = 0, sr = 0, sq = 0;
    if (first != last) {
        /* x where the edge crosses row boundary Y is x0 + floor((Y - y0) dx / dy): stepped from boundary to boundary
         * exactly with a remainder. Above the band the walk starts at the band's top boundary, computed by the same
         * formula, so a row's piece is the same whichever band or strip draws it. */
        if (last - first >= 2) { /* a whole row between: dy > 256, so |256 dx / dy| < 2^15 */
            sq = div16(dx * 256, dy, &sr);
        }
        end = last < b->rows - 1 ? last : b->rows - 1;
        if (UNLIKELY(first < 0)) {
            row = 0;
            xa = x0 + div16(-y0 * dx, dy, &rem); /* |q| <= |dx| < 2^15 */
            yt = 0;
            rem += sr;
            const int32_t carry = rem >= dy;
            xb = xa + sq + carry;
            rem -= dy & -carry;
        } else {
            xb = x0 + div16(((int32_t)(first + 1) * Q8_ONE - y0) * dx, dy, &rem);
        }
    }
    int32_t *a = b->acc + row * b->stride;
    span *r = &b->spans[row];
    for (int32_t bottom = (int32_t)(row + 1) * Q8_ONE;; bottom += Q8_ONE) {
        const int at_last = row == last;
        piece(a, r, xa, at_last ? x1 : xb, (int)((at_last ? y1 : bottom) - yt), m, &sl);
        if (row == end) {
            return;
        }
        row++;
        a += b->stride;
        r++;
        yt = bottom;
        xa = xb;
        rem += sr;
        const int32_t carry = rem >= dy; /* no branch */
        xb += sq + carry;
        rem -= dy & -carry;
    }
}

/* E200: the pieces an edge, a run or a curve is split into wait in these, not in recursive calls: on the unit the main
 * loop's drawing and the audio interrupt share one 4 KB stack, and a curve split eight times deep, each piece's edge
 * split again, cost over a kilobyte of frames (tools/check_stack.py). Drawing runs in the main loop only and none of
 * the three calls itself any more, so one of each is enough. The order of the pieces is the recursion's: the first
 * half, all of it, then the second. Each is as deep as its recursion was at most: a point beyond LIMIT isn't drawn,
 * so a span is under 2^19 in Q8. */
#define PENDING 24
static int32_t edge_pending[PENDING][4];

/* An edge, band-relative Q8, anywhere: what of it can show in the band, clipped to its columns, then walked. */
static void edge(band *b, int32_t x0, int32_t y0, int32_t x1, int32_t y1)
{
    int32_t (*const pending)[4] = wk.edge;
    unsigned n = 0;
    for (;;) {
        int split = 0;
        int32_t sx = 0, sy = 0; /* where it splits: the first part drawn now, the second waits */
        if (y0 != y1) {
            const int32_t dx = x1 - x0, dy = y1 - y0;
            if (dx > LONG || dx < -LONG || dy > LONG || dy < -LONG) {
                sx = x0 + dx / 2;
                sy = y0 + dy / 2;
                split = 1;
            } else if ((y0 <= 0 && y1 <= 0) || (y0 >= b->h && y1 >= b->h) || (x0 >= b->w && x1 >= b->w)) {
                /* nothing to the right of a cell past the band's width is drawn */
            } else if ((x0 < 0 && x1 > 0) || (x0 > 0 && x1 < 0)) {
                /* Left of the band: a vertical at x = 0 (it still covers what is right of it). Crossing a side:
                 * split there, strictly across (a piece ending on the side isn't split again). The band's sides are
                 * the same for every strip. */
                sx = 0;
                sy = y0 + (-x0 * dy) / dx;
                split = 1;
            } else if ((x0 < b->w && x1 > b->w) || (x0 > b->w && x1 < b->w)) {
                sx = b->w;
                sy = y0 + ((b->w - x0) * dy) / dx;
                split = 1;
            } else {
                if (x0 <= 0 && x1 <= 0) {
                    x0 = x1 = 0;
                }
                walk_rows(b, x0, y0, x1, y1);
            }
        }
        if (split && n < PENDING) {
            pending[n][0] = sx;
            pending[n][1] = sy;
            pending[n][2] = x1;
            pending[n][3] = y1;
            n++;
            x1 = sx;
            y1 = sy;
            continue;
        }
        if (n == 0) {
            return;
        }
        n--;
        x0 = pending[n][0];
        y0 = pending[n][1];
        x1 = pending[n][2];
        y1 = pending[n][3];
    }
}

/* A shape whose box (and pad) is inside the band, and less than LONG across, needs no clipping or splitting: its
 * edges are walked directly. */
static inline void line(band *b, int32_t x0, int32_t y0, int32_t x1, int32_t y1)
{
    if (b->inside) {
        walk_rows(b, x0 - b->ox, y0 - b->oy, x1 - b->ox, y1 - b->oy);
    } else {
        edge(b, x0 - b->ox, y0 - b->oy, x1 - b->ox, y1 - b->oy);
    }
}

/* `al` (0..32) of the colour over a pixel, without a branch (a mispredicted one costs 8 cycles, PRM 4-21): 32 gives
 * the colour itself. E201: bg + (fg - bg) al / 32, one 32-bit multiply, not two: the lanes' borrows cancel, and it is
 * (fg al + bg (32 - al)) / 32 exactly (every colour against a seventh of the others, every al: none differ). */
HOT uint32_t both(uint32_t px) /* a pixel in both halves of a word */
{
#if defined(__bfin__)
    uint32_t r;
    __asm__("%0 = PACK(%h1, %h1);" : "=d"(r) : "d"(px));
    return r;
#else
    return px | px << 16;
#endif
}

HOT void blend(jim_rgb565 *px, uint32_t fg, uint32_t al)
{
    const uint32_t bg = both(*px) & 0x07E0F81Fu;
    uint32_t m = (bg + (((fg - bg) * al) >> 5)) & 0x07E0F81Fu;
#if defined(__bfin__)
    __asm__("%h0 = %h0 + %d0 (NS);" : "+d"(m)); /* the halves share no bit: their sum is one over the other */
    *px = (jim_rgb565)m;
#else
    *px = (jim_rgb565)(m | (m >> 16));
#endif
}

typedef uint32_t __attribute__((may_alias)) pixel_pair; /* two RGB565 pixels stored as a word (E377) */

static inline uint32_t alpha_of(int32_t s, int alpha)
{
    int32_t cover = s < 0 ? -s : s;
    cover = cover > 65536 ? 65536 : cover;
    return ((uint32_t)mul16(cover >> 8, alpha) + 1024u) >> 11; /* 0..32 */
}

/* The band's coverage, row by row, blended in `colour` over the canvas at (x, y). Groups of 8 cells no edge touched
 * are skipped when the running sum is zero, and blended at one coverage when it isn't (a fill's inside). The two
 * cells past the right edge are only cleared. */
static __attribute__((noinline)) void sweep(band *b, const jim_canvas *c, int x, int y, int bw, jim_rgb565 colour, int alpha)
{
    const uint32_t fg = ((uint32_t)colour | ((uint32_t)colour << 16)) & 0x07E0F81Fu;
    for (int row = 0; row < b->rows; row++) {
        span *r = &b->spans[row];
        const int lo = r->lo, hi = r->hi < bw - 1 ? r->hi : bw - 1;
        int32_t *a = b->acc + row * b->stride;
        if (lo <= hi) {
            jim_rgb565 *px = c->pixels + (y + row - c->y0) * c->stride + (x - c->x0);
            int32_t s = 0;
            for (int g = lo >> 3; g <= hi >> 3; g++) {
                const int k0 = g << 3;
                if (r->group[g]) {
                    r->group[g] = 0;
                    const int e = k0 + 8 < hi + 1 ? k0 + 8 : hi + 1;
                    for (int k = k0 < lo ? lo : k0; k < e; k++) {
                        s += a[k];
                        a[k] = 0;
                        const uint32_t al = alpha_of(s, alpha);
                        if (al) { /* zero: often, right of a thin stroke */
                            blend(&px[k], fg, al);
                        }
                    }
                } else if (s) {
                    /* E377: a shape's inside. The groups no edge touched, up to the next one touched, are one span at
                     * one coverage (it changes only where an edge is); at full coverage the blend's result is the
                     * colour itself, stored two pixels a word. */
                    const uint32_t al = alpha_of(s, alpha);
                    const int last = hi >> 3;
                    int next = g + 1;
                    while (next <= last && !r->group[next]) {
                        next++;
                    }
                    const int e = (next << 3) < bw ? (next << 3) : bw;
                    jim_rgb565 *p = px + k0, *const pe = px + e;
                    if (al == 32u) {
                        if (p < pe && ((uintptr_t)p & 2u)) {
                            *p++ = colour;
                        }
                        const uint32_t two = (uint32_t)colour | (uint32_t)colour << 16;
                        pixel_pair *w = (pixel_pair *)(void *)p;
                        int n = (int)(pe - p);
                        for (; n >= 2; n -= 2) {
                            *w++ = two;
                        }
                        if (n) {
                            *(jim_rgb565 *)(void *)w = colour;
                        }
                    } else if (al) {
                        for (; p < pe; p++) {
                            blend(p, fg, al);
                        }
                    }
                    g = next - 1;
                }
            }
            if (s) { /* E368: a shape that runs off the band's right side (its edges out there aren't walked): the
                      * row is inside it from its last edge to the band's end */
                const uint32_t al = alpha_of(s, alpha);
                if (al) {
                    for (int k = hi + 1; k < bw; k++) {
                        blend(&px[k], fg, al);
                    }
                }
            }
        }
        if (r->hi >= 0) { /* the cells past the right edge (the rest were cleared as read) */
            a[bw] = a[bw + 1] = 0;
            r->group[r->lo >> 3] = r->group[r->hi >> 3] = 0;
        }
        r->lo = INT32_MAX;
        r->hi = -1;
    }
}

/* ---------------------------------------------------------------- the stroker */

/*
 * A stroke as its outline, edge by edge (the accumulation doesn't care about order): for each segment, its left side
 * forward (P + n to Q + n) and its right side backward (Q - n to P - n), n the normal hw long. At each vertex, the
 * outer side gets its join (bevel: one edge; miter: two; round: an arc) and the inner side pivots through the vertex
 * (P + a, P, P + b), which keeps the winding right where the two segments overlap. Open ends get caps.
 */
typedef struct stroker {
    band *b;
    int32_t hw;      /* half the width, Q8 */
    int sh;          /* hw^2 >> sh is under 2^14: the miter's division */
    int cap, join;
    int32_t rc, rs;  /* the arcs' step: a rotation, Q15 */
    int steps;       /* steps in half a turn */
    int32_t fx, fy;  /* the subpath's first point */
    int32_t px, py;  /* the last point */
    int32_t fnx, fny, fdx, fdy; /* the first segment's normal and direction, both hw long */
    int32_t lnx, lny, ldx, ldy; /* the last segment's */
    int32_t lx, ly, rx, ry;     /* where the pending segment's left and right sides start */
    int segments;
    int8_t points; /* 0 or 1: the subpath has its first point */
    /* E385: whether the pending segment is beyond the band (the band's top and bottom), and whether its normal is
     * still to be worked out: lx, ly are then where it starts. Bytes, with `points`: draw() makes a stroker on its
     * stack, and the stack's worst case runs through here (check_stack.py). */
    int8_t out, late;
} stroker;

/* (dx, dy) (each under 2^15, not both 0) scaled to hw long, rounded alike either way round: one division, the slope
 * t off the nearer axis (Q15), and a polynomial in t^2 for 1 / sqrt(1 + t^2) (within 1.3e-4; a least-squares fit at
 * Chebyshev nodes). The other side is t times the first. No square root: they are branchy loops (E168). */
static void unit(int32_t dx, int32_t dy, int32_t hw, int32_t *tx, int32_t *ty)
{
    const int32_t ax = iabs(dx), ay = iabs(dy), big = ax > ay ? ax : ay, small = ax > ay ? ay : ax;
    const int32_t t = (int32_t)udiv16((uint32_t)small << 15, (uint32_t)big), u = (t * t) >> 15; /* Q15 */
    int32_t c = 1669;
    c = -6116 + ((c * u) >> 15);
    c = 11108 + ((c * u) >> 15);
    c = -16254 + ((c * u) >> 15);
    c = 32766 + ((c * u) >> 15); /* Q15 */
    const int32_t along = (hw * c + 16384) >> 15, across = (hw * ((c * t) >> 15) + 16384) >> 15;
    const int32_t x = ax > ay ? along : across, y = ax > ay ? across : along;
    *tx = dx < 0 ? -x : x;
    *ty = dy < 0 ? -y : y;
}

static inline void rotate(const stroker *s, int sgn, int32_t *x, int32_t *y)
{
    const int32_t nx = (*x * s->rc - sgn * *y * s->rs) >> 15, ny = (sgn * *x * s->rs + *y * s->rc) >> 15;
    *x = nx;
    *y = ny;
}

enum { C_STRAIGHT, C_MITER, C_ARC, C_PIVOT, C_HALF };

/* The chain of points about P from v0 to v1 (relative, hw long), drawn as edges from v0 to v1 or, `back`, from v1 to
 * v0. `kind`: straight; the miter point m between; an arc turning sgn; through P itself; an arc of max_steps points. */
COLD void chain(stroker *s, int32_t px, int32_t py, int32_t v0x, int32_t v0y, int32_t v1x, int32_t v1y, int kind,
                  int32_t mx, int32_t my, int sgn, int max_steps, int back)
{
    int32_t *const pts = wk.pts; /* 2 * 20, not on the stack (E168: the unit's is 4 KB, shared with the audio
                                  * interrupt); main loop only, and chain() never runs inside itself */
    int n = 0;
    pts[n++] = v0x;
    pts[n++] = v0y;
    if (kind == C_MITER) {
        pts[n++] = mx;
        pts[n++] = my;
    } else if (kind == C_PIVOT) {
        pts[n++] = 0;
        pts[n++] = 0;
    } else if (kind == C_ARC || kind == C_HALF) { /* C_HALF: exactly max_steps points (half a turn: a cap) */
        int32_t x = v0x, y = v0y;
        for (int k = 0; k < max_steps && n < 2 * 19; k++) {
            rotate(s, sgn, &x, &y);
            if (kind == C_ARC && (x * v1y - y * v1x) * sgn <= 0) { /* reached or passed v1 */
                break;
            }
            pts[n++] = x;
            pts[n++] = y;
        }
    }
    pts[n++] = v1x;
    pts[n++] = v1y;
    const int m = n / 2;
    for (int i = 0; i + 1 < m; i++) {
        const int a = back ? m - 1 - i : i, b = back ? m - 2 - i : i + 1;
        line(s->b, px + pts[2 * a], py + pts[2 * a + 1], px + pts[2 * b], py + pts[2 * b + 1]);
    }
}

/* A join at P from the segment with normal a to the one with normal b. The left side runs forward (P + a to P + b),
 * the right side backward (P - b to P - a). */
static void join(stroker *s, int32_t px, int32_t py, int32_t ax, int32_t ay, int32_t bx, int32_t by)
{
    const int32_t hw2 = s->hw * s->hw, dot = ax * bx + ay * by, cross = (ax * by - ay * bx) / 256;
    if (ax == bx && ay == by) {
        return;
    }
    /* cross > 0: turning toward +n (y down): the left side is inside. */
    const int left_inside = cross > 0, sgn = cross > 0 ? 1 : -1;
    int kind = C_STRAIGHT;
    int32_t mx = 0, my = 0;
    if (dot < hw2 - (hw2 >> 6)) { /* more than about 10 degrees: a real join */
        if (s->join == JIM_JOIN_ROUND) {
            kind = C_ARC;
        } else if (s->join == JIM_JOIN_MITER && (hw2 + dot) * 8 >= hw2) { /* the miter limit, 4 */
            const int sh = s->sh; /* as a gentle vertex's: the quotient (at most 2048) fits 16 bits */
            const int32_t k = (int32_t)udiv16((uint32_t)(hw2 >> sh) << 8, (uint32_t)((hw2 + dot) >> sh)); /* Q8 */
            mx = ((ax + bx) * k) >> 8;
            my = ((ay + by) * k) >> 8;
            kind = C_MITER;
        }
    }
    if (left_inside) {
        chain(s, px, py, ax, ay, bx, by, C_PIVOT, 0, 0, 0, 0, 0);
        chain(s, px, py, -ax, -ay, -bx, -by, kind, -mx, -my, sgn, s->steps, 1); /* right: the join, backward */
    } else {
        chain(s, px, py, ax, ay, bx, by, kind, mx, my, sgn, s->steps, 0); /* left: the join */
        chain(s, px, py, -ax, -ay, -bx, -by, C_PIVOT, 0, 0, 0, 0, 1);
    }
}

/* A cap at P from P + n round to P - n, out along t (hw long, pointing away). Cold (E385: in SDRAM on the unit, for
 * size): two an open stroke, and L1's code is nearly full. */
static __attribute__((cold, noinline)) void cap(stroker *s, int32_t px, int32_t py, int32_t nx, int32_t ny, int32_t tx, int32_t ty)
{
    if (s->cap == JIM_CAP_SQUARE) {
        line(s->b, px + nx, py + ny, px + nx + tx, py + ny + ty);
        line(s->b, px + nx + tx, py + ny + ty, px - nx + tx, py - ny + ty);
        line(s->b, px - nx + tx, py - ny + ty, px - nx, py - ny);
    } else if (s->cap == JIM_CAP_ROUND) {
        const int sgn = (nx * ty - ny * tx) > 0 ? 1 : -1; /* the way from n that passes t */
        chain(s, px, py, nx, ny, -nx, -ny, C_HALF, 0, 0, sgn, s->steps - 1, 0);
    } else {
        line(s->b, px + nx, py + ny, px - nx, py - ny);
    }
}

/* The pending segment's two sides, to the given ends at P (left end lp, right end rp, relative to P). */
static void sides(stroker *s, int32_t px, int32_t py, int32_t lpx, int32_t lpy, int32_t rpx, int32_t rpy)
{
    line(s->b, s->lx, s->ly, px + lpx, py + lpy); /* left, forward */
    line(s->b, px + rpx, py + rpy, s->rx, s->ry); /* right, backward */
}

/*
 * A point of the polyline. The segment before it is drawn once the next is known: at a gentle vertex (a turn under
 * 60 degrees) both sides meet at the miter point, so a smooth curve costs two edges a segment and no join; a sharp
 * vertex ends both sides square and gets its join (join()).
 */
/* E385: the pending segment's normal and direction, put off while it and those after it were beyond the band. */
COLD void stroke_late(stroker *s)
{
    const int32_t qx = s->lx, qy = s->ly;
    int32_t dx = s->px - qx, dy = s->py - qy;
    while (iabs(dx) > 0x7FFF || iabs(dy) > 0x7FFF) { /* as stroke_to */
        dx /= 2;
        dy /= 2;
    }
    int32_t tx, ty;
    unit(dx, dy, s->hw, &tx, &ty);
    s->lnx = -ty;
    s->lny = tx;
    s->ldx = tx;
    s->ldy = ty;
    s->lx = qx - ty; /* its sides start beyond the band: where exactly adds nothing */
    s->ly = qy + tx;
    s->rx = qx + ty;
    s->ry = qy - tx;
    s->late = 0;
}

/* E385: 1: nothing to do for this point (the same point again, or passed over). Its own function, so stroke_to()'s
 * frame is no deeper for it: the stack's worst case runs through stroke_to() (check_stack.py).
 *
 * A band a few rows high (the unit's cells) sees most of a large stroke's segments beyond it. With this segment and
 * the pending one both beyond the band on one side, the pending one's sides and the join between them lie within the
 * stroke's reach of points beyond it, where an edge adds nothing (edge()): so nothing is drawn and nothing worked
 * out, and this one's normal waits until a segment near the band needs it for its join (stroke_late: the same
 * normal, so the same join). The subpath's first segment is always worked out. */
COLD int stroke_beyond(stroker *s, int32_t x, int32_t y)
{
    if (x == s->px && y == s->py) {
        return 1;
    }
    const int32_t top = s->b->top, bottom = s->b->bottom;
    const int out = (s->py <= top && y <= top) || (s->py >= bottom && y >= bottom);
    if (out && s->out && s->segments > 0) {
        s->lx = s->px;
        s->ly = s->py;
        s->px = x;
        s->py = y;
        s->late = 1;
        s->segments++;
        return 1;
    }
    s->out = (int8_t)out;
    if (s->late) {
        stroke_late(s);
    }
    return 0;
}

static void stroke_to(stroker *s, int32_t x, int32_t y)
{
    if (s->points == 0) {
        s->fx = s->px = x;
        s->fy = s->py = y;
        s->points = 1;
        return;
    }
    if (stroke_beyond(s, x, y)) {
        return;
    }
    int32_t dx = x - s->px, dy = y - s->py;
    while (iabs(dx) > 0x7FFF || iabs(dy) > 0x7FFF) { /* only the direction matters here */
        dx /= 2;
        dy /= 2;
    }
    int32_t tx, ty;
    unit(dx, dy, s->hw, &tx, &ty);
    const int32_t nx = -ty, ny = tx;
    if (s->segments == 0) {
        s->fnx = nx;
        s->fny = ny;
        s->fdx = tx;
        s->fdy = ty;
        s->lx = s->px + nx;
        s->ly = s->py + ny;
        s->rx = s->px - nx;
        s->ry = s->py - ny;
    } else {
        const int32_t ax = s->lnx, ay = s->lny, hw2 = s->hw * s->hw, dot = ax * nx + ay * ny;
        if (2 * dot >= hw2) { /* gentle: the miter point, hw^2 / (hw^2 + dot) along a + b */
            const int sh = s->sh; /* d under 2^15 */
            const int32_t k = (int32_t)udiv16((uint32_t)(hw2 >> sh) << 8, (uint32_t)((hw2 + dot) >> sh)); /* Q8, <= 171 */
            const int32_t mx = ((ax + nx) * k) >> 8, my = ((ay + ny) * k) >> 8;
            sides(s, s->px, s->py, mx, my, -mx, -my);
            s->lx = s->px + mx;
            s->ly = s->py + my;
            s->rx = s->px - mx;
            s->ry = s->py - my;
        } else {
            sides(s, s->px, s->py, ax, ay, -ax, -ay);
            join(s, s->px, s->py, ax, ay, nx, ny);
            s->lx = s->px + nx;
            s->ly = s->py + ny;
            s->rx = s->px - nx;
            s->ry = s->py - ny;
        }
    }
    s->lnx = nx;
    s->lny = ny;
    s->ldx = tx;
    s->ldy = ty;
    s->px = x;
    s->py = y;
    s->segments++;
}

static void stroke_end(stroker *s, int closed)
{
    if (s->segments > 0) {
        if (closed && (s->px != s->fx || s->py != s->fy)) {
            stroke_to(s, s->fx, s->fy);
        }
        if (s->late) {
            stroke_late(s);
        }
        sides(s, s->px, s->py, s->lnx, s->lny, -s->lnx, -s->lny);
        if (closed) {
            join(s, s->fx, s->fy, s->lnx, s->lny, s->fnx, s->fny);
        } else {
            /* the start: from its right side round to its left; the end: from its left round to its right */
            cap(s, s->fx, s->fy, -s->fnx, -s->fny, -s->fdx, -s->fdy);
            cap(s, s->px, s->py, s->lnx, s->lny, s->ldx, s->ldy);
        }
    }
    s->points = 0;
    s->segments = 0;
    s->out = 0;
}

/* ---------------------------------------------------------------- thin strokes */

/*
 * A stroke up to 2.5 px wide isn't outlined and filled (E170): each segment is a run of columns (rows, if it is
 * steeper than 45 degrees), and in each the stroke is a slab about the line's height there, as thick as the stroke
 * is across that way (hw x sqrt(1 + slope^2)), shared out over the pixels it lies on. A slab's area is the stroke's
 * area in that column exactly; what is approximate is its split between two pixels where an edge crosses a row
 * inside the column (at most slope / 8 of a pixel). Each pixel's share is blended at once (E174: no coverage buffer
 * and no second pass); segments that share an end column split it by their share of it, and at a sharp vertex both
 * segments run on past it by the miter's length. Where two pieces land on one pixel they are blended one over the
 * other, a + b - ab of the colour rather than a + b: a curve's joints are a touch lighter than its middle.
 *
 * A run is 10 words, worked out once (a frame's list keeps the runs, not the path): the columns k0..k1, the first and
 * last one's share, the half thickness (bit 15: rows, not columns), the line's height at k0's middle and its slope
 * (Q16), and the rows it touches (E172: a strip skips a run outside it with two comparisons). Its height at a column
 * is c0 + (k - k0) x m, whatever strip asks: strips equal the whole.
 */
#define THIN_HW 320 /* Q8: up to 2.5 px wide */
enum { R_K0, R_K1, R_ENDS, R_V, R_C0, R_C0_HI, R_M, R_M_HI, R_Y0, R_Y1 }; /* R_Y0..R_Y1: the rows it touches */

typedef struct thin {
    jim_rgb565 *px;           /* the pixel at (x0, y0) */
    int stride, x0, y0, w, h; /* the box drawn into, clipped to the canvas */
    uint32_t fg;              /* the colour, spread for blend() */
    int alpha;                /* 0..256 */
} thin;

static thin core_thin FAST_DATA;

static inline int32_t word32(const uint16_t *w)
{
    return (int32_t)((uint32_t)w[0] | (uint32_t)w[1] << 16);
}

/* A pixel's share h (0..256) of w (0..256) of alpha, 0..32. */
HOT uint32_t alpha_part(int h, int w, int alpha)
{
    h = w == Q8_ONE ? h : mul16(h, w) >> 8;
    return ((uint32_t)mul16(h, alpha) + 1024u) >> 11;
}

/* `h` (0..256: a pixel's share) of the colour over the pixel. */
HOT void shade(const thin *b, jim_rgb565 *p, int h)
{
    const uint32_t al = ((uint32_t)mul16(h, b->alpha) + 1024u) >> 11; /* 0..32 */
    if (al) {
        blend(p, b->fg, al);
    }
}

/* The box: the canvas's part x0..x1-1, y0..y1-1; 0 if none of it. */
static int thin_set(thin *b, const jim_canvas *c, jim_rgb565 colour, int alpha, int x0, int y0, int x1, int y1)
{
    x0 = x0 < c->x0 ? c->x0 : x0;
    y0 = y0 < c->y0 ? c->y0 : y0;
    x1 = x1 > c->x0 + c->width ? c->x0 + c->width : x1;
    y1 = y1 > c->y0 + c->height ? c->y0 + c->height : y1;
    if (x0 >= x1 || y0 >= y1) {
        return 0;
    }
    b->px = c->pixels + (y0 - c->y0) * c->stride + (x0 - c->x0);
    b->stride = c->stride;
    b->x0 = x0;
    b->y0 = y0;
    b->w = x1 - x0;
    b->h = y1 - y0;
    b->fg = ((uint32_t)colour | ((uint32_t)colour << 16)) & 0x07E0F81Fu;
    b->alpha = alpha > 256 ? 256 : alpha;
    return 1;
}

/* E201: a level run (FWFFT's lines' flat ends) from ka to kb at height c: every column alike, so a row at a time, the
 * columns of a whole pixel's share at one alpha a row. The same pixels as run_draw's column walk; kept out of it, so
 * its loop keeps its registers. */
static __attribute__((noinline)) void run_level(const thin *b, const uint16_t *r, int ka, int kb, int32_t c,
                                                int32_t lim0, int32_t lim1)
{
    const int k0 = (int16_t)r[R_K0], k1 = (int16_t)r[R_K1];
    const int wa = (r[R_ENDS] & 0xFF) + 1, wb = (r[R_ENDS] >> 8) + 1;
    const int v = r[R_V] & 0x7FFF, stride = b->stride;
    const uint32_t fg = b->fg;
    int32_t top = (c >> 8) - v, bot = (c >> 8) + v;
    top = top < lim0 ? lim0 : top;
    bot = bot > lim1 ? lim1 : bot;
    if (top >= bot) {
        return;
    }
    const int r0 = (int)(top >> 8), r1 = (int)((bot - 1) >> 8);
    const int ia = ka > k0 ? ka : k0 + 1, ib = kb < k1 ? kb : k1 - 1; /* the columns of a whole pixel's share */
    jim_rgb565 *row = b->px + (ka - b->x0) + mul16(r0 - b->y0, stride);
    for (int y = r0; y <= r1; y++, row += stride) {
        const int h = r0 == r1 ? (int)(bot - top) : y == r0 ? (r0 + 1) * Q8_ONE - (int)top
                                                 : y == r1 ? (int)bot - r1 * Q8_ONE : Q8_ONE;
        if (ka == k0) {
            shade(b, row, mul16(h, wa) >> 8);
        }
        const uint32_t al = ((uint32_t)mul16(h, b->alpha) + 1024u) >> 11;
        if (al) {
            for (jim_rgb565 *p = row + (ia - ka), *const e = row + (ib - ka); p <= e; p++) {
                blend(p, fg, al);
            }
        }
        if (kb == k1 && k1 != k0) {
            shade(b, row + (k1 - ka), mul16(h, wb) >> 8);
        }
    }
}

/* One column (row, if steep) of a run: the slab from c - v to c + v across it, `w` of 256 of its width, over `line`
 * (the column's pixel where across is 0), `step` pixels from one to the next. */
HOT void slab(jim_rgb565 *line, int step, int32_t c, int v, int32_t lim0, int32_t lim1, int w, uint32_t fg, int alpha,
              jim_rgb565 whole)
{
    int32_t top = (c >> 8) - v, bot = (c >> 8) + v;
    top = top < lim0 ? lim0 : top;
    bot = bot > lim1 ? lim1 : bot;
    if (UNLIKELY(top >= bot)) {
        return;
    }
    const int r0 = (int)(top >> 8);
    int more = (int)((bot - 1) >> 8) - r0;
    jim_rgb565 *p = line + mul16(r0, step);
    if (more == 0) {
        blend(p, fg, alpha_part((int)(bot - top), w, alpha));
        return;
    }
    blend(p, fg, alpha_part((r0 + 1) * Q8_ONE - (int)top, w, alpha));
    for (p += step; --more > 0; p += step) {
        if (w == Q8_ONE && alpha == Q8_ONE) {
            *p = whole;
        } else {
            blend(p, fg, alpha_part(Q8_ONE, w, alpha));
        }
    }
    blend(p, fg, alpha_part((int)((bot - 1) & 255) + 1, w, alpha));
}

static __attribute__((noinline)) void slab_end(jim_rgb565 *line, int step, int32_t c, int v, int32_t lim0,
                                               int32_t lim1, int w, const thin *b)
{
    slab(line, step, c, v, lim0, lim1, w, b->fg, b->alpha, (jim_rgb565)(b->fg | b->fg >> 16));
}

#if defined(__bfin__) && !defined(__clang__)
#define ONE_LOOP __attribute__((optimize("no-unswitch-loops"))) /* or four copies of its loop, 540 bytes of L1 */
#else
#define ONE_LOOP
#endif
/* A run blended into the box. One loop for flat runs and steep: only the pixels' steps differ. */
static ONE_LOOP void run_draw(const thin *b, const uint16_t *r)
{
    const int k0 = (int16_t)r[R_K0], k1 = (int16_t)r[R_K1];
    const int v = r[R_V] & 0x7FFF, tall = r[R_V] >> 15, alpha = b->alpha;
    const int32_t m = word32(r + R_M);
    const int a0 = tall ? b->y0 : b->x0, an = tall ? b->h : b->w; /* the box along the run */
    const int i0 = tall ? b->x0 : b->y0, in = tall ? b->w : b->h; /* and across it */
    int ka = k0 < a0 ? a0 : k0;
    const int kb = k1 > a0 + an - 1 ? a0 + an - 1 : k1;
    if (ka > kb || alpha < 4) { /* (under 4 of 256 no pixel shows: alpha_part) */
        return;
    }
    int32_t c = word32(r + R_C0) + (ka - k0) * m;
    const int32_t lim0 = (int32_t)i0 * Q8_ONE, lim1 = (int32_t)(i0 + in) * Q8_ONE;
    if (!tall && m == 0) { /* E201: level (FWFFT's lines' flat ends): every column alike, a row at a time */
        run_level(b, r, ka, kb, c, lim0, lim1);
        return;
    }
    const uint32_t fg = b->fg;
    const jim_rgb565 whole = (jim_rgb565)(fg | fg >> 16);
    const int step = tall ? 1 : b->stride, along = tall ? b->stride : 1;
    jim_rgb565 *line = b->px + mul16(ka - a0, along) - i0 * step;
    /* the first column's share, the whole ones', the last one's: slab() twice in the code, the ends' not inlined */
    if (ka == k0) {
        slab_end(line, step, c, v, lim0, lim1, (r[R_ENDS] & 0xFF) + 1, b);
        ka++, c += m, line += along;
    }
    for (int n = kb - ka + (kb < k1); n > 0; n--, c += m, line += along) {
        slab(line, step, c, v, lim0, lim1, Q8_ONE, fg, alpha, whole);
    }
    if (kb == k1 && ka <= kb) {
        slab_end(b->px + mul16(kb - a0, along) - i0 * step, step, c, v, lim0, lim1, (r[R_ENDS] >> 8) + 1, b);
    }
}

/* Runs (a frame's list plays them, list.c) in the box x0..x1-1, y0..y1-1, clipped to the canvas. */
void jim_path_runs(const jim_canvas *c, jim_rgb565 colour, int alpha, int x0, int y0, int x1, int y1,
                   const uint16_t *runs, int count)
{
    thin *b = wk.thin;
    if (!thin_set(b, c, colour, alpha, x0, y0, x1, y1)) {
        return;
    }
    const int top = b->y0, bottom = b->y0 + b->h;
    for (const uint16_t *r = runs, *const end = runs + count * JIM_RUN_WORDS; r < end; r += JIM_RUN_WORDS) {
        if ((int16_t)r[R_Y1] < top || (int16_t)r[R_Y0] >= bottom) {
            continue; /* E172: the run touches none of the box's rows: two comparisons */
        }
        run_draw(b, r);
    }
}

/* A segment's direction for the liner (E174): hw long (tx, ty), its slope off the nearer axis (m, Q16, signed as
 * dq / dp), steeper than 45 degrees or not, and the slab's half thickness hw x sqrt(1 + slope^2) (Q8) from a
 * polynomial (within 1.2e-4; a least-squares fit at Chebyshev nodes): no division beyond unit()'s one. */
typedef struct dir {
    int32_t tx, ty, m, v;
    int tall;
} dir;

static void direction(int32_t dx, int32_t dy, int32_t hw, dir *d)
{
    const int32_t ax = iabs(dx), ay = iabs(dy), big = ax > ay ? ax : ay, small = ax > ay ? ay : ax;
    const int32_t t = (int32_t)udiv16((uint32_t)small << 15, (uint32_t)big), u = (t * t) >> 15; /* Q15 */
    int32_t c = 1669;
    c = -6116 + ((c * u) >> 15);
    c = 11108 + ((c * u) >> 15);
    c = -16254 + ((c * u) >> 15);
    c = 32766 + ((c * u) >> 15); /* 1 / sqrt(1 + t^2), Q15: as unit() */
    int32_t q = -339;
    q = 1470 + ((q * u) >> 15);
    q = -3923 + ((q * u) >> 15);
    q = 16364 + ((q * u) >> 15);
    q = 32768 + ((q * u) >> 15); /* sqrt(1 + t^2), Q15 */
    const int32_t along = (hw * c + 16384) >> 15, across = (hw * ((c * t) >> 15) + 16384) >> 15;
    const int32_t x = ax > ay ? along : across, y = ax > ay ? across : along;
    d->tx = dx < 0 ? -x : x;
    d->ty = dy < 0 ? -y : y;
    d->tall = !(ax > ay);
    d->m = (dx ^ dy) < 0 ? -(t << 1) : t << 1;
    d->v = (hw * q + 16384) >> 15;
}

/* A stroke's segments as runs. */
typedef struct liner {
    const jim_canvas *list; /* written into its list, or drawn into the box */
    const thin *b;
    int32_t hw, hw2;
    int cap, join;
    int points, segments;
    int32_t fx, fy, px, py; /* the subpath's first point, the last point */
    dir first, last;        /* the first and the last segment's direction */
    int32_t sx, sy;         /* where the pending segment starts (its start's extension made) */
    int32_t fex, fey;       /* where the first segment ends: it is drawn last, when its start is known */
} liner;

/* A segment from a to b (Q8) of direction d, short enough for 32-bit products. */
static void run_piece(const liner *l, int32_t ax, int32_t ay, int32_t bx, int32_t by, const dir *d)
{
    const int tall = d->tall;
    int32_t p0 = tall ? ay : ax, q0 = tall ? ax : ay, p1 = tall ? by : bx;
    if (p0 > p1) {
        const int32_t t = p0;
        p0 = p1;
        p1 = t;
        q0 = tall ? bx : by;
    }
    const int32_t dp = p1 - p0;
    if (dp <= 0) {
        return;
    }
    const int k0 = (int)(p0 >> 8), k1 = (int)((p1 - 1) >> 8);
    const int one = k0 == k1; /* inside one column: its share of it */
    const int wa = one ? (int)dp : (k0 + 1) * Q8_ONE - (int)p0, wb = one ? (int)dp : (int)p1 - k1 * Q8_ONE;
    const int32_t m = d->m, v = d->v > 0x7FFF ? 0x7FFF : d->v;
    const int32_t c0 = q0 * 256 + (((k0 * Q8_ONE + Q8_ONE / 2 - p0) * m) >> 8);
    int y0 = k0, y1 = k1; /* the rows it touches: a steep run's own; a flat one's from its height at both ends */
    if (!tall) {
        const int32_t ce = c0 + (k1 - k0) * m, lo = ((c0 < ce ? c0 : ce) >> 8) - v, hi = ((c0 < ce ? ce : c0) >> 8) + v;
        y0 = (int)(lo >> 8);
        y1 = (int)((hi - 1) >> 8);
    }
    uint16_t own[JIM_RUN_WORDS];
    uint16_t *r = l->list ? jim_list_run(l->list, y0, y1 + 1) : own; /* E174: written in place in the list */
    if (!r) {
        return; /* the list is full: it overflows, and the frame is drawn without it */
    }
    r[R_K0] = (uint16_t)k0;
    r[R_K1] = (uint16_t)k1;
    r[R_ENDS] = (uint16_t)((wa - 1) | (wb - 1) << 8);
    r[R_V] = (uint16_t)(v | tall << 15);
    r[R_C0] = (uint16_t)c0;
    r[R_C0_HI] = (uint16_t)((uint32_t)c0 >> 16);
    r[R_M] = (uint16_t)m;
    r[R_M_HI] = (uint16_t)((uint32_t)m >> 16);
    r[R_Y0] = (uint16_t)y0;
    r[R_Y1] = (uint16_t)y1;
    if (!l->list) {
        run_draw(l->b, r);
    }
}

static int32_t run_pending[PENDING][4]; /* E200: the halves waiting, as edge's */

/* A segment from a to b (Q8) of direction d: halved until each part is under 128 px (products stay in 32 bits), the
 * parts in order. */
static void run_make(const liner *l, int32_t ax, int32_t ay, int32_t bx, int32_t by, const dir *d)
{
    int32_t (*const pending)[4] = wk.run;
    unsigned n = 0;
    for (;;) {
        if ((iabs(bx - ax) > 0x7000 || iabs(by - ay) > 0x7000) && n < PENDING) {
            const int32_t mx = ax + (bx - ax) / 2, my = ay + (by - ay) / 2;
            pending[n][0] = mx;
            pending[n][1] = my;
            pending[n][2] = bx;
            pending[n][3] = by;
            n++;
            bx = mx;
            by = my;
            continue;
        }
        run_piece(l, ax, ay, bx, by, d);
        if (n == 0) {
            return;
        }
        n--;
        ax = pending[n][0];
        ay = pending[n][1];
        bx = pending[n][2];
        by = pending[n][3];
    }
}

/* How far past a vertex both its segments run (Q8, of hw): the miter's length, hw x tan(turn / 2), to a square
 * corner's at most; nothing where a curve's segments just follow on (a turn under 29 degrees, both the same way
 * up: they split the column between them), a little where they change from columns to rows. */
static int32_t join_past(const liner *l, const dir *a, const dir *b)
{
    const int32_t dot = a->tx * b->tx + a->ty * b->ty, den = l->hw2 + dot;
    if (dot * 8 >= l->hw2 * 7) {
        return a->tall == b->tall ? 0 : 154;
    }
    if (den * 8 < l->hw2 || l->join == JIM_JOIN_BEVEL) { /* past the miter limit: cut off */
        return 0;
    }
    const int32_t cross = iabs(a->tx * b->ty - a->ty * b->tx);
    const int32_t k = cross >= den ? Q8_ONE : (int32_t)udiv16((uint32_t)cross << 8, (uint32_t)den);
    const int32_t most = l->join == JIM_JOIN_ROUND ? 160 : Q8_ONE;
    return k > most ? most : k;
}

static void liner_to(liner *l, int32_t x, int32_t y)
{
    if (l->points == 0) {
        l->fx = l->px = x;
        l->fy = l->py = y;
        l->points = 1;
        return;
    }
    int32_t dx = x - l->px, dy = y - l->py;
    if (dx == 0 && dy == 0) {
        return;
    }
    while (iabs(dx) > 0x7FFF || iabs(dy) > 0x7FFF) {
        dx /= 2;
        dy /= 2;
    }
    dir d;
    direction(dx, dy, l->hw, &d);
    if (l->segments == 0) {
        l->first = d;
    } else {
        const int32_t k = join_past(l, &l->last, &d);
        const int32_t ex = l->px + ((l->last.tx * k) >> 8), ey = l->py + ((l->last.ty * k) >> 8);
        if (l->segments == 1) {
            l->fex = ex;
            l->fey = ey;
        } else {
            run_make(l, l->sx, l->sy, ex, ey, &l->last);
        }
        l->sx = l->px - ((d.tx * k) >> 8);
        l->sy = l->py - ((d.ty * k) >> 8);
    }
    l->last = d;
    l->px = x;
    l->py = y;
    l->segments++;
}

static void liner_end(liner *l, int closed)
{
    if (l->segments > 0) {
        if (closed && (l->px != l->fx || l->py != l->fy)) {
            liner_to(l, l->fx, l->fy);
        }
        const int32_t k = closed ? join_past(l, &l->last, &l->first)
                                 : l->cap == JIM_CAP_SQUARE ? Q8_ONE : l->cap == JIM_CAP_ROUND ? 160 : 0;
        const int32_t ex = l->px + ((l->last.tx * k) >> 8), ey = l->py + ((l->last.ty * k) >> 8);
        const int32_t bx = l->fx - ((l->first.tx * k) >> 8), by = l->fy - ((l->first.ty * k) >> 8);
        if (l->segments == 1) {
            run_make(l, bx, by, ex, ey, &l->first);
        } else {
            run_make(l, l->sx, l->sy, ex, ey, &l->last);
            run_make(l, bx, by, l->fex, l->fey, &l->first);
        }
    }
    l->points = 0;
    l->segments = 0;
}

/* ---------------------------------------------------------------- walking a path */

/* ---------------------------------------------------------------- a solid fill (E180) */

/* A fill whose edge a stroke covers (Gears' black tops under their rims): the pixels whose centres are inside,
 * nonzero, and no edge shading, written as one plain fill a span. Each edge adds where it crosses the rows' centres
 * to its row; then each row's crossings, sorted, give the spans. A row with more crossings than it holds, or more
 * rows than SOLID_ROWS, and the fill is drawn the usual way instead. */
#define SOLID_ROWS 200 /* the tallest screen ('D', op1emu's 400 x 200) */
#define SOLID_CROSS 24
typedef struct solid_rows {
    int16_t at[SOLID_ROWS][SOLID_CROSS]; /* x (JIM_SUB, clamped to the canvas) times 2, plus 1 where the edge goes down */
    uint8_t n[SOLID_ROWS];
    int r0, r1, x_lo, x_hi; /* the rows held (screen rows), and x's clamp */
    int full;               /* a row overflowed */
} solid_rows;
static solid_rows core_solid;

/* 65536 / dy for an edge's height in JIM_SUB below SOLID_RECIP: a multiply for most edges instead of a division
 * (Blackfin has no divider). A constant table (E234: filled at the first solid fill until then, which an isolated
 * module's draw, in user mode, couldn't do), in SDRAM on the unit (L1 bank B is full). [1] is 1 as it was: not used
 * (a 1/16-pixel-tall edge crosses at most one centre, at along 0). */
#define SOLID_RECIP 256
#define RECIP(d) (uint16_t)((d) == 1 ? 1 : (65536 + (d) / 2) / ((d) ? (d) : 65537))
#define RECIP4(d) RECIP(d), RECIP((d) + 1), RECIP((d) + 2), RECIP((d) + 3)
#define RECIP16(d) RECIP4(d), RECIP4((d) + 4), RECIP4((d) + 8), RECIP4((d) + 12)
#if defined(__bfin__)
#define SDRAM_RODATA __attribute__((section(".sdram_rodata")))
#else
#define SDRAM_RODATA
#endif
static const uint16_t solid_recip[SOLID_RECIP] SDRAM_RODATA = {
    RECIP16(0),   RECIP16(16),  RECIP16(32),  RECIP16(48),  RECIP16(64),  RECIP16(80),  RECIP16(96),  RECIP16(112),
    RECIP16(128), RECIP16(144), RECIP16(160), RECIP16(176), RECIP16(192), RECIP16(208), RECIP16(224), RECIP16(240),
};

/* A crossing at x (JIM_SUB) in screen row r; 0: the row has no room for it. */
static inline int solid_cross(solid_rows *solid, int r, int32_t x, int down)
{
    x = x < solid->x_lo ? solid->x_lo : x > solid->x_hi ? solid->x_hi : x;
    const int i = r - solid->r0;
    if (solid->n[i] >= SOLID_CROSS) {
        solid->full = 1;
        return 0;
    }
    solid->at[i][solid->n[i]++] = (int16_t)(x * 2 + down);
    return 1;
}

/* E389: an edge of 16 px and more (an isometric box's sides) crosses row r's centre at x0 + (along dx) / dy, and
 * along goes up JIM_SUB a row: divided once (udiv16: the quotient is under |dx|), then stepped by (JIM_SUB |dx|) / dy
 * and its remainder: the same quotient, exactly. It was libgcc's division a row (about 200 cycles; an upright edge's
 * too, of nothing). Toward zero, as that division: the size is divided, the sign put back. A function of its own,
 * so the short edges' loop (a round shape's, most of them) keeps its registers; and on the unit beside the cold code
 * in SDRAM, compiled for speed (350 bytes that L1 doesn't have: in L1 it left 400 free). */
#if defined(__bfin__)
#define SOLID_SDRAM __attribute__((noinline, section(".text.unlikely.jim_solid_tall")))
#else
#define SOLID_SDRAM __attribute__((noinline))
#endif
static SOLID_SDRAM void solid_tall(solid_rows *solid, int r, int end, int32_t x0, int32_t y0, int32_t dx, int32_t dy,
                                   int down)
{
    const uint32_t size = (uint32_t)(dx < 0 ? -dx : dx), tall = (uint32_t)dy;
    const int32_t one = dx < 0 ? -1 : 1;
    int32_t x = x0, x_step = 0;
    uint32_t rem = 0, rem_step = 0;
    if (size) {
        const uint32_t n = (uint32_t)(r * JIM_SUB + JIM_SUB / 2 - y0) * size, q = udiv16(n, tall);
        const uint32_t q_step = udiv16(JIM_SUB * size, tall);
        x += one * (int32_t)q;
        rem = n - q * tall;
        x_step = one * (int32_t)q_step;
        rem_step = JIM_SUB * size - q_step * tall;
    }
    for (; r < end; r++) {
        if (!solid_cross(solid, r, x, down)) {
            return;
        }
        x += x_step;
        rem += rem_step;
        if (rem >= tall) {
            rem -= tall;
            x += one;
        }
    }
}

/* An edge, Q8, into the rows whose centres it crosses: y0 <= centre < y1, x where it crosses. */
static void solid_edge(int32_t x0, int32_t y0, int32_t x1, int32_t y1)
{
    solid_rows *const solid = wk.solid;
    x0 >>= 4; /* Q8 to JIM_SUB: within a sixteenth of a pixel is plenty for which pixel centre is in */
    y0 >>= 4;
    x1 >>= 4;
    y1 >>= 4;
    int down = 1;
    if (y1 < y0) {
        int32_t t = x0;
        x0 = x1;
        x1 = t;
        t = y0;
        y0 = y1;
        y1 = t;
        down = 0;
    }
    int r = (int)((y0 + JIM_SUB / 2 - 1) >> 4), end = (int)((y1 + JIM_SUB / 2 - 1) >> 4); /* centres in [y0, y1) */
    r = r < solid->r0 ? solid->r0 : r;
    end = end > solid->r1 ? solid->r1 : end;
    if (r >= end) {
        return;
    }
    const int32_t dx = x1 - x0, dy = y1 - y0;
    if (dy >= SOLID_RECIP) {
        solid_tall(solid, r, end, x0, y0, dx, dy, down);
        return;
    }
    const int32_t inv = solid_recip[dy];
    for (; r < end; r++) {
        const int32_t along = r * JIM_SUB + JIM_SUB / 2 - y0; /* 0 <= along < dy */
        if (!solid_cross(solid, r, x0 + (((((along * inv) >> 4) * dx) + 2048) >> 12), down)) {
            return;
        }
    }
}

typedef struct sink {
    int stroke; /* 1: outlined (the stroker); 2: thin (the liner); 3: a solid fill's edges */
    band *b;
    stroker st;
    liner ln;
    int32_t sx, sy, cx, cy; /* a fill's subpath start and pen */
} sink;

static void to(sink *k, int32_t x, int32_t y)
{
    if (k->stroke == 3) {
        solid_edge(k->cx, k->cy, x, y);
        k->cx = x;
        k->cy = y;
    } else if (k->stroke == 2) {
        liner_to(&k->ln, x, y);
    } else if (k->stroke) {
        stroke_to(&k->st, x, y);
    } else {
        line(k->b, k->cx, k->cy, x, y);
        k->cx = x;
        k->cy = y;
    }
}

static void finish(sink *k, int closed)
{
    if (k->stroke == 3) {
        solid_edge(k->cx, k->cy, k->sx, k->sy);
        k->cx = k->sx;
        k->cy = k->sy;
    } else if (k->stroke == 2) {
        liner_end(&k->ln, closed);
    } else if (k->stroke) {
        stroke_end(&k->st, closed);
    } else {
        line(k->b, k->cx, k->cy, k->sx, k->sy);
        k->cx = k->sx;
        k->cy = k->sy;
    }
}

/* A cubic, flattened by halving until each part is within TOL of its chord (3/4 of the control polygon's second
 * difference bounds the distance). Endpoints only: the first is the pen. E200: the second halves wait in
 * cubic_pending, not in recursive calls (as edge's), so the parts come out in the same order. */
static int32_t cubic_pending[9][9]; /* at most 8 halvings deep: 8 waiting */

static void cubic(sink *k, int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t x2, int32_t y2, int32_t x3, int32_t y3,
                  int depth)
{
    int32_t (*const pending)[9] = wk.cubic;
    unsigned n = 0;
    for (;;) {
        const int32_t a = iabs(x0 - 2 * x1 + x2) + iabs(y0 - 2 * y1 + y2);
        const int32_t b = iabs(x1 - 2 * x2 + x3) + iabs(y1 - 2 * y2 + y3);
        const int32_t dd = a > b ? a : b;
        if (depth >= 8 || 3 * dd <= 4 * TOL || n >= 9u) {
            to(k, x3, y3);
            if (n == 0) {
                return;
            }
            n--;
            const int32_t *w = pending[n];
            x0 = w[0], y0 = w[1], x1 = w[2], y1 = w[3], x2 = w[4], y2 = w[5], x3 = w[6], y3 = w[7], depth = (int)w[8];
            continue;
        }
        const int32_t ax = (x0 + x1) >> 1, ay = (y0 + y1) >> 1, mx = (x1 + x2) >> 1, my = (y1 + y2) >> 1;
        const int32_t cx = (x2 + x3) >> 1, cy = (y2 + y3) >> 1;
        const int32_t bx = (ax + mx) >> 1, by = (ay + my) >> 1, dx = (mx + cx) >> 1, dy = (my + cy) >> 1;
        const int32_t ex = (bx + dx) >> 1, ey = (by + dy) >> 1;
        int32_t *w = pending[n++]; /* the second half, for later */
        w[0] = ex, w[1] = ey, w[2] = dx, w[3] = dy, w[4] = cx, w[5] = cy, w[6] = x3, w[7] = y3, w[8] = depth + 1;
        x1 = ax, y1 = ay, x2 = bx, y2 = by, x3 = ex, y3 = ey; /* the first half, now (x0, y0 stay) */
        depth++;
    }
}

static inline int cubic_flat(int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t x2, int32_t y2, int32_t x3, int32_t y3,
                             int depth)
{
    const int32_t a = iabs(x0 - 2 * x1 + x2) + iabs(y0 - 2 * y1 + y2);
    const int32_t b = iabs(x1 - 2 * x2 + x3) + iabs(y1 - 2 * y2 + y3);
    return depth >= 8 || 3 * (a > b ? a : b) <= 4 * TOL; /* cubic()'s test */
}

/* E385: an outlined stroke's curve that can't reach the band: only its first and its last chord, the ones cubic()
 * would make (the first halves down to a flat one; the second halves likewise), not the chords between. The first
 * goes to the stroker as ever, so the segment before the curve gets its sides and its join exactly; the last is the
 * pending segment after, so the segment after the curve gets its join exactly. Every edge left out lies within the
 * stroke's reach of the curve's four points, outside the band's rows, where an edge adds nothing (edge()). 1: the
 * first chord's end, the last chord's start and the curve's end are left in wk.cubic[0]. 0: not done (one chord, or a first or last
 * chord of no length, which the stroker passes over): the caller flattens it. */
COLD int stroke_past(const band *b, int32_t x0, int32_t y0, const int16_t *w)
{
    const int32_t x1 = w[0] * 16, y1 = w[1] * 16, x2 = w[2] * 16, y2 = w[3] * 16, x3 = w[4] * 16, y3 = w[5] * 16;
    const int32_t top = b->top, bottom = b->bottom;
    if (b->inside || !((y0 <= top && y1 <= top && y2 <= top && y3 <= top) ||
                       (y0 >= bottom && y1 >= bottom && y2 >= bottom && y3 >= bottom))) {
        return 0;
    }
    if (cubic_flat(x0, y0, x1, y1, x2, y2, x3, y3, 0)) {
        return 0;
    }
    /* the curve's two halves, as cubic() halves it: a from its start, b to its end */
    int32_t ax1 = (x0 + x1) >> 1, ay1 = (y0 + y1) >> 1, bx2 = (x2 + x3) >> 1, by2 = (y2 + y3) >> 1;
    int32_t ax2, ay2, ax3, ay3, bx0, by0, bx1, by1;
    {
        const int32_t mx = (x1 + x2) >> 1, my = (y1 + y2) >> 1;
        ax2 = (ax1 + mx) >> 1, ay2 = (ay1 + my) >> 1;
        bx1 = (mx + bx2) >> 1, by1 = (my + by2) >> 1;
        ax3 = bx0 = (ax2 + bx1) >> 1, ay3 = by0 = (ay2 + by1) >> 1;
    }
    for (int depth = 1; !cubic_flat(x0, y0, ax1, ay1, ax2, ay2, ax3, ay3, depth); depth++) { /* the first halves */
        const int32_t px = (x0 + ax1) >> 1, py = (y0 + ay1) >> 1, mx = (ax1 + ax2) >> 1, my = (ay1 + ay2) >> 1;
        const int32_t cx = (ax2 + ax3) >> 1, cy = (ay2 + ay3) >> 1;
        const int32_t qx = (px + mx) >> 1, qy = (py + my) >> 1, dx = (mx + cx) >> 1, dy = (my + cy) >> 1;
        ax1 = px, ay1 = py, ax2 = qx, ay2 = qy, ax3 = (qx + dx) >> 1, ay3 = (qy + dy) >> 1;
    }
    for (int depth = 1; !cubic_flat(bx0, by0, bx1, by1, bx2, by2, x3, y3, depth); depth++) { /* the second halves */
        const int32_t px = (bx0 + bx1) >> 1, py = (by0 + by1) >> 1, mx = (bx1 + bx2) >> 1, my = (by1 + by2) >> 1;
        const int32_t cx = (bx2 + x3) >> 1, cy = (by2 + y3) >> 1;
        const int32_t qx = (px + mx) >> 1, qy = (py + my) >> 1, dx = (mx + cx) >> 1, dy = (my + cy) >> 1;
        bx0 = (qx + dx) >> 1, by0 = (qy + dy) >> 1, bx1 = dx, by1 = dy, bx2 = cx, by2 = cy;
    }
    if ((ax3 == x0 && ay3 == y0) || (bx0 == x3 && by0 == y3)) { /* the first chord (to a3), the last (from b0) */
        return 0;
    }
    int32_t *const out = wk.cubic[0]; /* cubic()'s own, idle now; not on the stack (E168), and no call from here, so
                                       * this adds nothing to the deepest chain of calls (check_stack.py) */
    out[0] = ax3, out[1] = ay3, out[2] = bx0, out[3] = by0, out[4] = x3, out[5] = y3;
    return 1;
}

/* The three points stroke_past() left, to the stroker: a small frame between walk() and stroke_to(). */
COLD void stroke_passed(stroker *s)
{
    const int32_t *at = wk.cubic[0];
    stroke_to(s, at[0], at[1]);
    at = wk.cubic[0];
    stroke_to(s, at[2], at[3]); /* for the chords between: beyond the band, never worked out */
    at = wk.cubic[0];
    stroke_to(s, at[4], at[5]);
}

/* The path's words (JIM_SUB) into the sink (Q8). */
static void walk(sink *k, const jim_path *p)
{
    const int16_t *w = p->words, *const end = w + p->used;
    int32_t x = 0, y = 0;
    int open = 0;
    while (w < end) {
        const int op = *w++;
        if (op == P_MOVE) {
            if (open) {
                finish(k, 0);
            }
            x = k->sx = k->cx = w[0] * 16;
            y = k->sy = k->cy = w[1] * 16;
            w += 2;
            if (k->stroke && k->stroke != 3) {
                to(k, x, y);
            }
            open = 1;
        } else if (op == P_LINE) {
            x = w[0] * 16;
            y = w[1] * 16;
            w += 2;
            to(k, x, y);
        } else if (op == P_CUBIC) {
            const int32_t x3 = w[4] * 16, y3 = w[5] * 16;
            if (k->stroke == 0 && !k->b->inside) {
                /* E377: a fill's curve wholly above or below the band (a curve lies within its four points) adds
                 * nothing to the band's rows: not flattened, the pen moved to its end. A fill wider than its cells
                 * hold in a strip is walked once a band (2 rows of a 300 px shape on the unit's 672 cells), and most
                 * of its curves are outside each. */
                const int32_t top = k->b->oy, bottom = k->b->oy + k->b->h, y1 = w[1] * 16, y2 = w[3] * 16;
                if ((y <= top && y1 <= top && y2 <= top && y3 <= top) ||
                    (y >= bottom && y1 >= bottom && y2 >= bottom && y3 >= bottom)) {
                    x = k->cx = x3;
                    y = k->cy = y3;
                    w += 6;
                    continue;
                }
            }
            if (k->stroke == 1 && stroke_past(k->b, x, y, w)) { /* E385 */
                stroke_passed(&k->st);
                x = x3;
                y = y3;
                w += 6;
                continue;
            }
            cubic(k, x, y, w[0] * 16, w[1] * 16, w[2] * 16, w[3] * 16, x3, y3, 0);
            x = x3;
            y = y3;
            w += 6;
        } else { /* P_CLOSE */
            finish(k, 1);
            open = 0;
        }
    }
    if (open) {
        finish(k, 0);
    }
}

/* How far a stroke reaches past its points (JIM_SUB), and a pixel for the filler's rounding. */
static int pad_of(const jim_style *s)
{
    return s ? s->width * (s->join == JIM_JOIN_MITER ? 2 : 1) + JIM_SUB : JIM_SUB;
}

static void draw(const jim_canvas *c, const jim_path *p, const jim_style *s, jim_rgb565 colour, int alpha)
{
    if (p->bad || !p->used || alpha <= 0 || (s && s->width <= 0)) {
        return;
    }
    const int pad = pad_of(s);
    if (s && s->width * 8 <= THIN_HW) { /* E170: a thin stroke, as runs */
        sink *const k = wk.k; /* not on the stack (E168); main loop only, one shape at a time */
        const int32_t thw = s->width * 8 < 8 ? 8 : s->width * 8;
        const int ux0 = (p->box[0] - pad) / JIM_SUB - 1, uy0 = (p->box[1] - pad) / JIM_SUB - 1;
        const int ux1 = (p->box[2] + pad) / JIM_SUB + 2, uy1 = (p->box[3] + pad) / JIM_SUB + 2;
        *k = (sink){ .stroke = 2 };
        k->ln = (liner){ .hw = thw, .hw2 = thw * thw, .cap = s->cap, .join = s->join };
        if (c->list) {
            if (uy1 > c->y0 && uy0 < c->y0 + c->height && jim_list_runs_begin(c, colour, alpha, ux0, ux1)) {
                k->ln.list = c;
                walk(k, p);
            }
            return;
        }
        if (thin_set(wk.thin, c, colour, alpha, ux0, uy0, ux1, uy1)) {
            k->ln.b = wk.thin;
            walk(k, p);
        }
        return;
    }
    if (c->list) {
        const int y0 = (p->box[1] - pad) / JIM_SUB - 1, y1 = (p->box[3] + pad) / JIM_SUB + 2;
        if (y1 > c->y0 && y0 < c->y0 + c->height) {
            jim_list_path(c, p, s, colour, alpha, y0, y1);
        }
        return;
    }
    /* The box's pixels, on the canvas. */
    const int ux0 = (p->box[0] - pad) / JIM_SUB - 1, uy0 = (p->box[1] - pad) / JIM_SUB - 1;
    const int ux1 = (p->box[2] + pad) / JIM_SUB + 2, uy1 = (p->box[3] + pad) / JIM_SUB + 2;
    int x0 = ux0, y0 = uy0, x1 = ux1, y1 = uy1;
    x0 = x0 < c->x0 ? c->x0 : x0;
    y0 = y0 < c->y0 ? c->y0 : y0;
    x1 = x1 > c->x0 + c->width ? c->x0 + c->width : x1;
    y1 = y1 > c->y0 + c->height ? c->y0 + c->height : y1;
    x1 = x1 > x0 + MAX_W ? x0 + MAX_W : x1; /* a canvas wider than MAX_W is drawn to that width */
    if (x0 >= x1 || y0 >= y1) {
        return;
    }
    band *b = wk.cells;
    if (!b->acc) {
        jim_path_scratch(0, 0);
    }
    const int bw = x1 - x0;
    b->stride = bw + 2;
    int rows = (int)udiv16(b->cap, (uint32_t)b->stride);
    rows = rows > MAX_ROWS ? MAX_ROWS : rows;
    if (rows < 1) {
        return; /* cells lent too few for a row (a module's jim_path_scratch) */
    }
    b->inside = x0 == ux0 && x1 == ux1 && y0 == uy0 && y1 == uy1 && y1 - y0 <= rows && bw <= LONG / Q8_ONE &&
                y1 - y0 <= LONG / Q8_ONE; /* no edge can be long */
    b->ox = (int32_t)x0 * Q8_ONE;
    b->w = (int32_t)bw * Q8_ONE;
    if (!b->ready) { /* each sweep leaves its rows like this again */
        for (int i = 0; i < MAX_ROWS; i++) {
            b->spans[i].lo = INT32_MAX;
            b->spans[i].hi = -1;
        }
        b->ready = 1;
    }
    int32_t hw = s ? (int32_t)s->width * 8 : 0; /* JIM_SUB width to Q8 half width */
    hw = hw > 2048 ? 2048 : hw < 8 ? 8 : hw;
    const int fine = hw > 1024 ? 2 : hw > 512 ? 1 : 0; /* round parts in steps of 45, 22.5 or 11.25 degrees */
    int sh = 0;
    while ((hw * hw) >> sh >= 16384) {
        sh++;
    }
    for (int y = y0; y < y1; y += rows) {
        b = wk.cells; /* read again, as k: neither held across the calls (the stack, E168) */
        b->rows = y + rows <= y1 ? rows : y1 - y;
        b->oy = (int32_t)y * Q8_ONE;
        b->h = (int32_t)b->rows * Q8_ONE;
        b->top = b->oy - pad * 16; /* pad: JIM_SUB; these: Q8 */
        b->bottom = b->oy + b->h + pad * 16;
        sink *const k = wk.k;
        *k = (sink){ .stroke = s != 0, .b = b };
        if (s) {
            k->st = (stroker){ .b = b, .hw = hw, .sh = sh, .cap = s->cap, .join = s->join,
                              .rc = fine == 2 ? 32138 : fine ? 30274 : 23170,
                              .rs = fine == 2 ? 6393 : fine ? 12540 : 23170,
                              .steps = fine == 2 ? 16 : fine ? 8 : 4 };
        }
        walk(k, p);
        sweep(b, c, x0, y, bw, colour, alpha);
    }
}

void jim_stroke(const jim_canvas *c, const jim_path *p, const jim_style *s)
{
    draw(c, p, s, s->colour, s->alpha);
}

void jim_fill_path(const jim_canvas *c, const jim_path *p, jim_rgb565 colour, int alpha)
{
    draw(c, p, 0, colour, alpha);
}

void jim_fill_path_solid(const jim_canvas *c, const jim_path *p, jim_rgb565 colour)
{
    if (p->bad || !p->used) {
        return;
    }
    int r0 = (p->box[1] + JIM_SUB / 2 - 1) >> 4, r1 = (p->box[3] + JIM_SUB / 2 - 1) >> 4;
    r0 = r0 < c->y0 ? c->y0 : r0;
    r1 = r1 > c->y0 + c->height ? c->y0 + c->height : r1;
    if (r0 >= r1 || (p->box[2] >> 4) < c->x0 || (p->box[0] >> 4) >= c->x0 + c->width) {
        return;
    }
    if (r1 - r0 > SOLID_ROWS) {
        draw(c, p, 0, colour, 256);
        return;
    }
    solid_rows *const solid = wk.solid;
    solid->r0 = r0;
    solid->r1 = r1;
    solid->x_lo = (c->x0 - 1) * JIM_SUB;
    solid->x_hi = (c->x0 + c->width + 1) * JIM_SUB;
    solid->full = 0;
    for (int i = 0; i < r1 - r0; i++) {
        solid->n[i] = 0;
    }
    sink *const k = wk.ks; /* not on the stack (E168) */
    *k = (sink){ .stroke = 3 };
    walk(k, p);
    if (solid->full) {
        draw(c, p, 0, colour, 256);
        return;
    }
    for (int i = 0; i < r1 - r0; i++) {
        int16_t *xs = solid->at[i];
        const int n = solid->n[i];
        for (int a = 1; a < n; a++) { /* a few crossings: an insertion sort, by x (the direction bit is below it) */
            const int16_t v = xs[a];
            int b = a - 1;
            while (b >= 0 && xs[b] > v) {
                xs[b + 1] = xs[b];
                b--;
            }
            xs[b + 1] = v;
        }
        int wind = 0, from = 0;
        for (int a = 0; a < n; a++) {
            const int x = xs[a] >> 1, before = wind;
            wind += (xs[a] & 1) ? 1 : -1;
            if (!before) {
                from = x;
            } else if (!wind) { /* pixels whose centres are in [from, x) */
                jim_fill(c, (from + JIM_SUB / 2 - 1) >> 4, r0 + i, (x + JIM_SUB / 2 - 1) >> 4, r0 + i + 1, colour);
            }
        }
    }
}

/* ---------------------------------------------------------------- the working state (E234) */

static sink core_k FAST_DATA, core_ks;
static int32_t core_pts[2 * 20] FAST_DATA;
#define CORE_AT                                                                                                        \
    { &core_k, &core_ks, &core_thin, &core_cells, edge_pending, run_pending, cubic_pending, &core_solid, own_words,     \
      OWN_WORDS, own_cells, JIM_PATH_CELLS, &own_clear, core_pts }
static path_at wk = CORE_AT;

/* An isolated module's: all of it in its draw window, and its cells after it. */
typedef struct path_window {
    sink k, ks;
    thin thin;
    band cells;
    int32_t edge[PENDING][4], run[PENDING][4], cubic[9][9];
    solid_rows solid;
    int own_clear;
    int32_t pts[2 * 20];
    int16_t words[OWN_WORDS];
} path_window;

/* Cold: once a call into an isolated module's drawing, not once a shape. */
__attribute__((cold)) int jim_path_work_use(void *mem, uint32_t bytes)
{
    static const path_at core SDRAM_RODATA = CORE_AT;
    if (!mem) {
        wk = core;
        return 0;
    }
    const uintptr_t a = ((uintptr_t)mem + 31u) & ~(uintptr_t)31u;
    const uint32_t lost = (uint32_t)(a - (uintptr_t)mem);
    if (bytes < lost + sizeof(path_window) + 4096u) {
        return -1;
    }
    path_window *w = (path_window *)a;
    uint32_t cap = (bytes - lost - (uint32_t)sizeof(path_window)) / 4u;
    cap = cap > JIM_PATH_CELLS ? JIM_PATH_CELLS : cap;
    w->cells.acc = 0; /* its cells lent at its first fill (jim_path_scratch), cleared then */
    w->cells.ready = 0;
    w->own_clear = 0;
    wk = (path_at){ &w->k, &w->ks, &w->thin, &w->cells, w->edge, w->run, w->cubic, &w->solid, w->words, OWN_WORDS,
                    (int32_t *)(void *)(w + 1), cap, &w->own_clear, w->pts };
    return 0;
}

uint32_t jim_path_work_bytes(void)
{
    return (uint32_t)sizeof(path_window) + 4096u + 32u;
}
