/* Private to core/dsp: generated lookup tables (tools/gen_tables.py). */
#ifndef JIM_DSP_TABLES_H
#define JIM_DSP_TABLES_H

#include <stdint.h>

#include "jim/dsp/fixed.h"
#include "jim/dsp/osc_sine.h" /* declares jim_sine_table, used by inline code */

/* (a[i] << 16) | (uint16_t)(a[i+1] - a[i]) for segment i of jim_sine_table. */
extern const uint32_t jim_sine_packed[JIM_SINE_TABLE_SIZE - 1];

extern const uint32_t jim_note_increment[128];

#define JIM_SVF_G_POINTS 129
extern const q31 jim_svf_g_table[JIM_SVF_G_POINTS];

#define JIM_FFT_COS_POINTS 513 /* a quarter turn of 2048, and the end point */
extern const q31 jim_fft_cos_table[JIM_FFT_COS_POINTS];

#define JIM_LOG2_POINTS 33
extern const int32_t jim_log2_fraction[JIM_LOG2_POINTS];

/* The shared voice (voice_tables.c); jim_pitch_coarse and jim_pitch_fine are declared in jim/dsp/pitch.h. */
#include "jim/dsp/pitch.h"
/* Read-only data read only off the audio path's steady state (a setting changed): SDRAM on the unit (op1.ld's
 * .sdram_rodata, E99), where L1 data is nearly full. */
#if defined(__bfin__)
#define JIM_SLOW_RODATA __attribute__((section(".sdram_rodata")))
#else
#define JIM_SLOW_RODATA
#endif
#define JIM_VOICE_POINTS 129
extern const int32_t jim_curve_line_table[JIM_VOICE_POINTS];
extern const int32_t jim_curve_fall_table[JIM_VOICE_POINTS];
extern const int32_t jim_voice_glide_table[JIM_VOICE_POINTS];
extern const int32_t jim_voice_glide_rate_table[JIM_VOICE_POINTS];
extern const int32_t jim_voice_bend_glide_table[JIM_VOICE_POINTS]; /* E352 */

#endif
