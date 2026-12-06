/*
 * A throwaway prototype for docs/plans/svg.md (E158): an exact-area anti-aliased path filler, a stroker, cubic
 * flattening, a compact scene of shapes named by id, and a tiny SVG subset parser that builds the same scene. It is
 * here to be measured (bench_svg.c), not used: nothing in core/ or engines/ includes it.
 *
 * Freestanding C17, integers only, no heap, 32-bit products. Coordinates in the scene are int16 in JIM_SUB units
 * (1/16 pixel, as jim_point); the rasterizer works in 1/256 pixel.
 */
#ifndef SVGP_H
#define SVGP_H

#include <stddef.h>
#include <stdint.h>

#include "jim/gfx.h"

/* Path words: an op, then its points (x, y pairs, JIM_SUB units). */
enum { SVGP_END = 0, SVGP_MOVE = 1, SVGP_LINE = 2, SVGP_CUBIC = 3, SVGP_CLOSE = 4 };
enum { SVGP_BUTT = 0, SVGP_ROUND = 1, SVGP_SQUARE = 2 };    /* caps */
enum { SVGP_MITER = 0, SVGP_ROUND_JOIN = 1, SVGP_BEVEL = 2 }; /* joins */

typedef struct svgp_shape {
    uint32_t path;          /* first word in the scene's words */
    uint16_t id;            /* 1 + its name's index, 0: none */
    uint16_t group;         /* 1 + the nearest enclosing named group's name index, 0: none */
    jim_rgb565 fill, stroke;
    uint16_t width;         /* the stroke's, JIM_SUB units */
    uint8_t has_fill, has_stroke, cap, join;
    uint8_t hidden;
    uint8_t alpha;          /* 0..255, the whole shape */
    int16_t box[4];         /* x0, y0, x1, y1 in JIM_SUB units, stroke included */
    /* Changed by code at run time (a retained tree's "bind"): a turn about a pivot, then an offset. */
    int16_t dx, dy, px, py;
    int16_t cos, sin;       /* Q15; cos 0 and sin 0: no turn */
} svgp_shape;

typedef struct svgp_scene {
    svgp_shape *shapes;
    int16_t *words;
    char *names;            /* NUL-separated */
    uint16_t count, max_shapes;
    uint32_t used, max_words;
    uint32_t names_used, names_max;
} svgp_scene;

/* The rasterizer's scratch: an accumulation buffer (borrowed: idle_scratch on the unit, 12.8 KB). */
typedef struct svgp_raster {
    int32_t *acc;
    uint32_t cells;
} svgp_raster;

/* Draw every visible shape of the scene that touches the canvas. */
void svgp_draw(const svgp_raster *r, const jim_canvas *c, const svgp_scene *s);
/* Recompute a shape's box after its transform changed. */
void svgp_update_box(const svgp_scene *s, svgp_shape *sh);
/* The shapes named `name` (by their id or their group's), each passed to `fn`. Returns how many. */
int svgp_find(const svgp_scene *s, const char *name, void (*fn)(svgp_shape *, void *), void *arg);

/* Primitives, for the benchmark: one path filled, one path stroked; and flattening into points (for today's
 * jim_polyline, the same curves). `path` as in the scene's words, ending at SVGP_END. */
void svgp_fill_path(const svgp_raster *r, const jim_canvas *c, const int16_t *path, jim_rgb565 colour, int alpha);
void svgp_stroke_path(const svgp_raster *r, const jim_canvas *c, const int16_t *path, int width, int cap, int join,
                      jim_rgb565 colour, int alpha);
/* Each subpath's points (JIM_SUB units) to `fn`, with whether it closes. Returns the points made. */
int svgp_flatten(const int16_t *path, jim_point *points, int max,
                 void (*fn)(const jim_point *, int, int, void *), void *arg);

/* The parser (option A): an SVG subset into a scene. 0: parsed; otherwise an error (the scene holds what came
 * before it). Never reads past `len`, never writes past the scene's arrays. */
enum {
    SVGP_OK = 0,
    SVGP_E_SYNTAX = 1,
    SVGP_E_FULL = 2,
    SVGP_E_UNSUPPORTED = 3,
    SVGP_E_DEPTH = 4,
};
int svgp_parse(svgp_scene *s, const char *text, size_t len);

#endif
