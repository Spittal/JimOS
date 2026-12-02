/* State-variable filter: DC gain, tuning at resonance, stability when driven hard, and each step against a 64-bit
 * reference. */
#include "jim/dsp/svf.h"
#include "support/reference.h"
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

/* The steps' definitions (svf.h), each operation by its 64-bit reference (support/reference.h). */
static jim_svf_out reference_step(jim_svf *f, const jim_svf_coefs *c, q31 in)
{
    q31 v3 = reference_sub_sat(in, f->ic2);
    q31 v1 = reference_add_sat(reference_mul_q31(c->a1, f->ic1), reference_mul_q31(c->a2, v3));
    q31 v2 = reference_add_sat(f->ic2,
                               reference_add_sat(reference_mul_q31(c->a2, f->ic1), reference_mul_q31(c->a3, v3)));
    f->ic1 = reference_sub_sat(reference_add_sat(v1, v1), f->ic1);
    f->ic2 = reference_sub_sat(reference_add_sat(v2, v2), f->ic2);
    return (jim_svf_out){ v1, v2 };
}

static jim_svf_out reference_step_g(jim_svf *f, q31 a1, q31 a2, q31 g_half, q31 in)
{
    q31 v3 = reference_sub_sat(in, f->ic2);
    q31 v1 = reference_add_sat(reference_mul_q31(a1, f->ic1), reference_mul_q31(a2, v3));
    q31 gv = reference_mul_q31(v1, g_half);
    q31 v2 = reference_add_sat(f->ic2, reference_add_sat(gv, gv));
    f->ic1 = reference_sub_sat(reference_add_sat(v1, v1), f->ic1);
    f->ic2 = reference_sub_sat(reference_add_sat(v2, v2), f->ic2);
    return (jim_svf_out){ v1, v2 };
}

/* One step of each kind from the same state: outputs and new state equal the references', and jim_svf_lowpass is
 * jim_svf_step's low-pass. */
static int steps_match(jim_svf state, jim_svf_coefs c, q31 in)
{
    jim_svf f = state, r = state, l = state;
    const jim_svf_out got = jim_svf_step(&f, &c, in), want = reference_step(&r, &c, in);
    const q31 low = jim_svf_lowpass(&l, &c, in);
    int ok = got.band == want.band && got.low == want.low && f.ic1 == r.ic1 && f.ic2 == r.ic2;
    ok = ok && low == want.low && l.ic1 == r.ic1 && l.ic2 == r.ic2;
    f = r = state; /* the three-product step, a3 standing in for g_half */
    const jim_svf_out got_g = jim_svf_step_g(&f, c.a1, c.a2, c.a3, in);
    const jim_svf_out want_g = reference_step_g(&r, c.a1, c.a2, c.a3, in);
    return ok && got_g.band == want_g.band && got_g.low == want_g.low && f.ic1 == r.ic1 && f.ic2 == r.ic2;
}

static void test_steps_match_reference(void)
{
    /* Zero, the smallest values, a half and the extremes: every sum saturates somewhere among them. */
    static const q31 edge[] = { 0, 1, -1, 0x40000000, Q31_MAX, Q31_MIN };
    enum { EDGES = sizeof edge / sizeof edge[0] };
    for (unsigned i = 0; i < EDGES * EDGES * EDGES; i++) {
        for (unsigned j = 0; j < EDGES * EDGES * EDGES; j++) {
            const jim_svf state = { edge[i % EDGES], edge[i / EDGES % EDGES] };
            const jim_svf_coefs c = { edge[j % EDGES], edge[j / EDGES % EDGES], edge[j / (EDGES * EDGES)] };
            SWEEP_CHECK(steps_match(state, c, edge[i / (EDGES * EDGES)]), 1);
        }
    }
    uint32_t seed = 13;
    for (int i = 0; i < 20000; i++) {
        /* Any state and input; coefficients in a filter's range [0, 1) half the time, anything otherwise. */
        const uint32_t mask = i & 1 ? 0x7FFFFFFFu : 0xFFFFFFFFu;
        const jim_svf state = { (q31)lcg(&seed), (q31)lcg(&seed) };
        const jim_svf_coefs c = { (q31)(lcg(&seed) & mask), (q31)(lcg(&seed) & mask), (q31)(lcg(&seed) & mask) };
        SWEEP_CHECK(steps_match(state, c, (q31)lcg(&seed)), 1);
    }
    /* A filter running: designed coefficients, noise in at a quarter scale, state carried from step to step. */
    jim_svf_coefs c = jim_svf_design(72 * 256, jim_svf_damping(20000));
    jim_svf f = { 0, 0 }, r = { 0, 0 };
    for (int n = 0; n < 5000; n++) {
        const q31 in = (q31)lcg(&seed) >> 2;
        const jim_svf_out got = jim_svf_step(&f, &c, in), want = reference_step(&r, &c, in);
        SWEEP_CHECK(got.band == want.band && got.low == want.low && f.ic1 == r.ic1 && f.ic2 == r.ic2, 1);
    }
}

/*
 * The two steps are the same filter: with g_half = g / 2 = a2 / (2 a1) they differ only in rounding. An impulse
 * through both at Q 1: the outputs stay within 2^-22 of each other (measured: 287 LSB, at the lowest pitch), and
 * are not silent.
 */
static void test_step_g_is_the_same_filter(void)
{
    static const int32_t pitches[] = { 40 * 256, 72 * 256, 110 * 256 };
    for (unsigned i = 0; i < sizeof pitches / sizeof pitches[0]; i++) {
        const jim_svf_coefs c = jim_svf_design(pitches[i], 1 << 28);
        const q31 g_half = (q31)(((int64_t)c.a2 << 30) / c.a1);
        jim_svf f = { 0, 0 }, g = { 0, 0 };
        int32_t worst = 0, peak = 0;
        for (int n = 0; n < 2000; n++) {
            const q31 in = n == 0 ? 0x20000000 : 0;
            const jim_svf_out a = jim_svf_step(&f, &c, in), b = jim_svf_step_g(&g, c.a1, c.a2, g_half, in);
            int32_t band = a.band - b.band, low = a.low - b.low;
            band = band < 0 ? -band : band;
            low = low < 0 ? -low : low;
            worst = band > worst ? band : worst;
            worst = low > worst ? low : worst;
            peak = a.band > peak ? a.band : peak;
        }
        if (worst >= (1 << 9)) {
            test_print("     worst difference ");
            test_print_int(worst);
            test_print("\n");
        }
        CHECK(worst < (1 << 9));
        CHECK(peak > (1 << 20));
    }
}

int main(void)
{
    test_print("test_svf\n");
    RUN(test_dc_gain);
    RUN(test_tuning);
    RUN(test_stable_when_driven);
    RUN(test_coefficients_in_range);
    RUN(test_steps_match_reference);
    RUN(test_step_g_is_the_same_filter);
    return test_summary();
}
