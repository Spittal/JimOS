/* State-variable filter: DC gain, tuning at resonance, and stability when driven hard. */
#include "jim/dsp/svf.h"
#include "support/test.h"

/* Low-pass DC gain is 1: a constant input settles to itself. */
static void test_dc_gain(void)
{
    static const int32_t pitches[] = { 36 * 256, 60 * 256, 100 * 256 };
    for (unsigned i = 0; i < sizeof pitches / sizeof pitches[0]; i++) {
        jim_svf_coefs c = jim_svf_design(pitches[i], jim_svf_damping(0));
        jim_svf f = { 0, 0 };
        q31 out = 0;
        for (int n = 0; n < 20000; n++) {
            out = jim_svf_lowpass(&f, &c, 0x20000000); /* 0.25 */
        }
        int32_t error = out - 0x20000000;
        CHECK(error > -0x20000 && error < 0x20000); /* within 0.05% */
    }
}

/*
 * At high resonance the impulse response rings at the cutoff. Measure the
 * ringing period from upward zero crossings and compare with the design
 * pitch's frequency (Q about 25, so the damped frequency is within 0.02%).
 */
static void test_tuning(void)
{
    /* MIDI note, and its period in samples at 44.1 kHz, times 1000. */
    static const struct { int32_t note; int32_t period_x1000; } cases[] = {
        { 45, 400909 },  /* 110 Hz */
        { 69, 100227 },  /* 440 Hz */
        { 93, 25057 },   /* 1760 Hz */
        { 117, 6264 },   /* 7040 Hz */
    };
    for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        jim_svf_coefs c = jim_svf_design(cases[i].note * 256, jim_svf_damping(Q15_MAX));
        jim_svf f = { 0, 0 };
        q31 previous = 0;
        int32_t first = -1, last = -1, crossings = 0;
        for (int32_t n = 0; n < 40000 && crossings < 41; n++) {
            q31 out = jim_svf_lowpass(&f, &c, n == 0 ? 0x10000000 : 0);
            if (n > 0 && previous < 0 && out >= 0) {
                if (first < 0) {
                    first = n;
                } else {
                    last = n;
                }
                crossings++;
            }
            previous = out;
        }
        CHECK(crossings == 41);
        int32_t period_x1000 = (last - first) * 1000 / 40;
        int32_t error = period_x1000 - cases[i].period_x1000;
        /* within 0.5% (9 cents) */
        int32_t tolerance = cases[i].period_x1000 / 200;
        if (error < -tolerance || error > tolerance) {
            test_print("     note ");
            test_print_int(cases[i].note);
            test_print(" period x1000 ");
            test_print_int(period_x1000);
            test_print("\n");
        }
        CHECK(error >= -tolerance && error <= tolerance);
    }
}

/*
 * Maximum resonance, driven by a full-scale square wave at the cutoff: the
 * state saturates instead of wrapping, and once the input stops the filter
 * rings down to silence instead of staying stuck at a rail.
 */
static void test_stable_when_driven(void)
{
    jim_svf_coefs c = jim_svf_design(57 * 256, jim_svf_damping(Q15_MAX)); /* 220 Hz */
    jim_svf f = { 0, 0 };
    for (int n = 0; n < 44100; n++) {
        q31 in = (n / 100) & 1 ? Q31_MAX : Q31_MIN; /* 220.5 Hz square */
        (void)jim_svf_lowpass(&f, &c, in);
    }
    q31 out = 0;
    for (int n = 0; n < 44100; n++) {
        out = jim_svf_lowpass(&f, &c, 0);
    }
    CHECK(out > -0x10000 && out < 0x10000); /* below -90 dBFS after 1 s */
    CHECK(f.ic1 > -0x10000 && f.ic1 < 0x10000);
}

/* Coefficients stay in range over the whole pitch and resonance range. */
static void test_coefficients_in_range(void)
{
    for (int32_t pitch = -256; pitch <= JIM_SVF_PITCH_MAX + 256; pitch += 37) {
        for (int32_t r = 0; r <= Q15_MAX; r += 4681) {
            jim_svf_coefs c = jim_svf_design(pitch, jim_svf_damping((q15)r));
            CHECK(c.a1 > 0 && c.a2 >= 0 && c.a3 >= 0);
            /* a2 = g / (1 + g^2 + g k) is at most 1 / (2 + k) <= 0.5 */
            CHECK(c.a2 <= 0x40000000 + 0x1000);
        }
    }
}

int main(void)
{
    test_print("test_svf\n");
    RUN(test_dc_gain);
    RUN(test_tuning);
    RUN(test_stable_when_driven);
    RUN(test_coefficients_in_range);
    return test_summary();
}
