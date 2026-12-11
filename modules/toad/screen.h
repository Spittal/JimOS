/* Toad's screen (docs/drawing.md, "A portrait"; E368): a frog after late Picasso, private to the engine. */
#ifndef TOAD_SCREEN_H
#define TOAD_SCREEN_H

#include <stdint.h>

#include "jim/dsp/fixed.h"

struct jim_canvas;

/* Written by process(), read by draw(): in a little big memory, so the state stays inside the synth's fast share. */
typedef struct toad_view {
    int32_t heard_x; /* the output's level (Q15), smoothed, 8 bits more */
    int32_t vowel_x; /* the vowel sung (Q16 vowels 0..4, the loudest voice's), smoothed, 8 bits more */
} toad_view;

typedef struct toad_picture {
    int32_t vowel; /* blue: the profile down his face, Q16 vowels 0 (u) .. 4 (i) */
    q15 murk;      /* green: where the profile falls; the near half greener and wider */
    q15 buzz;      /* white: the great eye, bigger, its ring white; then more eyes */
    q15 size;      /* orange: the throat's stripes, fatter and further apart */
    int32_t loud;  /* what is heard, 0..256 (-54 dB .. -24 dB): his mouth opens */
} toad_picture;

void toad_draw_picture(const toad_picture *p, const struct jim_canvas *canvas);

#endif
