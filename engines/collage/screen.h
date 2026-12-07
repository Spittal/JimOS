/* Collage's screen (docs/drawing.md; the mockup the owner chose, tools/mockups/engines.html): private to the engine. */
#ifndef COLLAGE_SCREEN_H
#define COLLAGE_SCREEN_H

#include <stdint.h>

#include "jim/dsp/fixed.h"

struct jim_canvas;

#define COLLAGE_OSCS 8

typedef struct collage_picture {
    q15 count;     /* blue: how many photos (the last fades in) */
    q15 spread;    /* green: piled up or hung apart, yarn between */
    q15 moves;     /* white: how the people move (the wave): nod, sway, headbang, spin */
    q15 energy;    /* orange: how hard; motion marks */
    int32_t loud;  /* what is heard, 0..256: they move only while it sounds */
    uint32_t beat;  /* the dance's phase: it runs faster with the energy (collage.c) */
} collage_picture;

void collage_draw_picture(const collage_picture *p, const struct jim_canvas *canvas);

#endif
