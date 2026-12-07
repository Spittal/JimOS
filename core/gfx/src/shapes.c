/*
 * Lines and polygons in fixed point (docs/plans/engine-series.md, "What the unit needs to draw these"): an
 * anti-aliased line with a width, blended in one colour, and a polygon filled at pixel centres. Coordinates are in
 * JIM_SUB units (1/16 pixel). No floats, no divisions per pixel, 32-bit products only.
 *
 * The line: along its major axis, each pixel column (or row) whose centre lies in [start, end) is covered across the
 * minor axis by a box of the line's width measured square to it (along the minor axis it is width x sqrt(1 +
 * slope^2)): each pixel gets the part of the box inside it. Half-open, so a polyline's segments of one direction don't
 * cover their shared column twice.
 */
#include "jim/gfx.h"

#include "list.h"

#define LIMIT (1024 * JIM_SUB) /* a coordinate further off than 1024 pixels isn't drawn (keeps products in 32 bits) */

static int within(int v)
{
    return v > -LIMIT && v < LIMIT;
}

/* RGB565 split so one 32-bit multiply blends all three channels: green high, red and blue low. */
static uint32_t spread(jim_rgb565 c)
{
    return ((uint32_t)c | ((uint32_t)c << 16)) & 0x07E0F81Fu;
}

void jim_blend(jim_rgb565 *pixel, jim_rgb565 colour, int alpha)
{
    if (alpha <= 0) {
        return;
    }
    if (alpha >= 256) {
        *pixel = colour;
        return;
    }
    /* 0..32: each channel times it stays in its lane (green, 6 bits at bit 21, reaches bit 31) */
    const uint32_t a = (uint32_t)alpha >> 3;
    const uint32_t mixed = ((spread(colour) * a + spread(*pixel) * (32u - a)) >> 5) & 0x07E0F81Fu;
    *pixel = (jim_rgb565)(mixed | (mixed >> 16));
}

/* A line's settings and the canvas's bounds widened by its width (JIM_SUB units): a segment wholly outside is
 * rejected with four comparisons, before any call or division (a scene drawn a strip at a time rejects most). */
typedef struct pen {
    const jim_canvas *c;
    int top, bottom, left, right;
    int width, alpha;
    jim_rgb565 colour;
    uint32_t fg;
} pen;

static void pen_set(pen *p, const jim_canvas *c, int width, jim_rgb565 colour, int alpha)
{
    p->c = c;
    p->width = width;
    p->alpha = alpha;
    p->colour = colour;
    p->fg = spread(colour);
    p->top = c->y0 * JIM_SUB - width;
    p->bottom = (c->y0 + c->height) * JIM_SUB + width;
    p->left = c->x0 * JIM_SUB - width;
    p->right = (c->x0 + c->width) * JIM_SUB + width;
}

static inline int misses(const pen *p, int x0, int y0, int x1, int y1)
{
    return (y0 < p->top && y1 < p->top) || (y0 >= p->bottom && y1 >= p->bottom) || (x0 < p->left && x1 < p->left) ||
           (x0 >= p->right && x1 >= p->right);
}

#if defined(__GNUC__)
#define ALWAYS_INLINE inline __attribute__((always_inline))
#else
#define ALWAYS_INLINE inline
#endif

/* `cover` (0..16 of a pixel) of the pen's colour over a pixel. */
static ALWAYS_INLINE void put(const pen *p, jim_rgb565 *pixel, int cover)
{
    const uint32_t a = (uint32_t)(cover * p->alpha) >> 7; /* 0..32 */
    if (a >= 32) {
        *pixel = p->colour;
    } else if (a) {
        const uint32_t mixed = ((p->fg * a + spread(*pixel) * (32u - a)) >> 5) & 0x07E0F81Fu;
        *pixel = (jim_rgb565)(mixed | (mixed >> 16));
    }
}

/*
 * One segment along its major axis, a0 <= a1, |b1 - b0| <= a1 - a0: each column whose centre is in [a0, a1) gets the
 * box [centre - half, centre + half) across, each pixel the part of it that falls in that pixel (exact area: the
 * coverages sum to the width). Specialised by `steep` (compiled twice), so one step is a constant. The column's first
 * covered pixel is followed from column to column (it moves at most one), so no multiply finds it.
 */
static ALWAYS_INLINE void run(const pen *p, int a0, int b0, int a1, int b1, const int steep)
{
    const jim_canvas *c = p->c;
    const int m_lo = steep ? c->y0 : c->x0, m_hi = steep ? c->y0 + c->height : c->x0 + c->width;
    int first = (a0 - JIM_SUB / 2 + JIM_SUB - 1) >> 4, last = (a1 - JIM_SUB / 2 + JIM_SUB - 1) >> 4; /* last excl. */
    first = first < m_lo ? m_lo : first;
    last = last > m_hi ? m_hi : last;
    if (first >= last) {
        return; /* no column's centre: a point, or a sliver between two */
    }
    const int slope = (int)(((int32_t)(b1 - b0) * 32768) / (a1 - a0)); /* Q15, |slope| <= 1 */
    /* sqrt(1 + slope^2), Q15, as 1 + (sqrt 2 - 1) slope^2: within 1.8 %, no root to take */
    const int sec = 32768 + ((((slope * slope) >> 15) * 13573) >> 15);
    const int half = (p->width * sec) >> 16; /* half the width, along the minor axis */
    const int n_lo = steep ? c->x0 : c->y0, n_hi = steep ? c->x0 + c->width : c->y0 + c->height;
    const int stride = c->stride;
    int32_t centre = ((int32_t)b0 << 15) + (int32_t)(first * JIM_SUB + JIM_SUB / 2 - a0) * slope; /* Q15 of JIM_SUB */
    const int32_t step = slope * JIM_SUB;
    int n = (int)((centre >> 15) - half) >> 4; /* the first covered pixel across */
    jim_rgb565 *at = steep ? c->pixels + (first - c->y0) * stride + (n - c->x0)
                           : c->pixels + (n - c->y0) * stride + (first - c->x0);
    for (int m = first; m < last; m++, centre += step, at += steep ? stride : 1) {
        const int mid = (int)(centre >> 15), top = mid - half, bottom = mid + half;
        const int n0 = top >> 4, n1 = (bottom - 1) >> 4;
        if (n0 > n) {
            n++;
            at += steep ? 1 : stride;
        } else if (n0 < n) {
            n--;
            at -= steep ? 1 : stride;
        }
        const int across = steep ? 1 : stride;
        if (n0 >= n_lo && n1 < n_hi) { /* the whole column on the canvas */
            if (n0 == n1) {
                put(p, at, bottom - top);
            } else {
                put(p, at, ((n0 + 1) << 4) - top);
                jim_rgb565 *q = at + across;
                for (int k = n0 + 1; k < n1; k++, q += across) {
                    put(p, q, JIM_SUB);
                }
                put(p, q, bottom - (n1 << 4));
            }
        } else { /* across the canvas's edge: each pixel tested */
            jim_rgb565 *q = at;
            for (int k = n0; k <= n1; k++, q += across) {
                if (k >= n_lo && k < n_hi) {
                    const int lo = top > k << 4 ? top : k << 4, hi = bottom < (k + 1) << 4 ? bottom : (k + 1) << 4;
                    put(p, q, hi - lo);
                }
            }
        }
    }
}

static void run_flat(const pen *p, int a0, int b0, int a1, int b1)
{
    run(p, a0, b0, a1, b1, 0);
}

static void run_steep(const pen *p, int a0, int b0, int a1, int b1)
{
    run(p, a0, b0, a1, b1, 1);
}

static void stroke(const pen *p, int x0, int y0, int x1, int y1)
{
    if (!within(x0) || !within(y0) || !within(x1) || !within(y1)) {
        return;
    }
    const int dx = x1 - x0, dy = y1 - y0;
    if ((dy < 0 ? -dy : dy) > (dx < 0 ? -dx : dx)) {
        if (dy < 0) {
            run_steep(p, y1, x1, y0, x0);
        } else {
            run_steep(p, y0, x0, y1, x1);
        }
    } else if (dx < 0) {
        run_flat(p, x1, y1, x0, y0);
    } else if (dx > 0) {
        run_flat(p, x0, y0, x1, y1);
    }
}

void jim_line(const jim_canvas *c, int x0, int y0, int x1, int y1, int width, jim_rgb565 colour, int alpha)
{
    if (alpha <= 0 || width <= 0) {
        return;
    }
    if (c->list) {
        const jim_point two[2] = { { (int16_t)x0, (int16_t)y0 }, { (int16_t)x1, (int16_t)y1 } };
        if (within(x0) && within(y0) && within(x1) && within(y1)) {
            jim_list_points(c, two, 2, 0, width, colour, alpha);
        }
        return;
    }
    pen p;
    pen_set(&p, c, width, colour, alpha);
    if (!misses(&p, x0, y0, x1, y1)) {
        stroke(&p, x0, y0, x1, y1);
    }
}

void jim_polyline(const jim_canvas *c, const jim_point *points, int count, int closed, int width,
                  jim_rgb565 colour, int alpha)
{
    if (alpha <= 0 || width <= 0 || count < 2) {
        return;
    }
    if (c->list) {
        jim_list_points(c, points, count, closed, width, colour, alpha);
        return;
    }
    pen p;
    pen_set(&p, c, width, colour, alpha);
    const int segments = closed && count > 2 ? count : count - 1;
    for (int i = 0; i < segments; i++) {
        const jim_point a = points[i], b = points[i + 1 == count ? 0 : i + 1];
        if (!misses(&p, a.x, a.y, b.x, b.y)) {
            stroke(&p, a.x, a.y, b.x, b.y);
        }
    }
}

/* Rows are filled in bands of BAND: each edge is walked once a band, its crossings put in its rows' buckets, so a row
 * doesn't test every edge and a crossing costs an add, not a division. */
#define BAND 8       /* 512 bytes of buckets on the stack */
#define CROSSINGS 32 /* a row crosses at most this many edges (more are dropped: a gap, never a stray span) */

void jim_polygon(const jim_canvas *c, const jim_point *points, int count, jim_rgb565 colour)
{
    if (count < 3) {
        return;
    }
    if (c->list) {
        jim_list_points(c, points, count, 1, 0, colour, 256);
        return;
    }
    int top = points[0].y, bottom = points[0].y;
    for (int i = 0; i < count; i++) {
        if (!within(points[i].x) || !within(points[i].y)) {
            return;
        }
        top = points[i].y < top ? points[i].y : top;
        bottom = points[i].y > bottom ? points[i].y : bottom;
    }
    /* Rows whose centre is in [top, bottom). */
    int first = (top - JIM_SUB / 2 + JIM_SUB - 1) >> 4, last = (bottom - JIM_SUB / 2 + JIM_SUB - 1) >> 4;
    first = first < c->y0 ? c->y0 : first;
    last = last > c->y0 + c->height ? c->y0 + c->height : last;
    for (int band = first; band < last; band += BAND) {
        const int end = band + BAND < last ? band + BAND : last;
        int16_t xs[BAND][CROSSINGS];
        uint8_t n[BAND] = { 0 };
        for (int i = 0, j = count - 1; i < count; j = i++) {
            int ya = points[j].y, yb = points[i].y, xa = points[j].x, xb = points[i].x;
            if (ya == yb) {
                continue;
            }
            if (ya > yb) {
                int t = ya;
                ya = yb;
                yb = t;
                t = xa;
                xa = xb;
                xb = t;
            }
            /* The rows whose centre is in [ya, yb): half-open, so each vertex counts once. */
            int r0 = (ya - JIM_SUB / 2 + JIM_SUB - 1) >> 4, r1 = (yb - JIM_SUB / 2 + JIM_SUB - 1) >> 4;
            r0 = r0 < band ? band : r0;
            r1 = r1 > end ? end : r1;
            if (r0 >= r1) {
                continue;
            }
            const int32_t slope = ((int32_t)(xb - xa) << 12) / (yb - ya); /* x a row of JIM_SUB, Q12 per unit */
            int32_t x = ((int32_t)xa << 12) + slope * (r0 * JIM_SUB + JIM_SUB / 2 - ya);
            const int32_t step = r1 - r0 > 1 ? slope * JIM_SUB : 0; /* more than a row: yb - ya > JIM_SUB, no overflow */
            for (int r = r0; r < r1; r++, x += step) {
                const int row = r - band;
                if (n[row] < CROSSINGS) {
                    xs[row][n[row]++] = (int16_t)(x >> 12);
                }
            }
        }
        for (int y = band; y < end; y++) {
            int16_t *x = xs[y - band];
            const int m = n[y - band];
            for (int a = 1; a < m; a++) { /* insertion sort: a handful a row */
                const int16_t v = x[a];
                int k = a;
                while (k > 0 && x[k - 1] > v) {
                    x[k] = x[k - 1];
                    k--;
                }
                x[k] = v;
            }
            jim_rgb565 *row = c->pixels + (y - c->y0) * c->stride - c->x0;
            for (int k = 0; k + 1 < m; k += 2) { /* even-odd: pixels whose centre is in [x[k], x[k+1]) */
                int x0 = (x[k] - JIM_SUB / 2 + JIM_SUB - 1) >> 4, x1 = (x[k + 1] - JIM_SUB / 2 + JIM_SUB - 1) >> 4;
                x0 = x0 < c->x0 ? c->x0 : x0;
                x1 = x1 > c->x0 + c->width ? c->x0 + c->width : x1;
                for (int px = x0; px < x1; px++) {
                    row[px] = colour;
                }
            }
        }
    }
}
