/*
 * A smooth curve through points: a Catmull-Rom spline, added to a path as cubic Beziers. For a picture kept as
 * tables of a few points a shape (Hot Tub's cat, E367; Toad, E368; docs/drawing.md, "A portrait"). Header only
 * (static inline, no export: the module ABI is untouched), integer, in the path's own units (JIM_SUB to a pixel).
 */
#ifndef JIM_SPLINE_H
#define JIM_SPLINE_H

#include <stdint.h>

#include "jim/path.h"

typedef struct jim_pt16 {
    int16_t x, y;
} jim_pt16;

/* `count` stretches of the curve through `p`, from point `from`: of a closed loop of `n` points (`loop`), or of an
 * open run (its end points are their own neighbours, so it leaves and arrives straight). `move`: begin a subpath at
 * the first point, else go on from the pen, which is there. A whole loop: from 0, count n, then jim_close; a whole
 * open run: from 0, count n - 1. A run of a loop lies exactly on the loop's own curve. */
static inline void jim_spline(jim_path *path, const jim_pt16 *p, int n, int loop, int from, int count, int move)
{
    for (int k = 0; k < count; k++) {
        int i0 = from + k - 1, i1 = from + k, i2 = from + k + 1, i3 = from + k + 2;
        if (loop) {
            i0 = (i0 + n) % n, i1 %= n, i2 %= n, i3 %= n;
        } else {
            i0 = i0 < 0 ? 0 : i0;
            i3 = i3 > n - 1 ? n - 1 : i3;
        }
        if (k == 0 && move) {
            jim_move(path, p[i1].x, p[i1].y);
        }
        jim_curve_to(path, p[i1].x + (p[i2].x - p[i0].x) / 6, p[i1].y + (p[i2].y - p[i0].y) / 6,
                     p[i2].x - (p[i3].x - p[i1].x) / 6, p[i2].y - (p[i3].y - p[i1].y) / 6, p[i2].x, p[i2].y);
    }
}

/* The same stretches as straight pieces, two a stretch: through each point and each stretch's middle (the Bezier's
 * own: (p1 + p2) / 2 + ((p2 - p0) - (p3 - p1)) / 16). Where the points are a few pixels to some tens apart this is
 * as round to the eye, and a path's cost goes with its pieces (docs/drawing.md, speed 3): a curve is cut into several
 * more (E370: Hot Tub's and Toad's frames). */
static inline void jim_spline_lines(jim_path *path, const jim_pt16 *p, int n, int loop, int from, int count, int move)
{
    for (int k = 0; k < count; k++) {
        int i0 = from + k - 1, i1 = from + k, i2 = from + k + 1, i3 = from + k + 2;
        if (loop) {
            i0 = (i0 + n) % n, i1 %= n, i2 %= n, i3 %= n;
        } else {
            i0 = i0 < 0 ? 0 : i0;
            i3 = i3 > n - 1 ? n - 1 : i3;
        }
        if (k == 0 && move) {
            jim_move(path, p[i1].x, p[i1].y);
        }
        jim_line_to(path, (p[i1].x + p[i2].x) / 2 + ((p[i2].x - p[i0].x) - (p[i3].x - p[i1].x)) / 16,
                    (p[i1].y + p[i2].y) / 2 + ((p[i2].y - p[i0].y) - (p[i3].y - p[i1].y)) / 16);
        jim_line_to(path, p[i2].x, p[i2].y);
    }
}

#endif
