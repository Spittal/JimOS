/* The reverb (M5): a four-line feedback delay network after a pre-delay and four diffusers; a room to a hall. */
#ifndef JIM_ENGINES_REVERB_H
#define JIM_ENGINES_REVERB_H

#include "jim/module.h"

/* Its parameters, the encoders' order (docs/further-reading/plans/m5-effects.md). */
enum {
    JIM_REVERB_PARAM_SIZE,     /* blue: the lines' lengths, x0.25 (0) to x1 (max), gliding */
    JIM_REVERB_PARAM_DECAY,    /* green: the time to -60 dB, 0.2 s (0) to 12 s (max), exponential */
    JIM_REVERB_PARAM_TONE,     /* white: the damping in the loop, dark (0) to open (max) */
    JIM_REVERB_PARAM_MIX,      /* orange: dry (0) to wet (max) */
    JIM_REVERB_PARAM_PREDELAY, /* shift + blue: 0.4 ms (0) to 100 ms (max) before the reverb starts */
    JIM_REVERB_PARAM_WIDTH,    /* shift + green: mono (0) to wide (max) */
    JIM_REVERB_PARAM_LOW_CUT,  /* shift + white: a highpass on what goes in, 20 Hz (0) to 500 Hz (max) */
};
#define JIM_REVERB_TAP_FREEZE 1u /* green pressed: hold the tail, the input shut out; again: let go */

extern const jim_module jim_engine_reverb;

#endif
