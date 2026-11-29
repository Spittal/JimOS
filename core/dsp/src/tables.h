/* Private to core/dsp: generated lookup tables (tools/gen_tables.py). */
#ifndef JIM_DSP_TABLES_H
#define JIM_DSP_TABLES_H

#include <stdint.h>

#include "jim/dsp/fixed.h"

#define JIM_SINE_TABLE_BITS 9
#define JIM_SINE_TABLE_SIZE ((1 << JIM_SINE_TABLE_BITS) + 1)

extern const q15 jim_sine_table[JIM_SINE_TABLE_SIZE];
extern const uint32_t jim_note_increment[128];

#endif
