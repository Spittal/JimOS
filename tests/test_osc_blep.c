/* polyBLEP sawtooth: exact away from the step, continuous across it, never overflows. */
#include "jim/dsp/osc_blep.h"
#include "support/test.h"

static uint32_t lcg(uint32_t *seed)
{
    *seed = *seed * 1664525u + 1013904223u;
    return *seed;
}

/* More than one increment from the step, the output is the naive saw exactly. */
static void test_naive_away_from_step(void)
{
    uint32_t increment = jim_note_to_increment(69);
    jim_blep_norm norm = jim_blep_norm_for(increment);
    uint32_t seed = 1;
    for (int i = 0; i < 5000; i++) {
        jim_phase phase = lcg(&seed);
        uint32_t distance = (int32_t)phase < 0 ? (uint32_t)-(int32_t)phase : phase;
        if (distance > increment) {
            if (jim_blep_saw(phase, increment, norm) != (q31)(phase ^ 0x80000000u)) {
                CHECK(0);
                return;
            }
        }
    }
}

/*
 * The step is spread over two samples. If it falls a fraction a of the way
 * between them, the jump is 1 + 2a - 2a^2 full-scale units: at most 1.5
 * (a = 0.5), against the naive saw's 2. Check that bound at several pitches.
 */
static void test_step_is_smoothed(void)
{
    for (uint8_t note = 24; note <= 108; note += 12) {
        uint32_t increment = jim_note_to_increment(note);
        jim_blep_norm norm = jim_blep_norm_for(increment);
        jim_phase phase = 0x80000000u + 12345u; /* arbitrary sub-sample offset */
        int64_t worst_jump = 0;
        q31 previous = jim_blep_saw(phase, increment, norm);
        for (uint32_t n = 0; n < 3u * (0xFFFFFFFFu / increment); n++) {
            phase += increment;
            q31 out = jim_blep_saw(phase, increment, norm);
            int64_t jump = (int64_t)previous - out;
            worst_jump = jump > worst_jump ? jump : worst_jump;
            previous = out;
        }
        /* 1.5 full scale (3 * 2^30), plus the ramp's own slope and rounding. */
        CHECK(worst_jump <= 0xC0000000LL + 2 * (int64_t)increment + 0x10000);
        CHECK(worst_jump > 0x80000000LL); /* still a step, not smeared away */
    }
}

/* The correction from 64-bit arithmetic: sign * (1 - |x|)^2 in Q31. */
static int64_t reference_saw(jim_phase phase, uint32_t increment)
{
    int64_t d = (int32_t)phase;
    int64_t distance = d < 0 ? -d : d;
    int64_t naive = (int32_t)(phase ^ 0x80000000u);
    if (distance >= increment) {
        return naive;
    }
    int64_t y = ((int64_t)increment - distance) * 32768 / increment; /* Q15 */
    int64_t residual = y * y * 2;
    return naive + (d >= 0 ? residual : -residual);
}

/*
 * Every pitch, near the step on both sides where the correction acts: the
 * result matches the 64-bit reference to within the Q15 precision of
 * (1 - |x|), so nothing wraps.
 */
static void test_matches_reference(void)
{
    uint32_t seed = 2;
    for (int i = 0; i < 20000; i++) {
        uint32_t increment = (lcg(&seed) >> 2) | (1u << 14); /* up to 2^30: 11 kHz */
        jim_blep_norm norm = jim_blep_norm_for(increment);
        jim_phase phase = (lcg(&seed) % (2u * increment)) - increment;
        int64_t error = jim_blep_saw(phase, increment, norm) - reference_saw(phase, increment);
        if (error < -(1 << 18) || error > (1 << 18)) {
            test_print("     increment ");
            test_print_hex(increment);
            test_print(" phase ");
            test_print_hex(phase);
            test_print("\n");
            CHECK(0);
            return;
        }
    }
}

/* ---- 4-point form ---- */

/* Two or more increments from the step, the 4-point saw is the naive saw exactly. */
static void test_blep4_naive_away_from_step(void)
{
    uint32_t seed = 3;
    for (int i = 0; i < 5000; i++) {
        uint32_t increment = (lcg(&seed) >> 3) | (1u << 14); /* below 2^29 */
        jim_blep_norm norm = jim_blep_norm_for(increment);
        jim_phase phase = lcg(&seed);
        uint32_t distance = (int32_t)phase < 0 ? (uint32_t)-(int32_t)phase : phase;
        if (distance >= 2u * increment && jim_blep4_saw(phase, increment, norm) != (q31)(phase ^ 0x80000000u)) {
            CHECK(0);
            return;
        }
    }
}

/*
 * 64-bit reference with x = distance / increment in Q30:
 *     h = 1/2 - 2x/3 + x^3/3 - x^4/8   (x < 1),   (2 - x)^4 / 24   (1 <= x < 2)
 * in Q60, and the saw is naive + sign * 2h.
 */
static int64_t reference_saw4(jim_phase phase, uint32_t increment)
{
    int64_t d = (int32_t)phase;
    int64_t distance = d < 0 ? -d : d;
    int64_t naive = (int32_t)(phase ^ 0x80000000u);
    if (distance >= 2 * (int64_t)increment) {
        return naive;
    }
    int64_t x = (distance << 30) / increment; /* Q30, < 2^31 */
    int64_t h;
    if (x >= (1LL << 30)) {
        int64_t v = (1LL << 31) - x;
        int64_t v2 = (v * v) >> 30;
        h = v2 * v2 / 24;
    } else {
        int64_t x2 = (x * x) >> 30;
        h = (1LL << 59) - ((x << 31) / 3) + ((x2 * x) / 3) - ((x2 * x2) >> 3);
    }
    int64_t correction = h >> 28; /* Q60 -> 2h in Q31 */
    return naive + (d >= 0 ? correction : -correction);
}

/*
 * Every pitch up to JIM_BLEP4_MAX_INCREMENT, within two samples of the step:
 * the fixed-point result matches the reference to within its Q15 resolution
 * of x (about 2^18 at most, from the reciprocal and the shifts).
 */
static void test_blep4_matches_reference(void)
{
    uint32_t seed = 4;
    int64_t worst = 0;
    for (int i = 0; i < 40000; i++) {
        uint32_t increment = (lcg(&seed) % (JIM_BLEP4_MAX_INCREMENT - (1u << 14))) + (1u << 14);
        jim_blep_norm norm = jim_blep_norm_for(increment);
        jim_phase phase = (lcg(&seed) % (4u * increment)) - 2u * increment;
        int64_t error = jim_blep4_saw(phase, increment, norm) - reference_saw4(phase, increment);
        /* The exact value can be 0 or -1 right at the step: compare modulo 2^32 like the saw's sum. */
        error = (int64_t)(int32_t)(uint32_t)error;
        error = error < 0 ? -error : error;
        worst = error > worst ? error : worst;
    }
    if (worst > (1 << 19)) {
        test_print("     worst error ");
        test_print_hex((uint32_t)worst);
        test_print("\n");
    }
    CHECK(worst <= (1 << 19));
}

/*
 * The step is spread over four samples. The largest jump between neighbours
 * is twice the integral of the cubic B-spline over one sample centred on its
 * peak, 2 * 0.599 = 1.198 full-scale units (2-point: 1.5, naive: 2).
 */
static void test_blep4_step_is_smoothed(void)
{
    for (uint8_t note = 24; note <= 120; note += 12) {
        uint32_t increment = jim_note_to_increment(note);
        jim_blep_norm norm = jim_blep_norm_for(increment);
        jim_phase phase = 0x80000000u + 12345u;
        int64_t worst_jump = 0;
        q31 previous = jim_blep4_saw(phase, increment, norm);
        for (uint32_t n = 0; n < 3u * (0xFFFFFFFFu / increment); n++) {
            phase += increment;
            q31 out = jim_blep4_saw(phase, increment, norm);
            int64_t jump = (int64_t)previous - out;
            worst_jump = jump > worst_jump ? jump : worst_jump;
            previous = out;
        }
        CHECK(worst_jump <= 0x9A000000LL + 2 * (int64_t)increment + (1 << 19));
        /* Still a step, not smeared away (the ramp rises by the increment each sample meanwhile). */
        CHECK(worst_jump > 0x80000000LL - 2 * (int64_t)increment);
    }
}

/* The norm's shift by halving equals its first definition (a loop): every 15-bit mantissa, then every octave of
 * increments at its edges and at pseudo-random points, and below the clamp. */
static jim_blep_norm reference_norm(uint32_t increment)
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

static void test_norm_exact(void)
{
    for (uint32_t x = 1u << 14; x < 1u << 15; x++) {
        if (jim_blep_norm_for(x).recip != reference_norm(x).recip) {
            CHECK_EQ_I(jim_blep_norm_for(x).recip, reference_norm(x).recip);
            return;
        }
    }
    uint32_t seed = 7;
    for (uint32_t shift = 0; shift <= 17; shift++) {
        const uint32_t low = (1u << 14) << shift;
        for (int i = 0; i < 2000; i++) {
            uint32_t increment = i == 0 ? low : i == 1 ? low + (low - 1u) : low | (lcg(&seed) & (low - 1u));
            jim_blep_norm got = jim_blep_norm_for(increment), want = reference_norm(increment);
            CHECK_EQ_I(got.shift, want.shift);
            CHECK_EQ_I(got.recip, want.recip);
        }
    }
    const uint32_t edges[] = { 0u, 1u, (1u << 14) - 1u, 0xFFFFFFFFu, 0x80000000u };
    for (unsigned i = 0; i < sizeof edges / sizeof edges[0]; i++) {
        CHECK_EQ_I(jim_blep_norm_for(edges[i]).shift, reference_norm(edges[i]).shift);
        CHECK_EQ_I(jim_blep_norm_for(edges[i]).recip, reference_norm(edges[i]).recip);
    }
}

int main(void)
{
    test_print("test_osc_blep\n");
    RUN(test_norm_exact);
    RUN(test_naive_away_from_step);
    RUN(test_step_is_smoothed);
    RUN(test_matches_reference);
    RUN(test_blep4_naive_away_from_step);
    RUN(test_blep4_matches_reference);
    RUN(test_blep4_step_is_smoothed);
    return test_summary();
}
