#include "jim/dsp/osc_blep.h"

jim_blep_norm jim_blep_norm_for(uint32_t increment)
{
    if (increment < (1u << 14)) {
        increment = 1u << 14;
    }
    jim_blep_norm n = { 0, 0 };
    while ((increment >> n.shift) >= (1u << 15)) {
        n.shift++;
    }
    n.recip = (int32_t)((1u << 30) / (increment >> n.shift));
    return n;
}
