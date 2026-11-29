#include "jim/dsp/osc_sine.h"

#include "tables.h"

/* jim_sine_at and the block kernels are static inline in osc_sine.h. */

uint32_t jim_note_to_increment(uint8_t note)
{
    return jim_note_increment[note & 0x7Fu];
}
