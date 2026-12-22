/* The filter against the ideal: its response from 33 Hz to 12.5 kHz of cutoff, at every resonance, beside the two-pole
 * low-pass it stands for (1 / (1 - w^2 + j k w), w bent as the trapezoid bends it); and a sine through it left clean. */
#include "jim/dsp/svf.h"
#include "support/spectrum.h"
#include "support/test.h"

#include <stdio.h>

static double complex a[N];

/* The most the response is off the ideal, in dB, down to 60 dB under the input. */
static double off(const jim_svf_coefs *c, double g, double k)
{
    jim_svf f = { 0, 0 };
    for (int i = 0; i < N; i++) {
        a[i] = jim_svf_lowpass(&f, c, i ? 0 : 0x40000000) / 1073741824.0;
    }
    transform(a);
    double worst = 0;
    for (int i = 2; i < N / 2; i++) {
        const double w = tan(M_PI * i / N) / g, ideal = 1 / hypot(1 - w * w, k * w);
        const double d = ideal > 1e-3 ? fabs(20 * log10(cabs(a[i]) / ideal)) : 0;
        worst = d > worst ? d : worst;
    }
    return worst;
}

/* What a quiet sine an octave under the cutoff has that isn't the sine, in dB of full scale. */
static double noise(const jim_svf_coefs *c, double hz)
{
    const int cycles = (int)(hz / 2 * N / 44100) | 1;
    jim_svf f = { 0, 0 };
    for (int i = 0; i < 3 * N; i++) {
        const q31 y = jim_svf_lowpass(&f, c, (q31)(0.02 * 2147483647.0 * sin(2 * M_PI * cycles * (double)(i % N) / N)));
        a[i % N] = y / 2147483648.0;
    }
    transform(a);
    double rest = 0;
    for (int i = 1; i < N / 2; i++) {
        rest += i == cycles ? 0 : 4 * creal(a[i] * conj(a[i])) / N / N;
    }
    return 10 * log10(rest + 1e-30);
}

static void test_response(void)
{
    static const int notes[] = { 24, 44, 64, 84, 104, 124, 127 };
    for (int r = 0; r <= Q15_MAX; r += Q15_MAX / 2) {
        const q31 damping = jim_svf_damping((q15)r);
        for (unsigned n = 0; n < sizeof notes / sizeof notes[0]; n++) {
            const double hz = 440 * pow(2, (notes[n] - 69) / 12.0);
            const jim_svf_coefs c = jim_svf_design(notes[n] * 256, damping);
            const double db = off(&c, tan(M_PI * hz / 44100), damping / 268435456.0), rest = noise(&c, hz);
            printf("    resonance %3d%%, %5.0f Hz: %.3f dB off, a sine's noise %.0f dB\n", r * 100 / Q15_MAX, hz, db, rest);
            CHECK(db < 0.05);
            CHECK(rest < -140);
        }
    }
}

int main(void)
{
    test_print("test_svf_ideal\n");
    RUN(test_response);
    return test_summary();
}
