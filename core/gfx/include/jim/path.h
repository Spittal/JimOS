/*
 * Paths: thin anti-aliased line art in the OP-1's style (docs/further-reading/plans/svg.md, E165). Build a path in your own words,
 * then stroke or fill it, as on monome norns or in cairo:
 *
 *   int16_t words[64];
 *   jim_path p;
 *   jim_path_begin(&p, words, 64);
 *   jim_move(&p, 10 * JIM_SUB, 20 * JIM_SUB);
 *   jim_line_to(&p, 40 * JIM_SUB, 20 * JIM_SUB);
 *   jim_arc(&p, 40 * JIM_SUB, 30 * JIM_SUB, 10 * JIM_SUB, -JIM_DEG(90), JIM_DEG(90));
 *   jim_stroke(c, &p, &JIM_STYLE(JIM_WHITE));
 *
 * Coordinates are JIM_SUB units (1/16 pixel, jim/gfx.h): pixel (x, y) covers x..x+1, so a 1-px line on a pixel
 * row runs along y + 8. Every pixel gets the exact share of it the shape covers (fills nonzero). A path with a point
 * further than 1024 pixels out, or more words than it was given, draws nothing.
 *
 * The only way JimOS draws lines, curves and shapes (E168). Cost: bench_path.c; on the unit Gears' whole picture, a few
 * thousand edges, takes about 21 ms: a screen that moves every frame draws only what moved where it can.
 * Drawing uses one static buffer of cells (16 KB, SDRAM on the unit): main loop only, never the audio path.
 */
#ifndef JIM_PATH_H
#define JIM_PATH_H

#include "jim/gfx.h"

typedef struct jim_path {
    int16_t *words; /* ops and points (path.c) */
    int max, used;
    int bad;               /* ran out of words, or a point too far out: draws nothing */
    int16_t x, y, sx, sy;  /* the pen and where its subpath began */
    int open;              /* a subpath is open (the pen is down) */
    int16_t box[4];        /* the points' bounds, x0 y0 x1 y1 */
} jim_path;

/* Angles are in 1/65536 of a turn from the +x axis, clockwise on the screen (y is down): JIM_DEG(90) points down. */
#define JIM_TURN 65536
#define JIM_DEG(d) ((int)((d) * JIM_TURN / 360))

/* `words` null: the library's own (1024 words, about 330 points), shared: build and draw one such path at a time. */
void jim_path_begin(jim_path *p, int16_t *words, int max_words);
void jim_move(jim_path *p, int x, int y);
void jim_line_to(jim_path *p, int x, int y);
void jim_curve_to(jim_path *p, int x1, int y1, int x2, int y2, int x3, int y3); /* a cubic Bezier */
/* An arc of the circle about (cx, cy), radius r, from angle a0 to a1: clockwise if a1 > a0, else anticlockwise; at
 * most a turn. It continues the subpath with a line to its start, or begins one there. */
void jim_arc(jim_path *p, int cx, int cy, int r, int a0, int a1);
void jim_close(jim_path *p);
void jim_circle(jim_path *p, int cx, int cy, int r);                       /* a closed subpath of its own */
void jim_rect_path(jim_path *p, int x, int y, int w, int h, int radius);   /* closed; radius 0: square corners */

enum { JIM_CAP_BUTT, JIM_CAP_ROUND, JIM_CAP_SQUARE };
enum { JIM_JOIN_MITER, JIM_JOIN_ROUND, JIM_JOIN_BEVEL }; /* miter limit 4, as SVG's default */

typedef struct jim_style {
    int width;         /* JIM_SUB units, 1/16..16 px; 24 (1.5 px) is the OP-1's own line */
    int cap, join;
    jim_rgb565 colour;
    int alpha;         /* 0..256 (256: opaque) */
} jim_style;

/* The house style: 1.5 px, butt caps, miter joins, opaque. Change a field after: s.cap = JIM_CAP_ROUND. */
#define JIM_STYLE(colour) ((jim_style){ 24, JIM_CAP_BUTT, JIM_JOIN_MITER, (colour), 256 })

/* Whether `p`'s words are a path as the calls above build them (ops and points in their counts, every point within
 * reach, `used` within `max`): 1, with its box and pen set again from them; 0 and `bad` set otherwise. For a path built
 * by code the core doesn't trust (an isolated module's, ADR 0019), before it is drawn. */
int jim_path_check(jim_path *p);
/* Lend the filler faster memory for its cells (E168): `bytes` of it, cleared here, used until the next call; null:
 * its own again (16 KB, SDRAM on the unit). The unit's core lends the strip buffer's spare L1 during a present
 * (E173). Fills and strokes wider than 2.5 px use it; thin strokes blend straight onto the canvas (E174). */
void jim_path_scratch(void *cells, uint32_t bytes);

/* The path's outline at the style's width: open subpaths get caps, closed ones joins all round. */
void jim_stroke(const jim_canvas *c, const jim_path *p, const jim_style *s);
/* The path's inside (nonzero winding; open subpaths are closed with a straight line). */
void jim_fill_path(const jim_canvas *c, const jim_path *p, jim_rgb565 colour, int alpha);
/* The inside by pixel centres, opaque, with no edge shading: for a fill whose edge a stroke at least a pixel wide
 * covers (Gears' black tops under their rims; docs/drawing.md, speed 5). Written as a plain fill a row's span, several
 * times cheaper than jim_fill_path (E180). */
void jim_fill_path_solid(const jim_canvas *c, const jim_path *p, jim_rgb565 colour);

#endif
