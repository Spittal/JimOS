/* Sink's screen (docs/drawing.md): a faucet over a sink, private to the engine. */
#ifndef SINK_SCREEN_H
#define SINK_SCREEN_H

#include <stdint.h>

#include "jim/dsp/fixed.h"

struct jim_canvas;

#define SINK_ART_ROWS 136 /* the art's rows; the bottom bar is below */

/* Written by process() (the first three) and idle() (the rest), read by draw(): in a little big memory, so the state
 * stays inside the synth's fast share. */
typedef struct sink_view {
    uint32_t clock;   /* frames heard */
    int32_t heard_x;  /* the output's level (Q15), smoothed, 8 bits more */
    int32_t offset_x; /* the loudest voice's slave over its master (1/256 semitone), smoothed, 8 bits more */
    uint32_t seen;    /* idle(): the clock at the last frame */
    uint32_t scroll;  /* idle(): how far the water has fallen, Q16 of the master's period on screen */
    uint32_t swirl;   /* idle(): the swirl's turn, 2^32 a turn */
} sink_view;

typedef struct sink_picture {
    int32_t offset;   /* blue: the slave's pitch over the master, 1/256 semitone: the stream's ripples */
    q15 shape;        /* green: saw to triangle, the tap's handle (and the ripples' shape) */
    q15 bright;       /* white: the rings on the water and the splash */
    q15 sweep;        /* orange: the swirl in the basin */
    int32_t loud;     /* what is heard, 0..256: the stream's flow, the splash */
    uint32_t scroll;  /* the stream's fall, Q16 periods */
    uint32_t swirl;   /* the swirl's turn */
    uint32_t clock;   /* frames heard: the splash's time */
} sink_picture;

/* The slave's frequency over the master's for an offset (1/256 semitone), Q16: 2^(offset / 3072). */
uint32_t sink_ratio_q16(int32_t offset);
void sink_draw_picture(const sink_picture *p, const struct jim_canvas *canvas);

#endif
