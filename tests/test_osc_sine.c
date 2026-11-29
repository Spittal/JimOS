/* Sine oscillator and pitch table. The accuracy sweep needs libm (host only). */
#include "jim/dsp/osc_sine.h"
#include "support/test.h"

static void test_key_points(void)
{
    CHECK_EQ_I(jim_sine_at(0), 0);
    CHECK_EQ_I(jim_sine_at(0x40000000u), 32767 * 65536); /* quarter cycle: peak */
    CHECK_EQ_I(jim_sine_at(0xC0000000u), -32767 * 65536);
}

static void test_pitch(void)
{
    CHECK_EQ_I(jim_note_to_increment(69), 42852281); /* A4: round(440 * 2^32 / 44100) */
    int64_t octave_error = (int64_t)jim_note_to_increment(81) - 2 * (int64_t)jim_note_to_increment(69);
    CHECK(octave_error >= -1 && octave_error <= 1);
    for (uint8_t note = 1; note < 128; note++) {
        CHECK(jim_note_to_increment(note) > jim_note_to_increment(note - 1));
    }
}

static uint32_t lcg(uint32_t *seed)
{
    *seed = *seed * 1664525u + 1013904223u;
    return *seed;
}

/* jim_sine_q15_at is q31_to_q15(jim_sine_at()) computed directly. */
static void test_q15_identity(void)
{
    static const uint32_t fractions[] = { 0, 1, 0x7FFF, 0x8000, 0x8001, 0xFFFE, 0xFFFF };
    for (uint32_t segment = 0; segment < (1u << JIM_SINE_TABLE_BITS); segment++) {
        for (unsigned k = 0; k < sizeof fractions / sizeof fractions[0]; k++) {
            jim_phase phase = (segment << JIM_SINE_INDEX_SHIFT) | (fractions[k] << JIM_SINE_FRACTION_SHIFT)
                              | (segment & 0x7Fu);
            if (jim_sine_q15_at(phase) != q31_to_q15(jim_sine_at(phase))) {
                CHECK_EQ_I(jim_sine_q15_at(phase), q31_to_q15(jim_sine_at(phase)));
                return;
            }
        }
    }
    uint32_t seed = 7;
    for (int i = 0; i < 20000; i++) {
        jim_phase phase = lcg(&seed);
        if (jim_sine_q15_at(phase) != q31_to_q15(jim_sine_at(phase))) {
            CHECK_EQ_I(jim_sine_q15_at(phase), q31_to_q15(jim_sine_at(phase)));
            return;
        }
    }
}

#define MIX_MAX 67u

/* Run the dispatched kernel and the portable specification on the same input. */
static int mix_matches(jim_phase phase, uint32_t increment, q15 gain, unsigned shift,
                       uint32_t frames, uint32_t *seed)
{
    /* Guard words either side catch a kernel that writes out of bounds. */
    q31 fast[MIX_MAX + 2], slow[MIX_MAX + 2];
    for (uint32_t n = 0; n < frames + 2; n++) {
        fast[n] = slow[n] = (q31)(lcg(seed) >> 2) - 0x20000000;
    }
    jim_phase fast_end = jim_sine_mix_block(fast + 1, phase, increment, gain, shift, frames);
    jim_phase slow_end = jim_sine_mix_block_portable(slow + 1, phase, increment, gain, shift, frames);
    int ok = fast_end == slow_end;
    for (uint32_t n = 0; n < frames + 2; n++) {
        ok &= fast[n] == slow[n];
    }
    if (!ok) {
        test_print("     mismatch: phase ");
        test_print_hex(phase);
        test_print(" increment ");
        test_print_hex(increment);
        test_print(" gain ");
        test_print_int(gain);
        test_print(" shift ");
        test_print_int(shift);
        test_print(" frames ");
        test_print_int(frames);
        test_print("\n");
    }
    return ok;
}

/*
 * The mix kernel (an assembly fast path on Blackfin) against its portable
 * definition: every table segment at every fraction edge, then random
 * phases, increments, gains, shifts and lengths, including 0 and 1 frames.
 */
static void test_mix_block_matches_portable(void)
{
    uint32_t seed = 11;
    static const uint32_t fractions[] = { 0, 1, 0x7FFF, 0x8000, 0xFFFF };
    for (uint32_t segment = 0; segment < (1u << JIM_SINE_TABLE_BITS); segment++) {
        for (unsigned k = 0; k < sizeof fractions / sizeof fractions[0]; k++) {
            jim_phase phase = (segment << JIM_SINE_INDEX_SHIFT) | (fractions[k] << JIM_SINE_FRACTION_SHIFT);
            if (!mix_matches(phase, 0, Q15_MAX, 0, 1, &seed)) {
                CHECK(0);
                return;
            }
        }
    }
    static const q15 gains[] = { 0, 1, -1, Q15_MAX, Q15_MIN, 0x4000, -12345 };
    static const unsigned shifts[] = { 0, 1, 4, 15, 31 };
    static const uint32_t lengths[] = { 0, 1, 2, 3, 31, 32, MIX_MAX };
    for (unsigned g = 0; g < sizeof gains / sizeof gains[0]; g++) {
        for (unsigned h = 0; h < sizeof shifts / sizeof shifts[0]; h++) {
            for (unsigned l = 0; l < sizeof lengths / sizeof lengths[0]; l++) {
                if (!mix_matches(lcg(&seed), lcg(&seed), gains[g], shifts[h], lengths[l], &seed)) {
                    CHECK(0);
                    return;
                }
            }
        }
    }
    for (int i = 0; i < 3000; i++) {
        uint32_t frames = lcg(&seed) % (MIX_MAX + 1);
        if (!mix_matches(lcg(&seed), lcg(&seed), (q15)(lcg(&seed) >> 16), lcg(&seed) % 32u,
                         frames, &seed)) {
            CHECK(0);
            return;
        }
    }
}

/* The q15 block renderer is the per-sample function in a loop. */
static void test_block_q15(void)
{
    q15 out[40];
    jim_phase end = jim_sine_block_q15(out, 0x12345678u, 0x01020304u, 40);
    CHECK(end == 0x12345678u + 40u * 0x01020304u);
    for (uint32_t n = 0; n < 40; n++) {
        CHECK_EQ_I(out[n], jim_sine_q15_at(0x12345678u + n * 0x01020304u));
    }
}

#ifdef JIM_TEST_HOST
#include <math.h>

static void test_accuracy(void)
{
    double worst = 0.0;
    for (uint32_t i = 0; i < 100000; i++) {
        jim_phase phase = i * 42949u + 12345u;
        double want = sin(2.0 * 3.14159265358979323846 * (double)phase / 4294967296.0);
        double got = (double)jim_sine_at(phase) / 2147483648.0;
        double error = fabs(got - want);
        worst = error > worst ? error : worst;
    }
    CHECK(worst < 1.0 / 16384.0); /* better than 2^-14 */
}
#endif

int main(void)
{
    test_print("test_osc_sine\n");
    test_print(JIM_DSP_BFIN_FAST_PATHS ? "  (Blackfin fast paths)\n" : "  (portable definitions)\n");
    RUN(test_key_points);
    RUN(test_pitch);
    RUN(test_q15_identity);
    RUN(test_block_q15);
    RUN(test_mix_block_matches_portable);
#ifdef JIM_TEST_HOST
    RUN(test_accuracy);
#endif
    return test_summary();
}
