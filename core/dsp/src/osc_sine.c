#include "jim/dsp/osc_sine.h"

#include "tables.h"

#define FRACTION_BITS 16
#define INDEX_SHIFT (32 - JIM_SINE_TABLE_BITS)
#define FRACTION_SHIFT (INDEX_SHIFT - FRACTION_BITS)

q31 jim_sine_at(jim_phase phase)
{
    uint32_t index = phase >> INDEX_SHIFT;
    int32_t fraction = (int32_t)((phase >> FRACTION_SHIFT) & 0xFFFFu);
    int32_t a = jim_sine_table[index];
    int32_t b = jim_sine_table[index + 1];
    /* |b - a| <= 403 for this table, so the product fits 32 bits. */
    return (q31)(a * 65536 + (b - a) * fraction);
}

uint32_t jim_note_to_increment(uint8_t note)
{
    return jim_note_increment[note & 0x7Fu];
}
