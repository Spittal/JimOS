/* The oscillators against the ideal: each harmonic's level, and what is there that isn't a harmonic (aliasing, noise),
 * by a transform exactly as long as a whole number of cycles. And the same bits on both targets, however split. */
#include "jim/dsp/osc.h"
#include "jim/dsp/pitch.h"
#include "support/test.h"

enum { SAW, SQUARE, PULSE, TRIANGLE, SINE, WAVES };
#define PULSE_WIDTH 0x30000000u /* 3/16 of a cycle */

static void add(int wave, q31 *out, const jim_osc *o, q15 level, uint32_t frames)
{
    switch (wave) {
    case TRIANGLE: jim_triangle_add(out, o, level, frames); break;
    case SINE: jim_sine_add(out, o, level, frames); break;
    default:
        jim_saw_add(out, o, 0, level, frames);
        if (wave != SAW) {
            jim_saw_add(out, o, wave == SQUARE ? 0x80000000u : PULSE_WIDTH, (q15)-level, frames);
        }
    }
}

/* Every wave at eight pitches, in calls of `split` frames: one hash. */
static uint32_t render_hash(uint32_t split)
{
    static q31 out[512 + JIM_OSC_TAIL];
    uint32_t hash = TEST_HASH_START;
    for (int wave = 0; wave < WAVES; wave++) {
        for (int note = 24; note < 136; note += 14) {
            for (unsigned i = 0; i < 512 + JIM_OSC_TAIL; i++) {
                out[i] = 0;
            }
            jim_osc o = { .phase = 0x12345678u * (uint32_t)note };
            jim_osc_tune(&o, jim_pitch_increment(note * JIM_PITCH_SEMITONE));
            for (uint32_t done = 0; done < 512;) {
                const uint32_t n = 512 - done < split ? 512 - done : split;
                add(wave, out + done, &o, 30001, n);
                jim_osc_advance(&o, n);
                done += n;
            }
            hash = test_hash_stereo(hash, out, out, 512 + JIM_OSC_TAIL);
        }
    }
    return hash;
}

#define GOLDEN 0xef216c99u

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
#include <complex.h>
#include <math.h>
#include <stdio.h>

#define N 65536

static void transform(double complex *a)
{
    for (int i = 1, j = 0; i < N; i++) {
        int bit = N >> 1;
        for (; j & bit; bit >>= 1) {
            j ^= bit;
        }
        j ^= bit;
        if (i < j) {
            const double complex t = a[i];
            a[i] = a[j];
            a[j] = t;
        }
    }
    for (int l = 2; l <= N; l <<= 1) {
        for (int k = 0; k < l / 2; k++) {
            const double complex w = cexp(-2 * M_PI * I * k / l);
            for (int i = k; i < N; i += l) {
                const double complex u = a[i], v = a[i + l / 2] * w;
                a[i] = u + v;
                a[i + l / 2] = u - v;
            }
        }
    }
}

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

/* What isn't a harmonic, below 20 kHz, against what is, in dB; `*off`: the most a harmonic to 16 kHz is off its level. */
static double junk(int wave, int cycles, double *off)
{
    static q31 out[2 * N + JIM_OSC_TAIL];
    static double complex a[N];
    for (int i = 0; i < 2 * N + JIM_OSC_TAIL; i++) {
        out[i] = 0;
    }
    jim_osc o = { .phase = 0x12345678u };
    jim_osc_tune(&o, (uint32_t)cycles << 16);
    add(wave, out, &o, Q15_MAX, 2 * N);
    for (int i = 0; i < N; i++) {
        a[i] = out[N / 2 + i] / 536870912.0;
    }
    transform(a);
    double good = 0, bad = 0;
    *off = 0;
    for (int i = 1; i < 20000.0 / 44100 * N; i++) {
        const double level = 2 * cabs(a[i]) / N, want = i % cycles ? 0 : ideal(wave, i / cycles);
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
            const double db = junk(wave, cycles[i], &off);
            printf(" %6.1f (%.2f)", db, off);
            CHECK(db < -80);
            CHECK(off < 0.05);
        }
        printf("  dB\n");
    }
}
#endif

int main(void)
{
    test_print("test_osc\n");
    RUN(test_same_bits);
#ifdef JIM_TEST_HOST
    RUN(test_pure);
#endif
    return test_summary();
}
