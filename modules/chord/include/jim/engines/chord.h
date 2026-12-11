/* The chord: a note effect (JIM_MODULE_NOTE) before a synth's or a drum's source. Each note played sounds with up to
 * six notes added, each at its own interval and its own share of the played note's velocity (chord.c). */
#ifndef JIM_ENGINES_CHORD_H
#define JIM_ENGINES_CHORD_H

#include "jim/module.h"

#define JIM_CHORD_NOTES 6u        /* the notes added */
#define JIM_CHORD_INTERVAL_MAX 36 /* semitones either way; 0: the note is off */
#define JIM_CHORD_HELD 32u        /* notes played held at once (one more ends the oldest) */

/* The controls, all endless (JIM_EVENT_TURN: `param` which, `value` the detents). On the first page the encoders turn
 * notes 1-4's intervals, with shift their velocities; on the second, blue and green turn notes 5 and 6 the same way
 * (white and orange unused). An orange click goes to the second page, a blue click back. */
enum {
    JIM_CHORD_PARAM_INTERVAL_A, /* blue: note 1 (page 2: note 5) */
    JIM_CHORD_PARAM_INTERVAL_B, /* green: note 2 (page 2: note 6) */
    JIM_CHORD_PARAM_INTERVAL_C, /* white: note 3 */
    JIM_CHORD_PARAM_INTERVAL_D, /* orange: note 4 */
    JIM_CHORD_PARAM_VELOCITY_A, /* shift + blue: note 1's velocity (page 2: note 5's) */
    JIM_CHORD_PARAM_VELOCITY_B, /* shift + green */
    JIM_CHORD_PARAM_VELOCITY_C, /* shift + white */
    JIM_CHORD_PARAM_VELOCITY_D, /* shift + orange */
};

extern const jim_module jim_engine_chord;

#endif
