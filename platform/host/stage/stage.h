/* The stage (issue #107): the unit, as the website draws it (web/src/art/unit.ts), around its screen, its keys lit
 * while held and its encoders' marks turning; or the screen alone at 4x. What `jimos watch` shows in its window and
 * what its recordings are made of, for the simulator and the unit alike: a source's stream (stream.h) goes in, RGB
 * frames come out. A host tool's: it allocates, and draws in floating point. */
#ifndef JIM_STAGE_H
#define JIM_STAGE_H

#include <stdint.h>

#include "stream.h"

typedef enum {
    STAGE_VIEW_UNIT,   /* the unit drawn around the screen, the screen at 2x */
    STAGE_VIEW_SCREEN, /* the screen alone at 4x (--frameless) */
} stage_view;

typedef struct stage stage;

/* A new stage, drawn with nothing held and a black screen; NULL out of memory. */
stage *stage_new(stage_view view);
void stage_free(stage *s);

int stage_width(const stage *s); /* even, as a video's 4:2:0 colour needs */
int stage_height(const stage *s);
/* The picture: RGB, 8 bits each, row by row, stage_width() * 3 bytes a row. */
const uint8_t *stage_pixels(const stage *s);

/* A packet of the stream: JSCR shows its screen, JKEY presses, releases or turns its control; the rest is ignored.
 * Then the time moves on to the packet's (an encoder lit by a turn goes out 150 ms after it). */
void stage_apply(stage *s, const stage_packet *p);
/* The time moves on to `time_ms`, with no packet. */
void stage_time(stage *s, uint32_t time_ms);

/* The area changed since the last call (x0, y0 inclusive, x1, y1 exclusive), forgotten once read: 1 if any, else 0. */
int stage_dirty(stage *s, int *x0, int *y0, int *x1, int *y1);

/* The control under a pixel of the picture (jim/input.h's name: "c4", "enc2"), or NULL. */
const char *stage_hit(const stage *s, int x, int y);

/* Where the screen's 320 x 160 is drawn, and its scale. */
void stage_screen_rect(const stage *s, int *x, int *y, int *scale);

#endif
