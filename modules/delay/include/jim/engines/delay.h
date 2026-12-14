/* The delay (M5): a stereo delay whose time glides like tape, with feedback, tone, mix, sync, ping-pong and wow. */
#ifndef JIM_ENGINES_DELAY_H
#define JIM_ENGINES_DELAY_H

#include "jim/module.h"

/* Its parameters, the encoders' order (docs/further-reading/plans/m5-effects.md; the OP-1's layout, guide v2.2 p54). */
enum {
    JIM_DELAY_PARAM_TIME,      /* blue: 10 ms (0) to 2 s (max), exponential; the read head glides there */
    JIM_DELAY_PARAM_FEEDBACK,  /* green: 0 to 0.98 */
    JIM_DELAY_PARAM_TONE,      /* white: a one-pole lowpass on the echoes, about 1 kHz (0) to open (max) */
    JIM_DELAY_PARAM_MIX,       /* orange: dry (0) to wet (max) */
    JIM_DELAY_PARAM_SYNC,      /* shift + blue: off, or a division of the clock's beat (a choice) */
    JIM_DELAY_PARAM_PINGPONG,  /* shift + green: each line's echoes fed to the other side, none (0) to all (max) */
    JIM_DELAY_PARAM_WOW,       /* shift + white: a slow wobble of the read head, none (0) to 3 ms (max) */
};
#define JIM_DELAY_TAP_HOLD 1u  /* green pressed: hold what is in the line, again: let go */

extern const jim_module jim_engine_delay;

#endif
