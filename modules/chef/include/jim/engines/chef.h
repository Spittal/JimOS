/* Chef: a four-band saturator. The sound split at 200 Hz, 1 kHz and 4 kHz, each band driven into its own warm,
 * lopsided (tube-like) clipper on its encoder, level-matched, and summed back. Four pans on the stove. */
#ifndef JIM_ENGINES_CHEF_H
#define JIM_ENGINES_CHEF_H

#include "jim/module.h"

/* Its parameters, the encoders' order. */
enum {
    JIM_CHEF_PARAM_LOW,     /* blue: the low band's drive (below 200 Hz), -12 dB (0) to +30 dB (max) into its clipper */
    JIM_CHEF_PARAM_MID,     /* green: 200 Hz - 1 kHz */
    JIM_CHEF_PARAM_HI_MID,  /* white: 1 - 4 kHz */
    JIM_CHEF_PARAM_HIGH,    /* orange: above 4 kHz */
    JIM_CHEF_PARAM_WARMTH,  /* shift + blue: the clippers' lopsidedness, symmetric (0) to tube-like (max) */
    JIM_CHEF_PARAM_TONE,    /* shift + green: a one-pole lowpass on the sum, about 2 kHz (0) to open (max) */
    JIM_CHEF_PARAM_MIX,     /* shift + white: dry (0) to wet (max) */
    JIM_CHEF_PARAM_LEVEL,   /* shift + orange: output level, silent (0), unity (half), +6 dB (max) */
};
#define JIM_CHEF_BANDS 4u

extern const jim_module jim_engine_chef;

#endif
