/* Moon: a tape echo. A loop of tape, a record head and three playback heads, wow and flutter, saturation and a
 * darkening record path, feedback up to a bounded self-oscillation. Its picture: astronauts running over a moon. */
#ifndef JIM_ENGINES_MOON_H
#define JIM_ENGINES_MOON_H

#include "jim/module.h"

/* Its parameters, the encoders' order. */
enum {
    JIM_MOON_PARAM_TIME,     /* blue: the last head's echo, 50 ms (0) to 1 s (max), exponential; the tape glides */
    JIM_MOON_PARAM_FEEDBACK, /* green: 0 to 1.15: past about 0.9 the loop sings on by itself, held by the tape */
    JIM_MOON_PARAM_HEADS,    /* white: which heads play (a choice): 1, 2, 3 (at 1/3, 2/3 and all of the time) or two
                              * or all three of them */
    JIM_MOON_PARAM_MIX,      /* orange: dry (0) to wet (max) */
    JIM_MOON_PARAM_WOW,      /* shift + blue: the tape's wow and flutter, none (0) to seasick (max) */
    JIM_MOON_PARAM_TONE,     /* shift + green: the record path's lowpass, about 1.2 kHz (0) to open (max) */
    JIM_MOON_PARAM_DRIVE,    /* shift + white: the tape's saturation, 1x (0) to 3x (max) into a soft clip */
    JIM_MOON_PARAM_SPREAD,   /* shift + orange: heads 1 and 2 to the left and right, none (0) to all (max) */
};

extern const jim_module jim_engine_moon;

#endif
