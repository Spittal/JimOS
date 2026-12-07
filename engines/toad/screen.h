/* Toad's screen (docs/drawing.md; the mockup the owner chose, tools/mockups/engines.html): private to the engine. */
#ifndef TOAD_SCREEN_H
#define TOAD_SCREEN_H

#include <stdint.h>

#include "jim/dsp/fixed.h"

struct jim_canvas;

/* Written by process(), read by draw(): in a little big memory, so the state stays inside the synth's fast share. */
typedef struct toad_view {
    uint32_t clock;  /* frames heard */
    int32_t heard_x; /* the output's level (Q15), smoothed, 8 bits more */
    int32_t vowel_x; /* the vowel sung (Q16 vowels 0..4, the loudest voice's), smoothed, 8 bits more */
    uint32_t flies;  /* the flies' own clock: it runs faster as the sound gets louder (Q8 frames) */
} toad_view;

typedef struct toad_picture {
    int32_t vowel; /* blue: the mouth's shape, Q16 vowels 0 (u) .. 4 (i) */
    q15 murk;      /* green: the water's ripples */
    q15 buzz;      /* white: the flies */
    q15 size;      /* orange: the throat */
    int32_t loud;  /* what is heard, 0..256 (-54 dB .. -24 dB): the mouth opens, the throat pulses, the toad breathes */
    uint32_t clock, flies;
} toad_picture;

void toad_draw_picture(const toad_picture *p, const struct jim_canvas *canvas);

#endif
