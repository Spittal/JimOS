/* The oscillators against the ideal: each harmonic's level, and what is there that isn't a harmonic (aliasing, noise),
 * by a transform exactly as long as a whole number of cycles. And the same bits on both targets, however split. */
#include "jim/dsp/osc.h"
#include "jim/dsp/pitch.h"
#include "support/test.h"

enum { SAW, SQUARE, PULSE, TRIANGLE, SINE, WAVES, SYNC_SAW = WAVES, SYNC_PULSE, SYNC_TRIANGLE, SYNC_PEAK, ALL };
#define PULSE_WIDTH 0x30000000u /* 3/16 of a cycle */

/* `o`'s wave, and its phase moved on; `master`: the synced waves'. */
static void add(int wave, q31 *out, jim_osc *o, jim_osc *master, q15 level, uint32_t frames)
{
    switch (wave) {
    case SYNC_SAW: o->phase = jim_saw_sync_add(out, o, master, 0, level, frames); break;
    case SYNC_PULSE:
        jim_saw_sync_add(out, o, master, 0, level, frames);
        o->phase = jim_saw_sync_add(out, o, master, PULSE_WIDTH, (q15)-level, frames);
        break;
    case SYNC_TRIANGLE: o->phase = jim_triangle_sync_add(out, o, master, 0, level, frames); break;
    case SYNC_PEAK: o->phase = jim_triangle_sync_add(out, o, master, 0x40000000u, level, frames); break;
    case TRIANGLE: jim_triangle_add(out, o, 0, level, frames); break;
    case SINE: jim_sine_add(out, o, level, frames); break;
    default:
        jim_saw_add(out, o, 0, level, frames);
        if (wave != SAW) {
            jim_saw_add(out, o, wave == SQUARE ? 0x80000000u : PULSE_WIDTH, (q15)-level, frames);
        }
    }
    if (wave < WAVES) {
        jim_osc_advance(o, frames);
    }
    jim_osc_advance(master, frames);
}

/* Every wave at eight pitches, in calls of `split` frames: one hash. */
static uint32_t render_hash(uint32_t split)
{
    static q31 out[512 + JIM_OSC_TAIL];
    uint32_t hash = TEST_HASH_START;
    for (int wave = 0; wave < ALL; wave++) {
        for (int note = 24; note < 136; note += 14) {
            for (unsigned i = 0; i < 512 + JIM_OSC_TAIL; i++) {
                out[i] = 0;
            }
            jim_osc o = { .phase = 0x12345678u * (uint32_t)note };
            jim_osc_tune(&o, jim_pitch_increment(note * JIM_PITCH_SEMITONE));
            jim_osc master = { .phase = 0xC0000000u };
            jim_osc_tune(&master, o.increment / 11 * 3);
            for (uint32_t done = 0; done < 512;) {
                const uint32_t n = 512 - done < split ? 512 - done : split;
                add(wave, out + done, &o, &master, 30001, n);
                done += n;
            }
            hash = test_hash_stereo(hash, out, out, 512 + JIM_OSC_TAIL);
        }
    }
    return hash;
}

#define GOLDEN 0x6b05dd09u

static void test_same_bits(void)
{
    const uint32_t hash = render_hash(32);
    if (hash != GOLDEN) {
        test_print("     hash ");
        test_print_hex(hash);
        test_print("\n");
    }
    CHECK(hash == GOLDEN);
    CHECK(render_hash(7) == hash);
    CHECK(render_hash(512) == hash);
}

#ifdef JIM_TEST_HOST
#include "support/spectrum.h"

#include <stdio.h>

/* Harmonic h's level in the ideal wave, +-1. */
static double ideal(int wave, int h)
{
    switch (wave) {
    case SAW: return 2 / (M_PI * h);
    case SQUARE: return h & 1 ? 4 / (M_PI * h) : 0;
    case PULSE: return 4 / (M_PI * h) * fabs(sin(M_PI * h * 3 / 16));
    case TRIANGLE: return h & 1 ? 8 / (M_PI * M_PI * h * h) : 0;
    default: return h == 1;
    }
}

/* A synced wave's: over one cycle of the master, `ratio` of the slave's, the sum of the integrals of its straight pieces. */
static double ideal_sync(int wave, double ratio, int h)
{
    static const struct { int wave; double at, sign; } parts[] = {
        { SYNC_SAW, 0, 1 }, { SYNC_PULSE, 0, 1 }, { SYNC_PULSE, 3.0 / 16, -1 }, { SYNC_TRIANGLE, 0, 1 }, { SYNC_PEAK, 0.25, 1 },
    };
    const double complex w = -2 * M_PI * I * h;
    double complex sum = 0;
    for (unsigned k = 0; k < sizeof parts / sizeof parts[0]; k++) {
        if (parts[k].wave != wave) {
            continue;
        }
        const int triangle = wave >= SYNC_TRIANGLE;
        for (double t = 0; t < 1 - 1e-12;) {
            /* the piece from t: to the next step or corner, or the restart */
            const double p = parts[k].at + t * ratio + 1e-9, half = triangle ? 0.5 : 1;
            const double q = triangle ? p + 0.25 : p, n = floor(q / half);
            double end = (((n + 1) * half - (q - p)) - parts[k].at) / ratio;
            end = end > 1 ? 1 : end;
            const double x = (q - 1e-9) - floor(q);
            const double value = !triangle ? 2 * x - 1 : x < 0.5 ? 4 * x - 1 : 3 - 4 * x;
            const double slope = (!triangle ? 2 : x < 0.5 ? 4 : -4) * ratio, last = value + slope * (end - t);
            sum += parts[k].sign * ((last * cexp(w * end) - value * cexp(w * t)) / w
                                    - slope * (cexp(w * end) - cexp(w * t)) / (w * w));
            t = end;
        }
    }
    return 2 * cabs(sum);
}

/* What isn't a harmonic, below 20 kHz, against what is, in dB; `*off`: the most a harmonic to 16 kHz is off its level. */
static double junk(int wave, int cycles, double ratio, double *off)
{
    static q31 out[2 * N + JIM_OSC_TAIL];
    static double complex a[N];
    for (int i = 0; i < 2 * N + JIM_OSC_TAIL; i++) {
        out[i] = 0;
    }
    jim_osc o = { .phase = 0x12345678u };
    jim_osc_tune(&o, (uint32_t)(ratio * cycles * 65536));
    jim_osc master = { .phase = 0x12345678u };
    jim_osc_tune(&master, (uint32_t)cycles << 16);
    add(wave, out, &o, &master, Q15_MAX, 2 * N);
    for (int i = 0; i < N; i++) {
        a[i] = out[N / 2 + i] / 536870912.0;
    }
    transform(a);
    double good = 0, bad = 0;
    *off = 0;
    for (int i = 1; i < 20000.0 / 44100 * N; i++) {
        const double level = 2 * cabs(a[i]) / N, want = i % cycles ? 0 : wave < WAVES ? ideal(wave, i / cycles)
                                                                                     : ideal_sync(wave, ratio, i / cycles);
        if (want > 1e-9) {
            const double error = fabs(20 * log10(level / want));
            good += level * level;
            if (i < 16000.0 / 44100 * N && want > 1e-3 && error > *off) { /* one that small is lost in 16 bits' noise */
                *off = error;
            }
        } else {
            bad += level * level;
        }
    }
    return 10 * log10(bad / good);
}

static void test_pure(void)
{
    static const char *const names[WAVES] = { "saw", "square", "pulse", "triangle", "sine" };
    static const int cycles[] = { 81, 163, 653, 1307, 2609, 5231, 7823 }; /* 55 Hz to 5.3 kHz */
    for (int wave = 0; wave < WAVES; wave++) {
        printf("    %-9s", names[wave]);
        for (unsigned i = 0; i < sizeof cycles / sizeof cycles[0]; i++) {
            double off;
            const double db = junk(wave, cycles[i], 1, &off);
            printf(" %6.1f (%.2f)", db, off);
            CHECK(db < -80);
            CHECK(off < 0.05);
        }
        printf("  dB\n");
    }
}

/* Synced: a master from 55 Hz to 1.8 kHz, the slave a little over 1, 3 and 7 times it. */
static void test_sync_pure(void)
{
    static const int cycles[] = { 81, 327, 1307, 2609 };
    static const double ratios[] = { 1.31, 3.47, 7.77 };
    for (int wave = SYNC_SAW; wave < ALL; wave++) {
        static const char *const names[] = { "saw", "pulse", "triangle", "from peak" };
        printf("    %-9s", names[wave - SYNC_SAW]);
        for (unsigned i = 0; i < 12; i++) {
            double off;
            const double db = junk(wave, cycles[i / 3], ratios[i % 3], &off);
            printf(" %5.1f (%.2f)", db, off);
            CHECK(db < -70);
            CHECK(off < 0.1);
        }
        printf("  dB\n");
    }
}
#endif

/* The reciprocal: every 15-bit mantissa, then every octave of increments at its edges and between, and below the clamp. */
static void check_tune(uint32_t increment)
{
    jim_osc o = { 0 };
    jim_osc_tune(&o, increment);
    increment = increment < 1u << 14 ? 1u << 14 : increment;
    CHECK((increment >> o.shift) >= 1u << 14 && (increment >> o.shift) < 1u << 15);
    CHECK_EQ_I(o.recip, (1u << 30) / (increment >> o.shift));
}

static void test_tune(void)
{
    for (uint32_t x = 1u << 14; x < 1u << 15; x++) {
        check_tune(x);
    }
    uint32_t seed = 7;
    for (uint32_t low = 1u << 14; low; low <<= 1) {
        check_tune(low);
        check_tune(low + (low - 1u));
        for (int i = 0; i < 500; i++) {
            seed = seed * 1664525u + 1013904223u;
            check_tune(low | (seed & (low - 1u)));
        }
    }
    check_tune(1);
    check_tune((1u << 14) - 1u);
}

int main(void)
{
    test_print("test_osc\n");
    RUN(test_tune);
    RUN(test_same_bits);
#ifdef JIM_TEST_HOST
    RUN(test_pure);
    RUN(test_sync_pure);
#endif
    return test_summary();
}
