/* The metronome (docs/plans/m5-time.md; the OP-1 guide 10, p. 32-33): the clock slot's module (JIM_MODULE_CLOCK). It
 * sets the tempo every module reads (its clock_out: BPM, beats a bar, running) and makes the click. The tempo key shows
 * its page; pressed again there, it taps the tempo. */
#ifndef JIM_ENGINES_METRONOME_H
#define JIM_ENGINES_METRONOME_H

#include "jim/module.h"

enum {
    JIM_METRONOME_PARAM_TEMPO, /* blue: endless, a BPM a detent (40-300) */
    JIM_METRONOME_PARAM_METER, /* green: beats a bar, 2 to 7 (choices; 4 to start) */
    JIM_METRONOME_PARAM_LEVEL, /* white: the click's level */
    JIM_METRONOME_PARAM_CLICK, /* orange: the click's pitch; all the way down, off (the guide, 10.3) */
    JIM_METRONOME_PARAM_FINE,  /* shift + blue: endless, 0.1 BPM a detent (the guide, 10.2) */
};

#define JIM_METRONOME_TAPS 4u            /* intervals averaged */
#define JIM_METRONOME_TAP_GAP 88200u     /* frames: a longer gap between taps starts again (2 s) */

extern const jim_module jim_engine_metronome;

#endif
