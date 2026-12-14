/* The arpeggiator (docs/further-reading/plans/m5-time.md; the OP-1 guide 7.13-7.14, p. 21-22): the notes held, played one at a time
 * on the clock, with notes added by type. A note effect (JIM_MODULE_NOTE) before a synth's or a drum's source. */
#ifndef JIM_ENGINES_ARP_H
#define JIM_ENGINES_ARP_H

#include "jim/module.h"

/* Its parameters: the encoders, then with shift (the guide's layout, p. 22). */
enum {
    JIM_ARP_PARAM_STEP,    /* blue: the step's length, 1/4 to 1/32T (choices; 1/16 to start) */
    JIM_ARP_PARAM_MODE,    /* green: trigger mode: none, once, each, all, trig (choices) */
    JIM_ARP_PARAM_PATTERN, /* white: trigger pattern of 16: x a note, - a dash (choices; "none": all notes) */
    JIM_ARP_PARAM_HOLD,    /* orange: off, on (the notes stay after the keys are released) */
    JIM_ARP_PARAM_LENGTH,  /* shift + blue: note length, 1 to 64 ticks (96 a beat) */
    JIM_ARP_PARAM_TYPE,    /* shift + green: the notes added: octave, octave +/-, +7 +9 -5, 2 4 5 7 9 (choices) */
    JIM_ARP_PARAM_DASH,    /* shift + white: a dash skips (the arpeggio waits) or pauses (a note is left out) */
    JIM_ARP_PARAM_SWING,   /* shift + orange: 50% (none) to 75% */
};

#define JIM_ARP_HELD 16u /* notes it holds at once */

extern const jim_module jim_engine_arp;

#endif
