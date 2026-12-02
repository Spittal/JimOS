/* Sub: two-oscillator subtractive synth, 16 voices, stereo. The M1 reference voice. */
#ifndef JIM_ENGINES_SUB_H
#define JIM_ENGINES_SUB_H

#include "jim/module.h"

extern const jim_module jim_engine_sub;

/* The same engine without the stereo spread; built only for the benchmark. */
extern const jim_module jim_engine_sub_mono;
/* The same with 4-point polyBLEP oscillators (E13), for comparison. */
extern const jim_module jim_engine_sub_blep4;

#endif
