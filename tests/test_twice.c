/* Twice the rate: flat where it is heard, the dry in step with the wet, and a clipped sine's aliases against the same
 * clipper at the plain rate. */
#include "jim/dsp/twice.h"
#include "support/spectrum.h"
#include "support/test.h"

#include <stdio.h>

#define BLOCK 32

static double complex a[N];
static q31 x[2 * N], wet[2 * N], dry[2 * N];

static void sine(int cycles, double level)
{
    for (int i = 0; i < 2 * N; i++) {
        x[i] = (q31)(level * 2147483647.0 * sin(2 * M_PI * cycles * (double)(i % N) / N));
    }
}

static q31 clip(q31 v, int gain)
{
    while (gain > 1) {
        v = q31_add_sat(v, v);
        gain /= 2;
    }
    return q31_soft_clip(v);
}

/* x through the block, clipped at `gain` between (0: not); at the plain rate if `plain`. */
static void through(int gain, int plain)
{
    static jim_twice t;
    t = (jim_twice){ 0 };
    q31 two[2 * BLOCK];
    for (int at = 0; at < 2 * N; at += BLOCK) {
        if (plain) {
            for (int i = 0; i < BLOCK; i++) {
                wet[at + i] = clip(x[at + i], gain) >> 1;
            }
            continue;
        }
        jim_twice_up(&t, x + at, two, BLOCK);
        jim_twice_dry(&t, two, dry + at, BLOCK);
        for (int i = 0; gain && i < 2 * BLOCK; i++) {
            two[i] = clip(two[i], 4 * gain) >> 2;
        }
        jim_twice_down(&t, two, wet + at, BLOCK);
    }
}

static void spectrum(const q31 *y)
{
    for (int i = 0; i < N; i++) {
        a[i] = y[N + i] / 1073741824.0; /* the second turn: settled */
    }
    transform(a);
}

/* Up and down with nothing between: every pitch at its level, nothing else, and the dry the same to the last bits. */
static void test_flat(void)
{
    static const int cycles[] = { 30, 653, 5231, 14859, 22291, 29723 }; /* 20 Hz to 20 kHz */
    for (unsigned k = 0; k < sizeof cycles / sizeof cycles[0]; k++) {
        sine(cycles[k], 0.5);
        through(0, 0);
        spectrum(wet);
        const double level = 20 * log10(2 * cabs(a[cycles[k]]) / N / 0.5);
        double rest = 0;
        for (int i = 1; i < N / 2; i++) {
            rest += i == cycles[k] ? 0 : 4 * creal(a[i] * conj(a[i])) / N / N;
        }
        int32_t apart = 0;
        for (int i = 0; i < 2 * N; i++) {
            const int32_t d = wet[i] - dry[i];
            apart = d > apart ? d : -d > apart ? -d : apart;
        }
        printf("    %5.0f Hz: %+.4f dB, the rest %.0f dB, dry and wet %d apart\n", cycles[k] * 44100.0 / N, level,
               10 * log10(rest + 1e-30), (int)apart);
        CHECK(fabs(level) < 0.03);
        CHECK(10 * log10(rest + 1e-30) < -140);
        CHECK(apart < 64);
    }
}

/* What isn't a harmonic under 16 kHz, in dB against what is. */
static double junk(int cycles)
{
    double in = 0, out = 0;
    spectrum(wet);
    for (int i = 1; i < 23777; i++) {
        *(i % cycles ? &out : &in) += creal(a[i] * conj(a[i]));
    }
    return 10 * log10(out / in);
}

static void test_clip(void)
{
    static const struct { int cycles, gain; double most; } t[] = {
        { 653, 4, -88 }, { 2617, 4, -60 }, { 5231, 4, -42 }, { 2617, 16, -33 },
    };
    for (unsigned k = 0; k < sizeof t / sizeof t[0]; k++) {
        sine(t[k].cycles, 0.9);
        through(t[k].gain, 1);
        const double plain = junk(t[k].cycles);
        through(t[k].gain, 0);
        const double twice = junk(t[k].cycles);
        printf("    %4.0f Hz, x%-2d: %.0f dB at the plain rate, %.0f at twice\n", t[k].cycles * 44100.0 / N, t[k].gain,
               plain, twice);
        CHECK(twice < t[k].most);
        CHECK(twice < plain - 10);
    }
}

int main(void)
{
    test_print("test_twice\n");
    RUN(test_flat);
    RUN(test_clip);
    return test_summary();
}
