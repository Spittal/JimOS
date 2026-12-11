/* Hot Tub's screen (docs/drawing.md): a cat in a barrel of hot water, private to the engine. He breathes, with or
 * without a sound: all of him rises a pixel and sinks again, every four seconds (E371). */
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
    uint32_t rise;   /* idle(): the steam's and ripples' clock, Q8 frames, faster as it is louder */
} hottub_view;

typedef struct hottub_picture {
    q15 cutoff;      /* blue: his whiskers, longer */
    q15 resonance;   /* green: the green in his eyes */
    q15 detune;      /* white: ripples from his neck, none at none */
    q15 lofi;        /* orange: his eyes, closing */
    int32_t loud;    /* what is heard, 0..256 */
    uint32_t rise;
    int breath;      /* how far his breath lifts him, sixteenths of a pixel: 0..16 */
} hottub_picture;

void hottub_draw_picture(const hottub_picture *p, const struct jim_canvas *canvas);

#endif
