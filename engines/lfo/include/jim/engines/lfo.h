/* The LFO (M5): a modulator whose offset the host adds to a parameter: rate, depth, shape, sync, retrigger, phase. */
#ifndef JIM_ENGINES_LFO_H
#define JIM_ENGINES_LFO_H

#include "jim/module.h"

/* Its parameters, the encoders' order (the stock value LFO's, guide v2.2 p48). 2 and 3 are the host's: the target. */
enum {
    JIM_LFO_PARAM_RATE,      /* blue: 0.05 Hz (0) to 20 Hz (max), exponential; synced, the division instead */
    JIM_LFO_PARAM_DEPTH,     /* green: -100% (0) through 0 (the middle) to +100% (max) of the parameter's range */
    JIM_LFO_PARAM_SYNC = 4,  /* shift + blue: off, or a cycle of the clock's (a choice) */
    JIM_LFO_PARAM_SHAPE,     /* shift + green: sine, triangle, saw up, saw down, square, random (a choice) */
    JIM_LFO_PARAM_RETRIGGER, /* shift + white: free (the stock "F"), or the phase restarts on each note (a choice) */
    JIM_LFO_PARAM_PHASE,     /* shift + orange: where a cycle starts, 0 to 360 degrees */
};

enum { JIM_LFO_SINE, JIM_LFO_TRIANGLE, JIM_LFO_SAW_UP, JIM_LFO_SAW_DOWN, JIM_LFO_SQUARE, JIM_LFO_RANDOM };

extern const jim_module jim_engine_lfo;

#endif
