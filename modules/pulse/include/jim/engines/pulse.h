/* pulse: the sync pulse out, an effect module (issue #74). */
#ifndef JIM_ENGINES_PULSE_H
#define JIM_ENGINES_PULSE_H

#include "jim/module.h"

/* its parameters: the encoders, blue first */
enum { PULSE_PARAM_RATE, PULSE_PARAM_LEVEL, PULSE_PARAM_MIX, PULSE_PARAM_LENGTH };

extern const jim_module jim_engine_pulse;

#endif
