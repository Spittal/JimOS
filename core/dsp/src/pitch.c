#include "jim/dsp/pitch.h"

#include "tables.h"

uint32_t jim_pitch_increment(int32_t pitch)
{
    if (pitch < 0) {
        pitch = 0;
    } else if (pitch > JIM_PITCH_MAX) {
        pitch = JIM_PITCH_MAX;
    }
    const uint32_t inc = jim_note_increment[(uint32_t)pitch >> 8];
    const uint32_t f = jim_pitch_fraction[(uint32_t)pitch & 255u];
    /* inc < 2^31 (note 127 is 1.22e9), so (inc >> 16) * f < 2^15 * 2^16 and the doubling fits. */
    return (((inc >> 16) * f) << 1) + (((inc & 0xFFFFu) * f) >> 15);
}
