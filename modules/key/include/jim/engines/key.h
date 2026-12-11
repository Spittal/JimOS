/* The key: a note effect (JIM_MODULE_NOTE) before a synth's or a drum's source. Every note played is moved into a
 * key, a root and a scale, by the nearest note of it, the next below or the next above (key.c). */
#ifndef JIM_ENGINES_KEY_H
#define JIM_ENGINES_KEY_H

#include "jim/module.h"

#define JIM_INKEY_HELD 32u /* notes played held at once (one more ends the oldest) */

/* Its parameters (JIM_INKEY_: "in key", apart from jim/input.h's keys): the encoders, blue first (choices). */
enum {
    JIM_INKEY_PARAM_ROOT,  /* blue: the root, c to b */
    JIM_INKEY_PARAM_SCALE, /* green: the scale (JIM_INKEY_SCALES of them; the last, chromatic, moves nothing) */
    JIM_INKEY_PARAM_SNAP,  /* white: a note outside the key goes to the nearest note in it (a tie: down), down or up */
};

#define JIM_INKEY_SCALES 13u

extern const jim_module jim_engine_key;

#endif
