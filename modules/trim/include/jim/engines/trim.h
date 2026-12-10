/* trim: a level on the master after its effects, the example of the master-secondary type (E300). */
#ifndef JIM_ENGINES_TRIM_H
#define JIM_ENGINES_TRIM_H

#include "jim/module.h"

enum { TRIM_PARAM_LEVEL = 0 }; /* blue: silent (0) to unity (max: the sound passes as it came) */

extern const jim_module jim_engine_trim;

#endif
