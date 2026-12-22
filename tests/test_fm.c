/* FM's operator against the ideal: a carrier's sidebands are at c + k m, each the Bessel function J_k of the index; and
 * fed back, harmonics and nothing else. The same bits on both targets come with bricks' own goldens. */
#include "jim/dsp/fm.h"
#include "support/spectrum.h"
#include "support/test.h"

#include <stdio.h>

static double complex a[N];

/* What a stack of two makes, in dB against the whole: the most it is off the ideal at any frequency, all summed. */
static double off(int carrier, int modulator, double index)
{
    static int32_t x[N];
    jim_op m = { .increment = (uint32_t)modulator << 16, .level = (q31)(index / (4 * M_PI) * 2147483648.0) };
    jim_op c = { .increment = (uint32_t)carrier << 16, .level = Q31_MAX };
    jim_op_render(&m, 0, x, 0, 0, N);
    jim_op_render(&c, x, x, 0, 0, N);
    static double want[N / 2];
    for (int i = 0; i < N / 2; i++) {
        want[i] = 0;
        a[i] = x[i] / 1073741824.0;
        a[N / 2 + i] = x[N / 2 + i] / 1073741824.0;
    }
    transform(a);
    /* sin(ct + I sin(mt)) = sum J_k(I) sin((c + k m) t); a frequency below 0 is the one above with its sign turned */
    for (int k = -60; k <= 60; k++) {
        const int at = carrier + k * modulator;
        if (at > -N / 2 && at < N / 2 && at) {
            want[at < 0 ? -at : at] += (at < 0 ? -1 : 1) * jn(k, index);
        }
    }
    double wrong = 0, all = 0;
    for (int i = 1; i < N / 2; i++) {
        const double got = -2 * cimag(a[i]) / N, d = got - want[i];
        wrong += d * d + 4 * creal(a[i]) * creal(a[i]) / N / N;
        all += want[i] * want[i];
    }
    return 10 * log10(wrong / all);
}

static void test_sidebands(void)
{
    static const struct { int carrier, modulator; } ratios[] = { { 327, 327 }, { 653, 1306 }, { 653, 1933 }, { 1307, 401 } };
    static const double indexes[] = { 0.1, 1, 4, 10 };
    for (unsigned r = 0; r < 4; r++) {
        printf("    carrier %4.0f Hz, modulator %4.0f:", ratios[r].carrier * 44100.0 / N, ratios[r].modulator * 44100.0 / N);
        for (unsigned i = 0; i < 4; i++) {
            const double db = off(ratios[r].carrier, ratios[r].modulator, indexes[i]);
            printf("  index %g %.1f dB", indexes[i], db);
            CHECK(db < -60);
        }
        printf("\n");
    }
}

/* Fed back, up to about 0.35: its harmonics grow with the feedback and nothing else comes. Past it the loop hunts: hiss. */
static void test_feedback(void)
{
    static int32_t x[2 * N];
    double before = -200;
    for (int k = 0; k <= 5; k++) {
        jim_op o = { .increment = 653u << 16, .level = Q31_MAX };
        jim_op_feedback(&o, (q15)(k * 2200), x, 0, 0, 2 * N);
        for (int i = 0; i < N; i++) {
            a[i] = x[N + i] / 1073741824.0;
        }
        transform(a);
        double harmonics = 0, junk = 0;
        for (int i = 1; i < N / 2; i++) {
            const double level = 2 * cabs(a[i]) / N;
            if (i % 653) {
                junk += level * level;
            } else if (i > 653) {
                harmonics += level * level;
            }
        }
        printf("    feedback %.2f: harmonics %.1f dB, the rest %.1f dB\n", k * 2200 / 32768.0, 10 * log10(harmonics),
               10 * log10(junk));
        CHECK(harmonics > before);
        CHECK(10 * log10(junk) < -80);
        before = harmonics;
    }
}

int main(void)
{
    test_print("test_fm\n");
    RUN(test_sidebands);
    RUN(test_feedback);
    return test_summary();
}
