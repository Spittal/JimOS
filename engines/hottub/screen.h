/* Hot Tub's screen (docs/drawing.md): a hot tub, private to the engine. */
#ifndef HOTTUB_SCREEN_H
#define HOTTUB_SCREEN_H

#include <stdint.h>

#include "jim/dsp/fixed.h"

struct jim_canvas;

#define HOTTUB_ART_ROWS 136 /* the art's rows; the bottom bar is below */

/* Written by process() (the first two) and idle() (the rest), read by draw(): in a little big memory, so the state
 * stays inside the synth's fast share. */
typedef struct hottub_view {
    uint32_t clock;  /* frames heard */
    int32_t heard_x; /* the output's level (Q15), smoothed, 8 bits more */
    uint32_t seen;   /* idle(): the clock at the last frame */
    uint32_t rise;   /* idle(): the steam's and bubbles' clock, Q8 frames, faster as it is louder */
    uint32_t wobble; /* idle(): the rim's waver, Q4 frames */
} hottub_view;

typedef struct hottub_picture {
    q15 cutoff;      /* blue: the steam, taller and thicker */
    q15 resonance;   /* green: rings on the water */
    q15 detune;      /* white: the bubbles, more of them */
    q15 lofi;        /* orange: the rim, rougher and wavering */
    int32_t loud;    /* what is heard, 0..256 */
    uint32_t rise, wobble;
} hottub_picture;

void hottub_draw_picture(const hottub_picture *p, const struct jim_canvas *canvas);

#endif
