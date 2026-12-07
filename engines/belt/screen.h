/* Belt's screen (docs/drawing.md; the mockup in tools/mockups/engines.html, with the engine's parameters): private
 * to the engine. belt.c keeps a view in its big memory after the sample and fills a picture from its state; screen.c
 * draws it. */
#ifndef BELT_SCREEN_H
#define BELT_SCREEN_H

#include <stdint.h>

#include "jim/dsp/fixed.h"

struct jim_canvas;

#define BELT_DROPS 32   /* the packages remembered: the last grains started */
#define BELT_COLUMNS 92 /* the sample's overview, a column every 2 pixels inside the belt */

/* A package: a grain, as it started. */
typedef struct belt_drop {
    uint32_t born;   /* the view's clock when it started */
    int32_t travel;  /* the belt's travel then, 1/256 px */
    uint16_t frames; /* its length */
    int8_t scatter;  /* variation's push on it, -127..127 */
    uint8_t unused;
} belt_drop;

/* Written by process() (the clock, the motion, the drops) and idle() (the overview), read by draw(): in big memory,
 * after the sample, so the state stays inside the synth's fast share. */
typedef struct belt_view {
    uint32_t clock;          /* frames rendered since init */
    int32_t travel;          /* the belt's travel, 1/256 px: it moves with the sound */
    int32_t heard_x, pitch_x; /* the output's level (Q15) and the sounding pitch (Hz), smoothed, 8 bits more */
    uint32_t made;           /* drops made; drop i is drops[i % BELT_DROPS] */
    uint32_t overview_for;   /* the sample length the overview is for (0: none yet) */
    uint32_t overview_done;  /* frames of it looked at */
    uint8_t overview[BELT_COLUMNS]; /* each column's peak, 0..128 */
    belt_drop drops[BELT_DROPS];
} belt_view;

#define BELT_VIEW_BYTES ((sizeof(belt_view) + 7u) & ~7u)

typedef struct belt_picture {
    const belt_view *view; /* null: no big memory, nothing loaded */
    uint32_t length;       /* the sample's frames (0: none) */
    q15 position;          /* blue: the read head */
    uint32_t size;         /* green: a grain's frames */
    uint32_t reach_q15;    /* shift blue, shape: a grain's window over its size, Q15 (0.1 .. 2) */
    q15 variation;         /* shift green: the packages scattered */
    q15 cutoff;            /* white: the curtain at the belt's end */
    q15 resonance;         /* orange: packages ring as they land */
} belt_picture;

/* The art above the bottom bar (rows 0-135). */
void belt_draw_picture(const belt_picture *p, const struct jim_canvas *canvas);

#endif
