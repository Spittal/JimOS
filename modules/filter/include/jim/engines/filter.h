/* Filter: a utilitarian multimode filter. A state-variable filter whose output morphs from low-pass through band-pass
 * to high-pass, resonance up to the edge of ringing, a drive into it and an envelope follower that opens it with the
 * sound. Its picture is the filter's response, drawn live. */
#ifndef JIM_ENGINES_FILTER_H
#define JIM_ENGINES_FILTER_H

#include "jim/module.h"

/* Its parameters, the encoders' order. */
enum {
    JIM_FILTER_PARAM_CUTOFF,    /* blue: 20 Hz to 13 kHz, exponential */
    JIM_FILTER_PARAM_RESONANCE, /* green: Q 0.5 (no peak) to 25 (ringing), exponential */
    JIM_FILTER_PARAM_MODE,      /* white: low-pass (0), band-pass (the middle), high-pass (max), morphing between */
    JIM_FILTER_PARAM_ENVELOPE,  /* orange: how far the sound's level opens the cutoff: none (0) to 5 octaves at full
                                 * scale (max) */
    JIM_FILTER_PARAM_DRIVE,     /* shift + blue: gain into a soft clipper before the filter, 0 to +24 dB (the output
                                 * brought down by half as much) */
    JIM_FILTER_PARAM_MIX = 6,   /* shift + white: dry (0) to wet (max) */
};

extern const jim_module jim_engine_filter;

#endif
