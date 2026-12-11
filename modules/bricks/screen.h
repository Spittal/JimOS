/* Bricks' screen (docs/drawing.md): a hand building towers of toy bricks, seen from above at an angle (isometric).
 * Private to the engine: bricks.c fills a picture from its state and draws it. */
#ifndef BRICKS_SCREEN_H
#define BRICKS_SCREEN_H

#include <stdint.h>

#include "jim/dsp/fixed.h"

struct jim_canvas;

#define BRICKS_OPS 4

/* The stackings: which operator rests on which (screen.c lays them out) and which are heard (bricks.c). */
enum { BRICKS_STACK, BRICKS_BRANCH, BRICKS_THREE, BRICKS_PAIRS, BRICKS_FAN, BRICKS_PARALLEL, BRICKS_ALGORITHMS };

/* Which encoder's colour a word on screen takes. */
enum { BRICKS_PART_NONE, BRICKS_PART_BLUE, BRICKS_PART_GREEN, BRICKS_PART_WHITE, BRICKS_PART_ORANGE };

typedef struct bricks_picture {
    uint8_t algorithm;          /* blue: how the bricks are put together */
    uint8_t carriers;           /* bit i: operator i + 1 is heard (its brick rests on the plate) */
    q15 depth;                  /* green: the modulators' bricks stand taller */
    uint16_t ratio[BRICKS_OPS]; /* each operator's ratio to the note, Q8: a modulator's studs (white, shift orange) */
    q15 feedback;               /* orange: the loop round the top brick */
    q15 detune;                 /* shift blue: the bricks pushed out of line */
    q15 sustain;                /* the modulators' level once they have decayed: their height at rest */
    q15 amp;                    /* heard: the carriers' level, smoothed (0..Q15_MAX): their bricks' height */
    q15 bright;                 /* heard: the modulators' envelope, smoothed: their bricks swell */
    int32_t loud;               /* heard, 0..256 (-54 dB .. -24 dB): the hand presses the top brick home */
    uint8_t word_part;          /* BRICKS_PART_*: the colour of `word` */
    const char *word;           /* a value the picture doesn't show, while it is turned; null: none */
} bricks_picture;

/* The art: rows 0-135 of the 320-wide screen (the bottom bar is below). */
#define BRICKS_ART_ROWS 136

void bricks_draw_picture(const bricks_picture *p, const struct jim_canvas *canvas);

#endif
