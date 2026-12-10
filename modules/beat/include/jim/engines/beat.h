/* beat: a JimOS clock module. */
#ifndef JIM_ENGINES_BEAT_H
#define JIM_ENGINES_BEAT_H

#include "jim/module.h"

enum { BEAT_PARAM_TEMPO, BEAT_PARAM_LEVEL }; /* its parameters: the encoders, blue first */

extern const jim_module jim_engine_beat;

#endif
