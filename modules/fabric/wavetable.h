/* Fabric's wavetables (private): five tables of eight frames, each frame one of jim/dsp/wave.h's waves. Built once, at
 * init, into big memory. */
#ifndef FABRIC_WAVETABLE_H
#define FABRIC_WAVETABLE_H

#include "jim/dsp/wave.h"

#define FABRIC_TABLES 5
#define FABRIC_FRAMES 8
#define FABRIC_TABLE_BYTES (FABRIC_TABLES * FABRIC_FRAMES * JIM_WAVE_LENGTH * 2u)
/* Room to work in while building: a wave's own, and its harmonics. */
#define FABRIC_WORK_BYTES (JIM_WAVE_WORK * 4u + JIM_WAVE_HARMONICS * 2u)

/* Harmonic h (from 1) of table t's frame f (0..7), Q15: the recipe the tables are built from (and the screen's strings
 * vibrate with). */
int32_t fabric_harmonic(int t, int f, int h);
/* Builds every table into `waves` (FABRIC_TABLE_BYTES), using `work` (FABRIC_WORK_BYTES). Cold: about 0.2 s,
 * an inverse transform a band limit. */
void fabric_build(int16_t *waves, int32_t *work);

#endif
