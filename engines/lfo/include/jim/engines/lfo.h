/* The LFO (M5): a modulator whose offset the host adds to a parameter: shape, speed (free or synced), phase, depth,
 * retrigger. Its page is the UI kit's blocks under a picture of the wave scrolling past a red line (the owner,
 * 2026-12-07). */
#ifndef JIM_ENGINES_LFO_H
#define JIM_ENGINES_LFO_H

#include "jim/module.h"

/* Its parameters, the encoders' order (the owner, 2026-12-07: shape, speed, target, value). 2 and 3 are the host's:
 * the target and its parameter. */
enum {
    JIM_LFO_PARAM_SHAPE,     /* blue: sine, triangle, saw up, saw down, square, random (a choice) */
    JIM_LFO_PARAM_SPEED,     /* green, endless: free, 0.05 Hz to 20 Hz, exponential; synced, a division of the clock.
                              * A PARAM event sets the free rate, 0 (0.05 Hz) to max (20 Hz) */
    JIM_LFO_PARAM_PHASE = 4, /* shift + blue: where a cycle starts, 0 to 360 degrees */
    JIM_LFO_PARAM_DEPTH,     /* shift + green: -100% (0) through 0 (the middle) to +100% (max) of the parameter's range */
    JIM_LFO_PARAM_RETRIGGER, /* shift + white: free (the OP-1's "F"), or the phase restarts on each note (a choice) */
};
#define JIM_LFO_PARAM_RATE JIM_LFO_PARAM_SPEED
#define JIM_LFO_TAP_SYNC 1u    /* green's click: synced to the clock, or free */
#define JIM_LFO_DIVISIONS 8u   /* synced: 4 bars, 2 bars, 1 bar, 1/2, 1/4, 1/8, 1/16, 1/32 */
#define JIM_LFO_DIVISION_START 2u /* 1 bar, the first time it syncs */

enum { JIM_LFO_SINE, JIM_LFO_TRIANGLE, JIM_LFO_SAW_UP, JIM_LFO_SAW_DOWN, JIM_LFO_SQUARE, JIM_LFO_RANDOM };

extern const jim_module jim_engine_lfo;

#endif
