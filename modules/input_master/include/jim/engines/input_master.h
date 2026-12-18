/*
 * The master (issue #84; the guide's output into the input): an input module hearing what the unit plays
 * (JIM_ROUTE_MASTER: the master after its effects and the recorder, before the click, a chunk late), passed through to
 * the input channel, so a sampler on the synth or the drum samples the unit itself. The core never lets the input
 * channel be heard on it (it would hear itself). Its page: the sound as a scrolling waveform; no controls.
 */
#ifndef JIM_ENGINES_INPUT_MASTER_H
#define JIM_ENGINES_INPUT_MASTER_H

#include "jim/module.h"

extern const jim_module jim_engine_input_master;

#endif
