/* Fabric's screen (docs/drawing.md; the mockup, tools/mockups/engines.html): private to the engine. */
#ifndef FABRIC_SCREEN_H
#define FABRIC_SCREEN_H

#include <stdint.h>

#include "jim/dsp/fixed.h"

struct jim_canvas;

typedef struct fabric_picture {
    uint8_t table;      /* blue: how the strings lie */
    uint32_t frame_q16; /* green: the weave slid along (the position, drifted) */
    q15 tight;          /* white: slack and few strings, or taut and many; the bars brighter */
    q15 spread;         /* orange: a second ply beside each blue string */
    q15 warp, fold, width;
    int32_t loud;       /* what is heard, 0..256 (-54 dB .. -24 dB): how far the strings swing */
    int32_t pitch;      /* Hz */
    uint32_t clock;     /* frames heard: the strings' motion */
} fabric_picture;

void fabric_draw_picture(const fabric_picture *p, const struct jim_canvas *canvas);

#endif
