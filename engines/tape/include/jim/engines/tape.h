/* The tape module (docs/plans/tape.md). */
#ifndef JIM_ENGINES_TAPE_H
#define JIM_ENGINES_TAPE_H

#include "jim/module.h"

#define JIM_TAPE_TRACKS 8u /* the owner, 2026-12-01: eight, where the original OP-1 has four */

extern const jim_module jim_engine_tape;

#endif
