/* Twin (E344): two pattern sequencers played together from the keyboard. The keyboard's left half picks sequencer
 * a's patterns, its right half sequencer b's; both play on the transport's clock. A note effect (JIM_MODULE_NOTE). */
#ifndef JIM_ENGINES_TWIN_H
#define JIM_ENGINES_TWIN_H

#include "jim/module.h"

/* Its parameters: the encoders, then with shift. */
enum {
    JIM_TWIN_PARAM_STEP,      /* blue: the step's length, 1/4 to 1/32T (choices) */
    JIM_TWIN_PARAM_SWING,     /* green: 50% (none) to 75% */
    JIM_TWIN_PARAM_TRANSPOSE, /* white: both sequencers, -12 to +12 semitones (choices) */
    JIM_TWIN_PARAM_LATCH,     /* orange: off (a pattern plays while its key is held), on (a key starts or stops it) */
    JIM_TWIN_PARAM_LENGTH,    /* shift + blue: endless, the edited pattern's steps, 1 to 16 */
    JIM_TWIN_PARAM_VELOCITY,  /* shift + green: endless, the edited step's velocity */
    JIM_TWIN_PARAM_NOTE,      /* shift + white: endless, the edited step's note, a semitone a detent */
    JIM_TWIN_PARAM_GATE,      /* shift + orange: endless, the edited step's length: 1/4, 1/2, 3/4, full, tie */
};

/* Its taps (encoder clicks). */
enum {
    JIM_TWIN_TAP_ALL_OFF = 2, /* white: every latched pattern stops */
    JIM_TWIN_TAP_REST = 6,    /* shift + white: the edited step a rest, or a note again */
};

#define JIM_TWIN_PATTERNS 12u   /* a sequencer's patterns: one for each key of its half */
#define JIM_TWIN_STEPS 16u      /* a pattern's steps, at most */
#define JIM_TWIN_FIRST_KEY 53u  /* F3: the keyboard's first key at octave 0 (its halves are F3-E4 and F4-E5) */
#define JIM_TWIN_GATE_FULL 4u   /* a step's length in quarters of a step: 1-4 */
#define JIM_TWIN_GATE_TIE 5u    /* a step that holds the note before it */
#define JIM_TWIN_REST 0x80u     /* a step's velocity with this bit: a rest (its note and velocity kept for later) */

extern const jim_module jim_engine_twin;

#endif
