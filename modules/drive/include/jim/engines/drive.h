/* The drive: the first effect module (M4.3). Gain into a cubic soft clipper, a lowpass tone, dry/wet and level. */
#ifndef JIM_ENGINES_DRIVE_H
#define JIM_ENGINES_DRIVE_H

#include "jim/module.h"

/* Its parameters, the encoders' order. */
enum {
    JIM_DRIVE_PARAM_DRIVE, /* blue: input gain, 1x (0 dB) to 64x (+36 dB) on a cubic curve */
    JIM_DRIVE_PARAM_TONE,  /* green: a one-pole lowpass after the clipper, about 1 kHz (0) to open (max) */
    JIM_DRIVE_PARAM_MIX,   /* white: dry (0) to wet (max) */
    JIM_DRIVE_PARAM_LEVEL, /* orange: output level, silent (0) to unity (max) */
};

extern const jim_module jim_engine_drive;

#endif
