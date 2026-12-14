/* Gears' screen (docs/further-reading/plans/engine-series.md, tools/mockups/engines.html): what it shows, and the drawing. Private
 * to the engine: gears.c fills a picture from its state and draws it. */
#ifndef GEARS_SCREEN_H
#define GEARS_SCREEN_H

#include <stdint.h>

#include "jim/dsp/fixed.h"

struct jim_canvas;

/* Which part of the picture an encoder owns: its parameters' colour. 0: none is turning. */
enum { GEARS_PART_NONE, GEARS_PART_BLUE, GEARS_PART_GREEN, GEARS_PART_WHITE, GEARS_PART_ORANGE };

/* The camera: the art zoomed in on the gears there are, as a camera would (the owner, 2026-12-12). `zoom` is Q8 (256:
 * the plane's own scale); `x`, `y` the screen point (JIM_SUB units, unzoomed, about the driver's axle) it centres. */
typedef struct gears_camera {
    int32_t zoom, x, y;
} gears_camera;

typedef struct gears_picture {
    uint32_t span;   /* the shape: its span (0 sine to triangle, 1 triangle to saw, 2 saw to square, 3 square to pulse) */
    q15 morph;       /* how far along it */
    uint32_t width;  /* the pulse's high part, of 2^32 */
    q15 cutoff;      /* 0..Q15_MAX: how many gears carry the motion on */
    q15 detune;      /* the train pulled out of line, a zig-zag */
    q15 heard;       /* the output's level: the grind's sparks fly while it sounds */
    q15 grind;       /* the hub's ring, sparks where teeth meet */
    q15 sub;         /* a big ring under the movement */
    q15 resonance;   /* the last gear rings */
    int32_t spin;    /* the driver's turn, 1/65536 of a turn, 0..GEARS_SPIN_PERIOD-1 */
    uint32_t frame;  /* frames drawn: the sparks' flicker */
    uint8_t turning; /* GEARS_PART_*: the part being turned (its name, if it has one, shows) */
    gears_camera camera; /* where the art looks; zoom 0: straight at what gears_picture_aim says */
} gears_picture;

/* Every gear in the train is back where it started after this many of the driver's turns (its teeth, 14, against
 * the others', 10 and 7), so the spin wraps there without a jump. */
#define GEARS_SPIN_PERIOD (5 << 16)

/* Grind above this throws sparks (a tenth). */
#define GEARS_SPARKS 3277

/* The art: rows 0-135 of the 320-wide screen (the bottom bar is below), a still picture the core keeps (module.h,
 * still) and redraws when it changes. */
#define GEARS_ART_W 320
#define GEARS_ART_ROWS 136

/* The picture, drawn into any canvas (clipped to rows 0-135). */
void gears_draw_picture(const gears_picture *p, const struct jim_canvas *canvas);
/* Where the camera wants to be for this picture: the gears placed (the last one, fading in, as it will be), framed
 * in the art with a margin, at most 2x. gears.c eases its camera there a frame at a time. */
gears_camera gears_picture_aim(const gears_picture *p);
/* How many gears the picture has: the driver and its followers. */
int gears_picture_count(const gears_picture *p);
/* What the picture looks like but for its motion (the spin, the sparks' flicker), as a number. */
uint32_t gears_picture_key(const gears_picture *p);

#endif
