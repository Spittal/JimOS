/* Halo: a lush, long reverb. An eight-line feedback delay network whose lines drift slowly (no metallic ring), after a
 * pre-delay and four diffusers, with a shimmer: the tail an octave up, fed back in. A chapel to a cathedral. */
#ifndef JIM_ENGINES_HALO_H
#define JIM_ENGINES_HALO_H

#include "jim/module.h"

/* Its parameters, the encoders' order. */
enum {
    JIM_HALO_PARAM_SPACE,    /* blue: size and decay together: x0.35 lines, 1.2 s (0) to x1 lines, 18 s (max) */
    JIM_HALO_PARAM_TONE,     /* green: the damping in the loop, dark (0) to bright (max) */
    JIM_HALO_PARAM_SHIMMER,  /* white: the tail an octave up, fed back in: none (0) to a lot (max) */
    JIM_HALO_PARAM_MIX,      /* orange: dry (0) to wet (max) */
    JIM_HALO_PARAM_PREDELAY, /* shift + blue: 0.4 ms (0) to 200 ms (max) before the reverb starts */
    JIM_HALO_PARAM_LOW_CUT,  /* shift + green: a highpass on what goes in, 20 Hz (0) to 500 Hz (max) */
    JIM_HALO_PARAM_MOTION,   /* shift + white: how far the lines drift, still (0) to a slow chorus (max) */
    JIM_HALO_PARAM_WIDTH,    /* shift + orange: mono (0) to wide (max) */
};
#define JIM_HALO_TAP_FREEZE 0u /* blue pressed: hold the tail, the input shut out; again: let go */

extern const jim_module jim_engine_halo;

#endif
