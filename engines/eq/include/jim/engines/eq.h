/* The EQ: six fixed bands, +-12 dB each (the encoder's middle is flat), and a dry/wet mix. */
#ifndef JIM_ENGINES_EQ_H
#define JIM_ENGINES_EQ_H

#include "jim/module.h"

#define JIM_EQ_BANDS 6u

/* Its parameters: bands 1-3 on blue, green, white; dry/wet on orange; bands 4-6 on shift + blue, green, white. */
enum {
    JIM_EQ_PARAM_LOW = 0,  /* low shelf, 100 Hz */
    JIM_EQ_PARAM_250 = 1,  /* bell, 250 Hz */
    JIM_EQ_PARAM_700 = 2,  /* bell, 700 Hz */
    JIM_EQ_PARAM_MIX = 3,  /* dry (0) to wet (max) */
    JIM_EQ_PARAM_2K = 4,   /* bell, 2 kHz */
    JIM_EQ_PARAM_5K = 5,   /* bell, 5 kHz */
    JIM_EQ_PARAM_HIGH = 6, /* high shelf, 10 kHz */
};

#define JIM_EQ_FLAT 16384 /* a band's value for 0 dB */

extern const jim_module jim_engine_eq;

#endif
