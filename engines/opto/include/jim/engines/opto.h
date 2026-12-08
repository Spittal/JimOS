/* Opto: a leveling compressor after the vintage optical kind, for buses: a light-dependent cell's slow, smooth,
 * program-dependent gain reduction, a gentle soft-kneed ratio (compress or limit), a touch of tube colour, and a mix for
 * parallel use. Its picture is the front panel of such an amplifier: a VU meter showing the gain reduction, two big
 * knobs and a switch. */
#ifndef JIM_ENGINES_OPTO_H
#define JIM_ENGINES_OPTO_H

#include "jim/module.h"

/* Its parameters, the encoders' order. */
enum {
    JIM_OPTO_PARAM_REDUCTION, /* blue: how hard it levels: the threshold, +4 dBFS (none) down to -46 dBFS */
    JIM_OPTO_PARAM_GAIN,      /* green: make-up gain, 0 to +30 dB */
    JIM_OPTO_PARAM_MIX,       /* white: dry (0) to wet (max): parallel compression */
    JIM_OPTO_PARAM_MODE,      /* orange: compress (about 3:1, a wide knee) or limit (about 12:1, narrower): a choice */
    JIM_OPTO_PARAM_TUBE = 5,  /* shift + green: the output stage's colour, clean (0) to warm (max) */
};

extern const jim_module jim_engine_opto;

#endif
