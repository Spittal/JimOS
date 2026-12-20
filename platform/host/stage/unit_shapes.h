/* The unit's drawing, as the stage draws it (issue #107): the website's (web/src/art/unit.ts), in millimetres, its
 * table generated into unit_shapes.c by web/scripts/gen-unit.mjs. A host tool's: floating point is fine here. */
#ifndef JIM_STAGE_UNIT_SHAPES_H
#define JIM_STAGE_UNIT_SHAPES_H

#include <stdint.h>

typedef enum { STAGE_RECT, STAGE_RING, STAGE_MARK, STAGE_DOT } stage_kind;

/* STAGE_RECT: an outline at x, y, w by h, corners rounded by r; `width` its stroke (0: the drawing's thin line).
 * STAGE_RING: a circle about x, y of radius r.
 * STAGE_MARK: an encoder's pointer, a line through x, y, r long each way, `width` thick with round caps, at `angle`
 * degrees clockwise from pointing right when at rest.
 * STAGE_DOT: a filled rectangle at x, y, w by h in `colour` (0xRRGGBB): a run of a legend's pixels. */
typedef struct {
    stage_kind kind;
    float x, y, w, h, r, width, angle;
    uint32_t colour;
} stage_shape;

typedef struct {
    const char *name; /* jim/input.h's */
    stage_shape lit;  /* lit while held; a click in it presses the control */
    int outline;      /* 1: its outline is drawn with the control (a note key); 0: the frame has it */
    int first_inside, inside_count; /* in stage_insides */
    int first_legend, legend_count; /* in stage_legends */
    int mark;                       /* an encoder's mark, in stage_frame; -1 none */
} stage_control;

typedef struct {
    float width, depth, thin;
    struct {
        float x, y, w, h; /* the screen's 320 x 160 */
    } display;
} stage_unit;

extern const stage_unit stage_unit_shapes;
extern const stage_shape stage_frame[];
extern const int stage_frame_count;
extern const stage_shape stage_insides[];
extern const stage_shape stage_legends[];
extern const stage_control stage_controls[];
extern const int stage_control_count;

#endif
