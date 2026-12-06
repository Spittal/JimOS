/* Gears' screen (docs/plans/engine-series.md, tools/mockups/engines.html): what it shows, and the drawing. Private
 * to the engine: gears.c fills a picture from its state and draws it. */
#ifndef GEARS_SCREEN_H
#define GEARS_SCREEN_H

#include <stdint.h>

#include "jim/dsp/fixed.h"

struct jim_canvas;

/* Which part of the picture an encoder owns: its parameters' colour. 0: none is turning. */
enum { GEARS_PART_NONE, GEARS_PART_BLUE, GEARS_PART_GREEN, GEARS_PART_WHITE, GEARS_PART_ORANGE };

typedef struct gears_picture {
    uint32_t span;   /* the shape: its span (0 sine to saw, 1 saw to square, 2 square to pulse) */
    q15 morph;       /* how far along it */
    uint32_t width;  /* the pulse's high part, of 2^32 */
    q15 cutoff;      /* 0..Q15_MAX: how many gears carry the motion on */
    q15 detune;      /* the train pulled out of line, the driver's ghost */
    q15 grind;       /* the hub's ring, sparks where teeth meet */
    q15 sub;         /* a big ring under the movement */
    q15 resonance;   /* the last gear rings */
    int32_t spin;    /* the driver's turn, 1/65536 of a turn, 0..GEARS_SPIN_PERIOD-1 */
    uint32_t frame;  /* frames drawn: the sparks' flicker */
    uint8_t turning; /* GEARS_PART_*: the part being turned (the others dim) */
    const char *word; /* named while turning (a whole wave: "saw"), top left in the part's colour; null: none */
} gears_picture;

/* Every gear in the train is back where it started after this many of the driver's turns (its teeth, 14, against
 * the others', 10 and 7), so the spin wraps there without a jump. */
#define GEARS_SPIN_PERIOD (5 << 16)

/* Grind above this throws sparks (a tenth). */
#define GEARS_SPARKS 3277

/* The art: rows 0-135 of the 320-wide screen (the bottom bar is below), drawn once a frame into big memory by idle()
 * and copied into each strip by draw(): a strip at a time, the gears would be placed and outlined again for every
 * strip they cross (about three each). */
#define GEARS_ART_W 320
#define GEARS_ART_ROWS 136
#define GEARS_ART_BYTES (GEARS_ART_W * GEARS_ART_ROWS * 2)

/* The picture, drawn into any canvas (clipped to rows 0-135). */
void gears_draw_picture(const gears_picture *p, const struct jim_canvas *canvas);
/* How many gears the picture has: the driver and its followers. */
int gears_picture_count(const gears_picture *p);
/* What the picture looks like but for its motion (the spin, the sparks' flicker), as a number. */
uint32_t gears_picture_key(const gears_picture *p);
/* The art's rows the canvas holds, copied into it. */
void gears_copy_art(const uint16_t *art, const struct jim_canvas *canvas);

#endif
