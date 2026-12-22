/* A wavetable against the ideal: each harmonic at the level asked, whatever the note, and nothing between them. */
#include "jim/dsp/wave.h"
#include "support/spectrum.h"
#include "support/test.h"

#include <stdio.h>

static double complex a[N];
static int16_t wave[JIM_WAVE_LENGTH];
static int32_t work[JIM_WAVE_WORK];
static q15 saw[JIM_WAVE_HARMONICS];

static void build(void)
{
    for (int h = 1; h <= JIM_WAVE_HARMONICS; h++) {
        saw[h - 1] = (q15)(32767 / h);
    }
    jim_wave_build(wave, saw, work);
}

static void test_layout(void)
{
    build();
    for (unsigned l = 0, at = 0; l < JIM_WAVE_LIMITS; l++) {
        const int16_t *c = jim_wave_cycle(wave, l);
        CHECK(c == wave + at);
        CHECK(c[0] == c[1u << jim_wave_bits(l)] && c[0] < 2 && c[0] > -2);
        at += (1u << jim_wave_bits(l)) + 1u;
        CHECK(l < JIM_WAVE_LIMITS - 1u || at == JIM_WAVE_LENGTH);
    }
    CHECK(jim_wave_limit(0) == 0 && jim_wave_limit(0xFFFFFFFFu) == JIM_WAVE_LIMITS - 1u);
}

static void test_saw(void)
{
    static const struct { int cycles; double most; } t[] = { { 83, -55 }, { 163, -60 }, { 653, -55 }, { 2617, -50 }, { 6203, -45 } };
    build();
    const double one = 32768 * 0.9; /* the peak of the sum of sin(hx)/h over 256 harmonics is 1.8516 */
    for (unsigned k = 0; k < sizeof t / sizeof t[0]; k++) {
        const uint32_t increment = (uint32_t)t[k].cycles << 16;
        const unsigned limit = jim_wave_limit(increment);
        const int16_t *cycle = jim_wave_cycle(wave, limit);
        for (int i = 0; i < N; i++) {
            a[i] = jim_wave_at(cycle, jim_wave_bits(limit), increment * (uint32_t)i) / one * 1.8516;
        }
        transform(a);
        double own = 0, junk = 0, off = 0;
        for (int i = 1; i < 23777; i++) { /* to 16 kHz */
            const double level = 2 * cabs(a[i]) / N;
            if (i % t[k].cycles) {
                junk += level * level;
                continue;
            }
            own += level * level;
            const int h = i / t[k].cycles;
            const double d = 20 * log10(level * h);
            if (h <= JIM_WAVE_HARMONICS >> limit && i < 17833) { /* its own, to 12 kHz */
                off = fabs(d) > fabs(off) ? d : off;
            }
        }
        const double db = 10 * log10(junk / own);
        printf("    %4.0f Hz, %3d harmonics: %.0f dB between them, a level %+.2f dB off at most\n", t[k].cycles * 44100.0 / N,
               JIM_WAVE_HARMONICS >> limit, db, off);
        CHECK(db < t[k].most);
        CHECK(fabs(off) < 0.6);
    }
}

int main(void)
{
    test_print("test_wave\n");
    RUN(test_layout);
    RUN(test_saw);
    return test_summary();
}
