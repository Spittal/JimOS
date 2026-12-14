/* The tape module (docs/further-reading/plans/tape.md). */
#ifndef JIM_ENGINES_TAPE_H
#define JIM_ENGINES_TAPE_H

#include "jim/module.h"

#define JIM_TAPE_TRACKS 8u /* the owner, 2026-12-01: eight, where the original OP-1 has four */
#define JIM_TAPE_BPM 120u  /* the grid's tempo without a clock (the core's state), and the slide's step */
#define JIM_TAPE_STATE_BYTES 6144u /* the tape's state at most, for a test's buffer (the core sizes it from state_size: ADR 0013) */

extern const jim_module jim_engine_tape;

#endif
