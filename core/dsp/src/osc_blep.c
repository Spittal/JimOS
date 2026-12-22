#include "jim/dsp/osc_blep.h"

jim_blep_norm jim_blep_norm_for(uint32_t increment)
{
    if (increment < (1u << 14)) {
        increment = 1u << 14;
    }
    /* The highest set bit b by halving (the loop of up to 17 shifts it replaces cost about 150 cycles: bench_voice);
     * shift b - 14 puts increment >> shift in [2^14, 2^15). */
    uint32_t v = increment, b = 0;
    if (v >= 1u << 16) { v >>= 16; b += 16; }
    if (v >= 1u << 8) { v >>= 8; b += 8; }
    if (v >= 1u << 4) { v >>= 4; b += 4; }
    if (v >= 1u << 2) { v >>= 2; b += 2; }
    if (v >= 1u << 1) { b += 1; }
    jim_blep_norm n = { b > 14 ? b - 14 : 0, 0 };
    n.recip = (int32_t)u32_div_u15(1u << 30, increment >> n.shift);
    return n;
}
