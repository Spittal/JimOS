/* Endless (docs/further-reading/plans/m5-time.md; the OP-1 guide 7.3-7.4, p. 16-17): a step sequencer recorded from the keyboard and
 * played transposed by it. A note effect (JIM_MODULE_NOTE) before a synth's or a drum's source. */
#ifndef JIM_ENGINES_ENDLESS_H
#define JIM_ENGINES_ENDLESS_H

#include "jim/module.h"

/* Its parameters: the encoders, then with shift. */
enum {
    JIM_ENDLESS_PARAM_STEP,      /* blue: the step's length, 1/4 to 1/32T (choices) */
    JIM_ENDLESS_PARAM_SWING,     /* green: 50% (none) to 75% */
    JIM_ENDLESS_PARAM_PATTERN,   /* white: which steps of 16 play (choices; "none": all) */
    JIM_ENDLESS_PARAM_HOLD,      /* orange: off, on (keeps playing with no key held) */
    JIM_ENDLESS_PARAM_CRANK,     /* shift + blue: endless, a step a detent by hand */
    JIM_ENDLESS_PARAM_KEYS,      /* shift + green: a key transposes the sequence, or only starts it (drums) */
    JIM_ENDLESS_PARAM_ROTATE,    /* shift + white: endless, turns the pattern a step a detent */
    JIM_ENDLESS_PARAM_DIRECTION, /* shift + orange: forward, reverse, random */
};

#define JIM_ENDLESS_STEPS 128u /* the most it holds (the guide, 7.3) */
#define JIM_ENDLESS_REST 0xFFu /* a step that plays nothing */
#define JIM_ENDLESS_TIE 0xFEu  /* a step that holds the note before it (a long note) */
#define JIM_ENDLESS_ROOT 60u   /* C4: the key that plays the notes as they were recorded */

extern const jim_module jim_engine_endless;

#endif
