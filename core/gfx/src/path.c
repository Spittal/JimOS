/*
 * Paths (jim/path.h, docs/plans/svg.md, E158 and E165): an exact-area anti-aliased filler and a stroker, in integers.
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
 */
#include "jim/path.h"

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

enum { P_MOVE = 1, P_LINE, P_CUBIC, P_CLOSE };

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

void jim_path_begin(jim_path *p, int16_t *words, int max_words)
{
    *p = (jim_path){ .words = words, .max = max_words, .box = { INT16_MAX, INT16_MAX, INT16_MIN, INT16_MIN } };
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

/* Floor division whose quotient fits 16 bits (|n| < d x 2^16, 0 < d < 2^16), with its remainder (0..d-1): sixteen
 * steps of shift and subtract. The library's division takes 32 steps a call (about 200 cycles in the simulator),
 * and GCC calls it again for a remainder written as n - q x d (E158). */
static inline int32_t div16(int32_t n, int32_t d, int32_t *rem)
{
    uint32_t un = n < 0 ? (uint32_t)-n : (uint32_t)n, ud = (uint32_t)d << 15, q = 0;
    for (int i = 0; i < 16; i++) {
        q <<= 1;
        if (un >= ud) {
            un -= ud;
            q |= 1u;
        }
        ud >>= 1;
    }
    if (n >= 0) {
        *rem = (int32_t)un;
        return (int32_t)q;
    }
    *rem = un ? d - (int32_t)un : 0;
    return un ? -(int32_t)q - 1 : -(int32_t)q;
}

static uint32_t isqrt(uint32_t v)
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

/* ---------------------------------------------------------------- the accumulation */

typedef struct band {
    int32_t acc[JIM_PATH_CELLS];
    int stride;
    int32_t ox, oy, w, h; /* Q8, the band's origin and size */
    int rows;
    int16_t lo[MAX_ROWS], hi[MAX_ROWS];
    uint32_t groups[MAX_ROWS][2]; /* a bit for each 8 cells touched: the sweep skips the rest (a ring's inside) */
} band;

static band cells; /* main loop only; on the unit in cached SDRAM with the rest of core/gfx's state (op1.ld) */

static inline void touch(band *b, int row, int lo, int hi)
{
    for (int g = lo >> 3; g <= hi >> 3; g++) {
        b->groups[row][g >> 5] |= 1u << (g & 31);
    }
    b->lo[row] = lo < b->lo[row] ? (int16_t)lo : b->lo[row];
    b->hi[row] = hi > b->hi[row] ? (int16_t)hi : b->hi[row];
}

/* An edge's slope |dy/dx| (Q8, at most 256: a whole pixel a column), worked out only if a piece of it crosses a
 * column: a division costs about 200 cycles in the simulator, a multiply 7. */
typedef struct slope {
    uint32_t g;
    int32_t adx, dy;
} slope;

static uint32_t slope_of(slope *s)
{
    if (s->g == UINT32_MAX) {
        int32_t r;
        s->g = s->dy >= s->adx ? 256u : (uint32_t)div16(s->dy * 256, s->adx, &r);
    }
    return s->g;
}

/* A piece of an edge inside one row: from x a to x b (Q8, inside [0, w]), signed height d (Q8). */
static void piece(band *b, int row, int32_t xa, int32_t xb, int d, slope *sl)
{
    int32_t *a = b->acc + row * b->stride;
    if (xa > xb) {
        const int32_t t = xa;
        xa = xb;
        xb = t;
    }
    const int ca = (int)(xa >> 8), cb = (int)((xb - 1) >> 8);
    if (cb <= ca) { /* one cell: its share right of the piece's middle */
        const int fx = (int)(((xa + xb) >> 1) - ca * Q8_ONE);
        a[ca] += d * (Q8_ONE - fx);
        a[ca + 1] += d * fx;
        touch(b, row, ca, ca + 1);
        return;
    }
    /* Across cells ca..cb: split at each column, each part's height from the slope; the last takes what is left, so
     * the heights sum to d exactly and the row's sum returns to zero. */
    const uint32_t g = slope_of(sl);
    const int ad = d < 0 ? -d : d, sgn = d < 0 ? -1 : 1;
    const int u0 = (int)((ca + 1) * Q8_ONE - xa); /* 1..256 */
    int dy = (int)((g * (uint32_t)u0) >> 8);
    dy = dy > ad ? ad : dy;
    int t = (dy * u0) >> 1;
    a[ca] += sgn * t;
    a[ca + 1] += sgn * (dy * Q8_ONE - t);
    int used = dy;
    const int full = (int)g;
    for (int k = ca + 1; k < cb; k++) {
        const int f = used + full > ad ? ad - used : full;
        used += f;
        a[k] += sgn * f * (Q8_ONE / 2);
        a[k + 1] += sgn * f * (Q8_ONE / 2);
    }
    dy = ad - used;
    const int v1 = (int)(xb - cb * Q8_ONE); /* 1..256 */
    t = (dy * v1) >> 1;
    a[cb] += sgn * (dy * Q8_ONE - t);
    a[cb + 1] += sgn * t;
    touch(b, row, ca, cb + 1);
}

/* An edge, band-relative Q8, in its direction (down adds coverage, up takes it). */
static void edge(band *b, int32_t x0, int32_t y0, int32_t x1, int32_t y1)
{
    if (y0 == y1) {
        return;
    }
    int32_t dx = x1 - x0, dy = y1 - y0;
    if (dx > LONG || dx < -LONG || dy > LONG || dy < -LONG) {
        const int32_t mx = x0 + dx / 2, my = y0 + dy / 2;
        edge(b, x0, y0, mx, my);
        edge(b, mx, my, x1, y1);
        return;
    }
    if ((y0 <= 0 && y1 <= 0) || (y0 >= b->h && y1 >= b->h) || (x0 >= b->w && x1 >= b->w)) {
        return; /* nothing to the right of a cell past the band's width is drawn */
    }
    /* Left of the band: a vertical at x = 0 (it still covers what is right of it). Crossing a side: split there,
     * strictly across (a piece ending on the side isn't split again). The band's sides are the same for every strip. */
    if ((x0 < 0 && x1 > 0) || (x0 > 0 && x1 < 0)) {
        const int32_t yc = y0 + (-x0 * dy) / dx;
        edge(b, x0, y0, 0, yc);
        edge(b, 0, yc, x1, y1);
        return;
    }
    if ((x0 < b->w && x1 > b->w) || (x0 > b->w && x1 < b->w)) {
        const int32_t yc = y0 + ((b->w - x0) * dy) / dx;
        edge(b, x0, y0, b->w, yc);
        edge(b, b->w, yc, x1, y1);
        return;
    }
    if (x0 <= 0 && x1 <= 0) {
        x0 = x1 = 0;
    }
    int dir = 1;
    if (y0 > y1) {
        int32_t t = x0;
        x0 = x1;
        x1 = t;
        t = y0;
        y0 = y1;
        y1 = t;
        dir = -1;
    }
    dx = x1 - x0;
    dy = y1 - y0;
    slope sl = { UINT32_MAX, iabs(dx), dy };
    const int first = (int)(y0 >> 8), last = (int)((y1 - 1) >> 8); /* rows, floor */
    if (first == last) { /* within a row: no division unless it crosses a column */
        piece(b, first, x0, x1, dir * (int)dy, &sl);
        return;
    }
    /* x where the edge crosses row boundary Y is x0 + floor((Y - y0) dx / dy): stepped from boundary to boundary
     * exactly with a remainder. Above the band the walk starts at the band's top boundary, computed by the same
     * formula, so a row's piece is the same whichever band or strip draws it. */
    int32_t rem, sr = 0, sq = 0;
    if (last - first >= 2) { /* a whole row between: dy > 256, so |256 dx / dy| < 2^15 */
        sq = div16(dx * 256, dy, &sr);
    }
    int row = first < 0 ? 0 : first;
    const int end = last < b->rows - 1 ? last : b->rows - 1;
    const int32_t top = (int32_t)row * Q8_ONE;
    int32_t xa = x0, xb, yt = y0;
    if (first < 0) {
        xa = x0 + div16((top - y0) * dx, dy, &rem); /* |q| <= |dx| < 2^15 */
        yt = top;
        xb = xa + sq;
        rem += sr;
        if (rem >= dy) {
            xb++;
            rem -= dy;
        }
    } else {
        xb = x0 + div16((top + Q8_ONE - y0) * dx, dy, &rem);
    }
    for (;;) {
        const int32_t bottom = (int32_t)(row + 1) * Q8_ONE;
        if (row == last) {
            piece(b, row, xa, x1, dir * (int)(y1 - yt), &sl);
            return;
        }
        piece(b, row, xa, xb, dir * (int)(bottom - yt), &sl);
        if (row == end) {
            return;
        }
        row++;
        yt = bottom;
        xa = xb;
        xb += sq;
        rem += sr;
        if (rem >= dy) {
            xb++;
            rem -= dy;
        }
    }
}

static inline void line(band *b, int32_t x0, int32_t y0, int32_t x1, int32_t y1)
{
    edge(b, x0 - b->ox, y0 - b->oy, x1 - b->ox, y1 - b->oy);
}

/* `al` (0..32) of the colour over a pixel. */
static inline void blend(jim_rgb565 *px, jim_rgb565 colour, uint32_t fg, uint32_t al)
{
    if (al >= 32) {
        *px = colour;
    } else if (al) {
        const uint32_t bg = ((uint32_t)*px | ((uint32_t)*px << 16)) & 0x07E0F81Fu;
        const uint32_t m = ((fg * al + bg * (32u - al)) >> 5) & 0x07E0F81Fu;
        *px = (jim_rgb565)(m | (m >> 16));
    }
}

static inline uint32_t alpha_of(int32_t s, int alpha)
{
    int32_t cover = s < 0 ? -s : s;
    cover = cover > 65536 ? 65536 : cover;
    return ((uint32_t)(cover >> 8) * (uint32_t)alpha + 1024u) >> 11; /* 0..32 */
}

/* The band's coverage, row by row, blended in `colour` over the canvas at (x, y). Groups of 8 cells no edge touched
 * are skipped when the running sum is zero, and blended at one coverage when it isn't (a fill's inside). */
static void sweep(band *b, const jim_canvas *c, int x, int y, int bw, jim_rgb565 colour, int alpha)
{
    const uint32_t fg = ((uint32_t)colour | ((uint32_t)colour << 16)) & 0x07E0F81Fu;
    for (int row = 0; row < b->rows; row++) {
        if (b->lo[row] > b->hi[row]) {
            continue;
        }
        int32_t *a = b->acc + row * b->stride;
        jim_rgb565 *px = c->pixels + (y + row - c->y0) * c->stride + (x - c->x0);
        int32_t s = 0;
        const int lo = b->lo[row], hi = b->hi[row];
        for (int g = lo >> 3; g <= hi >> 3; g++) {
            const int k0 = g << 3, k1 = (k0 + 8 < bw ? k0 + 8 : bw);
            if (b->groups[row][g >> 5] & (1u << (g & 31))) {
                const int e = k0 + 8 < hi + 1 ? k0 + 8 : hi + 1;
                for (int k = k0 < lo ? lo : k0; k < e; k++) {
                    s += a[k];
                    a[k] = 0;
                    if (k < bw) {
                        blend(&px[k], colour, fg, alpha_of(s, alpha));
                    }
                }
            } else if (s) {
                const uint32_t al = alpha_of(s, alpha);
                for (int k = k0; k < k1; k++) {
                    blend(&px[k], colour, fg, al);
                }
            }
        }
        b->groups[row][0] = b->groups[row][1] = 0;
        b->lo[row] = INT16_MAX;
        b->hi[row] = -1;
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
    int cap, join;
    int32_t rc, rs;  /* the arcs' step: a rotation, Q15 */
    int steps;       /* steps in half a turn */
    int32_t fx, fy;  /* the subpath's first point */
    int32_t px, py;  /* the last point */
    int32_t fnx, fny, fdx, fdy; /* the first segment's normal and direction, both hw long */
    int32_t lnx, lny, ldx, ldy; /* the last segment's */
    int32_t lx, ly, rx, ry;     /* where the pending segment's left and right sides start */
    int points, segments;
} stroker;

/* (dx, dy) scaled to hw long: one square root, one division. */
static void unit(int32_t dx, int32_t dy, int32_t hw, int32_t *tx, int32_t *ty)
{
    const uint32_t len = isqrt((uint32_t)(dx * dx) + (uint32_t)(dy * dy)); /* each under 2^30 */
    if (!len) {
        *tx = *ty = 0;
        return;
    }
    int32_t r;
    const int32_t inv = len >= (uint32_t)hw ? div16(hw << 15, (int32_t)len, &r) /* |d| <= len: d x inv <= hw 2^15 */
                                            : (int32_t)(((uint32_t)hw << 15) / len);
    *tx = (dx * inv) >> 15;
    *ty = (dy * inv) >> 15;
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
static void chain(stroker *s, int32_t px, int32_t py, int32_t v0x, int32_t v0y, int32_t v1x, int32_t v1y, int kind,
                  int32_t mx, int32_t my, int sgn, int max_steps, int back)
{
    int32_t pts[2 * 20];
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
            const int32_t d4 = (hw2 + dot) >> 2;
            const int32_t k = (hw2 << 6) / (d4 ? d4 : 1); /* hw^2 / (hw^2 + dot), Q8 */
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

/* A cap at P from P + n round to P - n, out along t (hw long, pointing away). */
static void cap(stroker *s, int32_t px, int32_t py, int32_t nx, int32_t ny, int32_t tx, int32_t ty)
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
static void stroke_to(stroker *s, int32_t x, int32_t y)
{
    if (s->points == 0) {
        s->fx = s->px = x;
        s->fy = s->py = y;
        s->points = 1;
        return;
    }
    int32_t dx = x - s->px, dy = y - s->py;
    if (dx == 0 && dy == 0) {
        return;
    }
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
            const int sh = hw2 >= (1 << 21) ? 8 : hw2 >= 32768 ? 6 : 0, num = hw2 >> sh; /* keeps d under 2^16 */
            int32_t r;
            const int32_t k = div16(num << 8, (hw2 + dot) >> sh, &r); /* Q8, at most 171 */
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
}

/* ---------------------------------------------------------------- walking a path */

typedef struct sink {
    int stroke;
    band *b;
    stroker st;
    int32_t sx, sy, cx, cy; /* a fill's subpath start and pen */
} sink;

static void to(sink *k, int32_t x, int32_t y)
{
    if (k->stroke) {
        stroke_to(&k->st, x, y);
    } else {
        line(k->b, k->cx, k->cy, x, y);
        k->cx = x;
        k->cy = y;
    }
}

static void finish(sink *k, int closed)
{
    if (k->stroke) {
        stroke_end(&k->st, closed);
    } else {
        line(k->b, k->cx, k->cy, k->sx, k->sy);
        k->cx = k->sx;
        k->cy = k->sy;
    }
}

/* A cubic, flattened by halving until each part is within TOL of its chord (3/4 of the control polygon's second
 * difference bounds the distance). Endpoints only: the first is the pen. */
static void cubic(sink *k, int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t x2, int32_t y2, int32_t x3, int32_t y3,
                  int depth)
{
    const int32_t a = iabs(x0 - 2 * x1 + x2) + iabs(y0 - 2 * y1 + y2);
    const int32_t b = iabs(x1 - 2 * x2 + x3) + iabs(y1 - 2 * y2 + y3);
    const int32_t dd = a > b ? a : b;
    if (depth >= 8 || 3 * dd <= 4 * TOL) {
        to(k, x3, y3);
        return;
    }
    const int32_t ax = (x0 + x1) >> 1, ay = (y0 + y1) >> 1, mx = (x1 + x2) >> 1, my = (y1 + y2) >> 1;
    const int32_t cx = (x2 + x3) >> 1, cy = (y2 + y3) >> 1;
    const int32_t bx = (ax + mx) >> 1, by = (ay + my) >> 1, dx = (mx + cx) >> 1, dy = (my + cy) >> 1;
    const int32_t ex = (bx + dx) >> 1, ey = (by + dy) >> 1;
    cubic(k, x0, y0, ax, ay, bx, by, ex, ey, depth + 1);
    cubic(k, ex, ey, dx, dy, cx, cy, x3, y3, depth + 1);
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
            if (k->stroke) {
                stroke_to(&k->st, x, y);
            }
            open = 1;
        } else if (op == P_LINE) {
            x = w[0] * 16;
            y = w[1] * 16;
            w += 2;
            to(k, x, y);
        } else if (op == P_CUBIC) {
            const int32_t x3 = w[4] * 16, y3 = w[5] * 16;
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
    if (c->list) {
        const int y0 = (p->box[1] - pad) / JIM_SUB - 1, y1 = (p->box[3] + pad) / JIM_SUB + 2;
        if (y1 > c->y0 && y0 < c->y0 + c->height) {
            jim_list_path(c, p, s, colour, alpha, y0, y1);
        }
        return;
    }
    /* The box's pixels, on the canvas. */
    int x0 = (p->box[0] - pad) / JIM_SUB - 1, y0 = (p->box[1] - pad) / JIM_SUB - 1;
    int x1 = (p->box[2] + pad) / JIM_SUB + 2, y1 = (p->box[3] + pad) / JIM_SUB + 2;
    x0 = x0 < c->x0 ? c->x0 : x0;
    y0 = y0 < c->y0 ? c->y0 : y0;
    x1 = x1 > c->x0 + c->width ? c->x0 + c->width : x1;
    y1 = y1 > c->y0 + c->height ? c->y0 + c->height : y1;
    x1 = x1 > x0 + MAX_W ? x0 + MAX_W : x1; /* a canvas wider than MAX_W is drawn to that width */
    if (x0 >= x1 || y0 >= y1) {
        return;
    }
    band *b = &cells;
    const int bw = x1 - x0;
    b->stride = bw + 2;
    int rows = JIM_PATH_CELLS / b->stride;
    rows = rows > MAX_ROWS ? MAX_ROWS : rows;
    b->ox = (int32_t)x0 * Q8_ONE;
    b->w = (int32_t)bw * Q8_ONE;
    for (int i = 0; i < rows; i++) { /* each sweep leaves its rows like this again */
        b->lo[i] = INT16_MAX;
        b->hi[i] = -1;
        b->groups[i][0] = b->groups[i][1] = 0;
    }
    int32_t hw = s ? (int32_t)s->width * 8 : 0; /* JIM_SUB width to Q8 half width */
    hw = hw > 2048 ? 2048 : hw < 8 ? 8 : hw;
    const int fine = hw > 1024 ? 2 : hw > 512 ? 1 : 0; /* round parts in steps of 45, 22.5 or 11.25 degrees */
    for (int y = y0; y < y1; y += rows) {
        b->rows = y + rows <= y1 ? rows : y1 - y;
        b->oy = (int32_t)y * Q8_ONE;
        b->h = (int32_t)b->rows * Q8_ONE;
        sink k = { .stroke = s != 0, .b = b };
        if (s) {
            k.st = (stroker){ .b = b, .hw = hw, .cap = s->cap, .join = s->join,
                              .rc = fine == 2 ? 32138 : fine ? 30274 : 23170,
                              .rs = fine == 2 ? 6393 : fine ? 12540 : 23170,
                              .steps = fine == 2 ? 16 : fine ? 8 : 4 };
        }
        walk(&k, p);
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
