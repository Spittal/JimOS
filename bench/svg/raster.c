/*
 * An exact-area anti-aliased path filler and a stroker, in integers (a prototype for docs/plans/svg.md, E158).
 *
 * The filler is the signed-area accumulation font rasterizers use: each edge adds, to every pixel cell it crosses,
 * its signed height there times the share of the cell to the right of it; a running sum along a row then gives each
 * pixel's exact coverage (nonzero winding, clamped at one). Cells are kept for a band of rows of the shape's box at a
 * time, in a borrowed buffer (idle_scratch on the unit: 12.8 KB). Each row remembers the columns it touched, so the
 * sweep reads only those, and clears them as it reads.
 *
 * The stroker turns a polyline into polygons accumulated into the same cells: a quad per segment, a join at each
 * vertex (miter, round or bevel), a cap at each open end (butt, round, square), all wound the same way. Shared edges
 * cancel exactly; where two quads overlap inside a turn the sum is clamped at one.
 *
 * Units: the scene's JIM_SUB (1/16 px); inside, Q8 (1/256 px); coverage Q16 (65536: a whole pixel).
 */
#include "svgp.h"

#define Q8_ONE 256
#define LONG (128 * Q8_ONE) /* an edge longer than this is split: products stay in 32 bits */
#define MAX_ROWS 160
#define TOL 24              /* flatness, Q8: about 0.1 px */

typedef struct band {
    int32_t *acc;
    int stride;
    int32_t ox, oy, w, h; /* Q8, the band's origin and size */
    int rows;
    int16_t lo[MAX_ROWS], hi[MAX_ROWS];
    uint32_t groups[MAX_ROWS][2]; /* a bit for each 8 cells touched: the sweep skips the rest (a ring's inside) */
} band;

static inline int32_t iabs(int32_t v)
{
    return v < 0 ? -v : v;
}

/* Floor division whose quotient fits 16 bits (|n| < d x 2^16, 0 < d < 2^16), with its remainder (0..d-1): sixteen
 * steps of shift and subtract. The library's division takes 32 steps a call (about 200 cycles in the simulator),
 * and GCC calls it again for a remainder written as n - q x d. */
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

static inline void touch(band *b, int row, int lo, int hi)
{
    for (int g = lo >> 3; g <= hi >> 3; g++) {
        b->groups[row][g >> 5] |= 1u << (g & 31);
    }
    if (lo < b->lo[row]) {
        b->lo[row] = (int16_t)lo;
    }
    if (hi > b->hi[row]) {
        b->hi[row] = (int16_t)hi;
    }
}

/* An edge's slope |dy/dx| (Q8, at most 256 counts: a whole pixel a column), worked out only if a piece of it crosses a column: a division costs about 200
 * cycles in the simulator (bench_svg), a multiply 7. */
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
        const int fx = (int)(((xa + xb) >> 1) - (ca << 8));
        a[ca] += d * (Q8_ONE - fx);
        a[ca + 1] += d * fx;
        touch(b, row, ca, ca + 1);
        return;
    }
    /* Across cells ca..cb: split at each column, each part's height from the slope; the last takes what is left, so
     * the heights sum to d exactly and the row's sum returns to zero. */
    const uint32_t g = slope_of(sl);
    const int ad = d < 0 ? -d : d, sgn = d < 0 ? -1 : 1;
    const int u0 = (int)(((ca + 1) << 8) - xa); /* 1..256 */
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
    const int v1 = (int)(xb - (cb << 8)); /* 1..256 */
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
    /* Left of the band: a vertical at x = 0 (it still covers what is right of it). Crossing an edge: split there. */
    /* Strictly across: a piece ending on the side (x = 0) isn't split again (fuzzing found that loop). */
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
    if (y0 < 0) {
        x0 += (-y0 * dx) / dy;
        y0 = 0;
    }
    if (y1 > b->h) {
        x1 -= ((y1 - b->h) * dx) / dy;
        y1 = b->h;
    }
    if (y0 >= y1) {
        return;
    }
    dx = x1 - x0;
    dy = y1 - y0;
    slope sl = { UINT32_MAX, iabs(dx), dy };
    int row = (int)(y0 >> 8);
    const int last = (int)((y1 - 1) >> 8);
    if (row == last) { /* within a row: no division unless it crosses a column */
        piece(b, row, x0, x1, dir * (int)dy, &sl);
        return;
    }
    /* x at each row's bottom: x0 + (Y - y0) dx / dy, stepped exactly with a remainder: two divisions an edge, the
     * remainders by multiplying back. */
    const int32_t Y = (int32_t)(row + 1) << 8;
    const int32_t num = (Y - y0) * dx;
    int32_t rem, sr = 0, sq = 0;
    const int32_t q = div16(num, dy, &rem); /* |q| <= |dx| < 2^14 */
    if (last > row + 1) { /* a whole row between: dy > 256, so |256 dx / dy| < 2^14 */
        sq = div16(dx * 256, dy, &sr);
    }
    int32_t xa = x0, xb = x0 + q;
    piece(b, row, xa, xb, dir * (int)(Y - y0), &sl);
    for (row++; row < last; row++) {
        xa = xb;
        xb += sq;
        rem += sr;
        if (rem >= dy) {
            xb++;
            rem -= dy;
        }
        piece(b, row, xa, xb, dir * Q8_ONE, &sl);
    }
    piece(b, last, xb, x1, dir * (int)(y1 - ((int32_t)last << 8)), &sl);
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
    int16_t rc, rs;  /* the arcs' step: a rotation, Q15 */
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

/* The chain of points about P from v0 to v1 (relative, hw long), drawn as edges from v0 to v1 or, `back`, from v1 to
 * v0. `kind`: 0 straight, 1 the miter point m between, 2 an arc turning sgn, 3 through P itself, 4 an arc of
 * max_steps points. */
static void chain(stroker *s, int32_t px, int32_t py, int32_t v0x, int32_t v0y, int32_t v1x, int32_t v1y, int kind,
                  int32_t mx, int32_t my, int sgn, int max_steps, int back)
{
    int32_t pts[2 * 20];
    int n = 0;
    pts[n++] = v0x;
    pts[n++] = v0y;
    if (kind == 1) {
        pts[n++] = mx;
        pts[n++] = my;
    } else if (kind == 3) {
        pts[n++] = 0;
        pts[n++] = 0;
    } else if (kind == 2 || kind == 4) { /* 4: exactly max_steps points (half a turn: a cap) */
        int32_t x = v0x, y = v0y;
        for (int k = 0; k < max_steps && n < 2 * 19; k++) {
            rotate(s, sgn, &x, &y);
            if (kind == 2 && (x * v1y - y * v1x) * sgn <= 0) { /* reached or passed v1 */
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
    int kind = 0;
    int32_t mx = 0, my = 0;
    if (dot < hw2 - (hw2 >> 6)) { /* more than about 10 degrees: a real join */
        if (s->join == SVGP_ROUND_JOIN) {
            kind = 2;
        } else if (s->join == SVGP_MITER && (hw2 + dot) * 8 >= hw2) { /* the miter limit, 4 */
            const int32_t d4 = (hw2 + dot) >> 2;
            const int32_t k = (hw2 << 6) / (d4 ? d4 : 1); /* hw^2 / (hw^2 + dot), Q8 */
            mx = ((ax + bx) * k) >> 8;
            my = ((ay + by) * k) >> 8;
            kind = 1;
        }
    }
    if (left_inside) {
        chain(s, px, py, ax, ay, bx, by, 3, 0, 0, 0, 0, 0);                        /* left: through P */
        chain(s, px, py, -ax, -ay, -bx, -by, kind, -mx, -my, sgn, s->steps, 1);     /* right: the join, backward */
    } else {
        chain(s, px, py, ax, ay, bx, by, kind, mx, my, sgn, s->steps, 0);          /* left: the join */
        chain(s, px, py, -ax, -ay, -bx, -by, 3, 0, 0, 0, 0, 1);                    /* right: through P, backward */
    }
}

/* A cap at P from P + n round to P - n, out along t (hw long, pointing away). */
static void cap(stroker *s, int32_t px, int32_t py, int32_t nx, int32_t ny, int32_t tx, int32_t ty)
{
    if (s->cap == SVGP_SQUARE) {
        line(s->b, px + nx, py + ny, px + nx + tx, py + ny + ty);
        line(s->b, px + nx + tx, py + ny + ty, px - nx + tx, py - ny + ty);
        line(s->b, px - nx + tx, py - ny + ty, px - nx, py - ny);
    } else if (s->cap == SVGP_ROUND) {
        const int sgn = (nx * ty - ny * tx) > 0 ? 1 : -1; /* the way from n that passes t */
        chain(s, px, py, nx, ny, -nx, -ny, 4, 0, 0, sgn, s->steps - 1, 0);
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
        dx >>= 1;
        dy >>= 1;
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
            const int sh = hw2 >= 32768 ? 6 : 0, num = hw2 >> sh;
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

/* ---------------------------------------------------------------- paths */

enum { FILL, STROKE, POINTS };

typedef struct transform {
    int on;
    int cos, sin, px, py, dx, dy;
} transform;

typedef struct sink {
    int mode;
    band *b;
    stroker st;
    int32_t sx, sy, cx, cy; /* a fill's subpath start and pen */
    /* POINTS */
    jim_point *points;
    int count, max, total;
    void (*fn)(const jim_point *, int, int, void *);
    void *arg;
} sink;

static void to(sink *k, int32_t x, int32_t y)
{
    switch (k->mode) {
    case FILL:
        line(k->b, k->cx, k->cy, x, y);
        k->cx = x;
        k->cy = y;
        break;
    case STROKE: stroke_to(&k->st, x, y); break;
    default:
        if (k->count < k->max) {
            k->points[k->count++] = (jim_point){ (int16_t)(x >> 4), (int16_t)(y >> 4) };
            k->total++;
        }
    }
}

static void start(sink *k, int32_t x, int32_t y)
{
    k->sx = k->cx = x;
    k->sy = k->cy = y;
    if (k->mode != FILL) {
        to(k, x, y);
    }
}

static void finish(sink *k, int closed)
{
    switch (k->mode) {
    case FILL:
        line(k->b, k->cx, k->cy, k->sx, k->sy);
        k->cx = k->sx;
        k->cy = k->sy;
        break;
    case STROKE: stroke_end(&k->st, closed); break;
    default:
        if (k->count > 1) {
            k->fn(k->points, k->count, closed, k->arg);
        }
        k->count = 0;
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

static void map(const transform *t, int x, int y, int32_t *X, int32_t *Y)
{
    if (t->on) {
        const int rx = x - t->px, ry = y - t->py;
        const int nx = t->px + ((rx * t->cos) >> 15) - ((ry * t->sin) >> 15);
        const int ny = t->py + ((rx * t->sin) >> 15) + ((ry * t->cos) >> 15);
        x = nx;
        y = ny;
    }
    *X = (int32_t)(x + t->dx) * 16;
    *Y = (int32_t)(y + t->dy) * 16;
}

/* Walk a path (scene words, JIM_SUB units) into a sink. A bad op ends the walk. */
static void walk(sink *k, const int16_t *w, const transform *t)
{
    int32_t x = 0, y = 0;
    int open = 0, any = 0;
    for (;;) {
        const int op = *w++;
        if ((op == SVGP_LINE || op == SVGP_CUBIC) && !open && any) { /* after a close, without a move: from there */
            start(k, x, y);
            open = 1;
        }
        if (op == SVGP_MOVE) {
            if (open) {
                finish(k, 0);
            }
            map(t, w[0], w[1], &x, &y);
            w += 2;
            start(k, x, y);
            open = any = 1;
        } else if (op == SVGP_LINE && open) {
            map(t, w[0], w[1], &x, &y);
            w += 2;
            to(k, x, y);
        } else if (op == SVGP_CUBIC && open) {
            int32_t x1, y1, x2, y2, x3, y3;
            map(t, w[0], w[1], &x1, &y1);
            map(t, w[2], w[3], &x2, &y2);
            map(t, w[4], w[5], &x3, &y3);
            w += 6;
            cubic(k, x, y, x1, y1, x2, y2, x3, y3, 0);
            x = x3;
            y = y3;
        } else if (op == SVGP_CLOSE && open) {
            finish(k, 1);
            open = 0;
            x = k->sx;
            y = k->sy;
        } else if (op == SVGP_CLOSE) {
            continue;
        } else {
            if (open) {
                finish(k, 0);
            }
            return;
        }
    }
}

static int clip_box(const jim_canvas *c, const int16_t *box, int *x0, int *y0, int *x1, int *y1)
{
    *x0 = box[0] >> 4;
    *y0 = box[1] >> 4;
    *x1 = (box[2] >> 4) + 2;
    *y1 = (box[3] >> 4) + 2;
    *x0 = *x0 < c->x0 ? c->x0 : *x0;
    *y0 = *y0 < c->y0 ? c->y0 : *y0;
    *x1 = *x1 > c->x0 + c->width ? c->x0 + c->width : *x1;
    *y1 = *y1 > c->y0 + c->height ? c->y0 + c->height : *y1;
    return *x0 < *x1 && *y0 < *y1;
}

static void render(const svgp_raster *r, const jim_canvas *c, const int16_t *box, const int16_t *path,
                   const transform *t, int mode, int width, int capk, int joink, jim_rgb565 colour, int alpha)
{
    int x0, y0, x1, y1;
    if (alpha <= 0 || !clip_box(c, box, &x0, &y0, &x1, &y1)) {
        return;
    }
    const int bw = x1 - x0, stride = bw + 2;
    int rows = (int)(r->cells / (uint32_t)stride);
    rows = rows > MAX_ROWS ? MAX_ROWS : rows;
    if (rows < 1) {
        return;
    }
    band b;
    b.acc = r->acc;
    b.stride = stride;
    b.ox = (int32_t)x0 << 8;
    b.w = (int32_t)bw << 8;
    for (int i = 0; i < rows; i++) { /* each sweep leaves its rows like this again */
        b.lo[i] = INT16_MAX;
        b.groups[i][0] = b.groups[i][1] = 0;
        b.hi[i] = -1;
    }
    int32_t hw = (int32_t)width * 8; /* JIM_SUB width to Q8 half width */
    hw = hw > 1024 ? 1024 : hw < 16 ? 16 : hw;
    for (int y = y0; y < y1; y += rows) {
        b.rows = y + rows <= y1 ? rows : y1 - y;
        b.oy = (int32_t)y << 8;
        b.h = (int32_t)b.rows << 8;
        sink k = { .mode = mode, .b = &b };
        k.st = (stroker){ .b = &b, .hw = hw, .cap = capk, .join = joink, .rc = (int16_t)(hw <= 512 ? 23170 : 30274),
                          .rs = (int16_t)(hw <= 512 ? 23170 : 12540), .steps = hw <= 512 ? 4 : 8 };
        walk(&k, path, t);
        sweep(&b, c, x0, y, bw, colour, alpha);
    }
}

static void path_box(const int16_t *w, int pad, int16_t *box)
{
    int x0 = INT16_MAX, y0 = INT16_MAX, x1 = INT16_MIN, y1 = INT16_MIN;
    for (;;) {
        const int op = *w++;
        const int n = op == SVGP_MOVE || op == SVGP_LINE ? 1 : op == SVGP_CUBIC ? 3 : 0;
        if (op == SVGP_END || op > SVGP_CLOSE) {
            break;
        }
        for (int i = 0; i < n; i++, w += 2) {
            x0 = w[0] < x0 ? w[0] : x0;
            x1 = w[0] > x1 ? w[0] : x1;
            y0 = w[1] < y0 ? w[1] : y0;
            y1 = w[1] > y1 ? w[1] : y1;
        }
    }
    box[0] = (int16_t)(x0 - pad);
    box[1] = (int16_t)(y0 - pad);
    box[2] = (int16_t)(x1 + pad);
    box[3] = (int16_t)(y1 + pad);
}

static const transform none = { 0, 0, 0, 0, 0, 0, 0 };

void svgp_fill_path(const svgp_raster *r, const jim_canvas *c, const int16_t *path, jim_rgb565 colour, int alpha)
{
    int16_t box[4];
    path_box(path, 16, box);
    render(r, c, box, path, &none, FILL, 0, 0, 0, colour, alpha);
}

void svgp_stroke_path(const svgp_raster *r, const jim_canvas *c, const int16_t *path, int width, int capk, int joink,
                      jim_rgb565 colour, int alpha)
{
    int16_t box[4];
    path_box(path, (int16_t)(width * (joink == SVGP_MITER ? 2 : 1) + 16), box);
    render(r, c, box, path, &none, STROKE, width, capk, joink, colour, alpha);
}

int svgp_flatten(const int16_t *path, jim_point *points, int max, void (*fn)(const jim_point *, int, int, void *),
                 void *arg)
{
    sink k = { .mode = POINTS, .points = points, .max = max, .fn = fn, .arg = arg };
    walk(&k, path, &none);
    return k.total;
}

/* ---------------------------------------------------------------- the scene */

static transform transform_of(const svgp_shape *sh)
{
    transform t = { 0, sh->cos, sh->sin, sh->px, sh->py, sh->dx, sh->dy };
    t.on = sh->cos != 0 || sh->sin != 0;
    return t;
}

void svgp_update_box(const svgp_scene *s, svgp_shape *sh)
{
    const int16_t *w = s->words + sh->path;
    int x0 = INT16_MAX, y0 = INT16_MAX, x1 = INT16_MIN, y1 = INT16_MIN;
    const transform t = transform_of(sh);
    for (;;) {
        const int op = *w++;
        const int n = op == SVGP_MOVE || op == SVGP_LINE ? 1 : op == SVGP_CUBIC ? 3 : 0;
        if (op == SVGP_END || op > SVGP_CLOSE) {
            break;
        }
        for (int i = 0; i < n; i++, w += 2) {
            int32_t X, Y;
            map(&t, w[0], w[1], &X, &Y);
            X >>= 4;
            Y >>= 4;
            x0 = X < x0 ? (int)X : x0;
            x1 = X > x1 ? (int)X : x1;
            y0 = Y < y0 ? (int)Y : y0;
            y1 = Y > y1 ? (int)Y : y1;
        }
    }
    const int pad = (sh->has_stroke ? sh->width * (sh->join == SVGP_MITER ? 2 : 1) : 0) + 16;
    sh->box[0] = (int16_t)(x0 - pad);
    sh->box[1] = (int16_t)(y0 - pad);
    sh->box[2] = (int16_t)(x1 + pad);
    sh->box[3] = (int16_t)(y1 + pad);
}

void svgp_draw(const svgp_raster *r, const jim_canvas *c, const svgp_scene *s)
{
    for (unsigned i = 0; i < s->count; i++) {
        const svgp_shape *sh = &s->shapes[i];
        if (sh->hidden || !sh->alpha) {
            continue;
        }
        const int16_t *path = s->words + sh->path;
        const transform t = transform_of(sh);
        const int alpha = sh->alpha + (sh->alpha >> 7); /* 0..256 */
        if (sh->has_fill) {
            render(r, c, sh->box, path, &t, FILL, 0, 0, 0, sh->fill, alpha);
        }
        if (sh->has_stroke) {
            render(r, c, sh->box, path, &t, STROKE, sh->width, sh->cap, sh->join, sh->stroke, alpha);
        }
    }
}

static int name_is(const char *names, unsigned index, const char *name)
{
    const char *p = names;
    for (unsigned i = 0; i < index; i++) {
        while (*p++) {
        }
    }
    return jim_str_equal(p, name);
}

int svgp_find(const svgp_scene *s, const char *name, void (*fn)(svgp_shape *, void *), void *arg)
{
    int found = 0;
    for (unsigned i = 0; i < s->count; i++) {
        svgp_shape *sh = &s->shapes[i];
        if ((sh->id && name_is(s->names, sh->id - 1u, name)) || (sh->group && name_is(s->names, sh->group - 1u, name))) {
            fn(sh, arg);
            found++;
        }
    }
    return found;
}
