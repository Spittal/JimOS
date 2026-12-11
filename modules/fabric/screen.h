/* Fabric's screen (docs/drawing.md; the mockup, tools/mockups/engines.html): private to the engine. */
#ifndef FABRIC_SCREEN_H
#define FABRIC_SCREEN_H

#include <stdint.h>

#include "jim/dsp/fixed.h"

struct jim_canvas;

/* The cloth's record: its last rows, a row FABRIC_ROW pixels of cloth; row r's place in the record is r % FABRIC_ROWS. */
#define FABRIC_ROWS 32
#define FABRIC_ROW 4
#define FABRIC_ROW_SHIFT 18 /* the cloth woven (Q16 pixels) to rows */

typedef struct fabric_picture {
    uint8_t table;      /* blue: how the strings lie */
    uint32_t frame_q16; /* green: the weave slid along (the position, drifted) */
    q15 tight;          /* white: slack and few strings, or taut and many; the bars brighter */
    q15 spread;         /* orange: a second ply beside each blue string */
    q15 warp, fold, width;
    int32_t loud;       /* what is heard, 0..256 (-54 dB .. -24 dB): how far the strings swing */
    int32_t pitch;      /* Hz */
    uint32_t clock;     /* frames heard: the strings' motion */
    uint32_t woven;     /* the cloth woven so far, Q16 pixels (it wraps): it grows only while something is heard */
    const uint8_t *row_loud;    /* each row: how loud it was woven, 0..255 */
    const uint8_t *row_pattern; /* and its pattern: the table (3 bits), then how far along it (5 bits) */
} fabric_picture;

void fabric_draw_picture(const fabric_picture *p, const struct jim_canvas *canvas);

#endif
