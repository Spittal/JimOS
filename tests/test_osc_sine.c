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
#ifdef JIM_TEST_HOST
    RUN(test_accuracy);
#endif
    return test_summary();
}
