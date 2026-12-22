/* The ladder against the ideal, 1 / ((1 + jw)^4 + k), w bent as the trapezoid bends it: every cutoff and every k short of
 * singing; the fixed point against doubles; and singing, bounded and at its cutoff. */
#include "jim/dsp/ladder.h"
#include "support/spectrum.h"
#include "support/test.h"

#include <stdio.h>

static double complex a[N];

/* The step in doubles, the coefficients as they are; the clip its curve, or for a quiet sound its slope. */
static double step(double *s, const jim_ladder_coefs *c, double x, int clips)
{
    const double g = c->g / 2147483648.0;
    double y = 0;
    for (int i = 0; i < 4; i++) {
        y = y * g + s[i];
    }
    double u = 8 * (x * c->in / 2147483648.0 - y * c->back / 2147483648.0);
    u = u > 1 && clips ? 1 : u < -1 && clips ? -1 : u;
    y = (1.5 * u - (clips ? 0.5 * u * u * u : 0)) / 2;
    for (int i = 0; i < 4; i++) {
        const double d = (y - s[i]) * g;
        y = s[i] + d;
        s[i] = y + d;
    }
    return y;
}

static void test_design(void)
{
    static const int notes[] = { 28, 44, 64, 84, 104, 124 };
    static const double ks[] = { 0, 1, 2.5, 3.5, 3.9 };
    for (unsigned n = 0; n < sizeof notes / sizeof notes[0]; n++) {
        const double hz = 440 * pow(2, (notes[n] - 69) / 12.0), g = tan(M_PI * hz / 44100);
        printf("    %5.0f Hz:", hz);
        for (unsigned j = 0; j < sizeof ks / sizeof ks[0]; j++) {
            const jim_ladder_coefs c = jim_ladder_design(notes[n] * 256, (q31)(ks[j] * 268435456.0));
            double f[4] = { 0 };
            for (int i = 0; i < 4 * N; i++) { /* an impulse every N: the last time round, settled */
                a[i % N] = 2 * step(f, &c, i % N ? 0 : 1, 0);
            }
            transform(a);
            double worst = 0;
            for (int i = 2; i < N / 2; i++) {
                const double w = tan(M_PI * i / N) / g;
                const double complex p = 1 + I * w;
                const double ideal = cabs(1 / (p * p * p * p + ks[j]));
                const double d = ideal > 1e-3 ? 20 * log10(cabs(a[i]) / ideal) : 0;
                worst = fabs(d) > fabs(worst) ? d : worst;
            }
            printf("  k %.1f %+.3f", ks[j], worst);
            CHECK(fabs(worst) < 0.05);
        }
        printf(" dB off at most\n");
    }
}

/* The fixed point against the same in doubles, a loud sine well into the clip. */
static void test_step(void)
{
    for (int note = 40; note <= 120; note += 20) {
        const jim_ladder_coefs c = jim_ladder_design(note * 256, 805306368); /* k 3 */
        jim_ladder f = { { 0 } };
        double d[4] = { 0 }, wrong = 0, all = 0;
        for (int i = 0; i < N; i++) {
            const double x = 0.9 * sin(2 * M_PI * 220 * i / 44100.0);
            const double want = step(d, &c, x, 1), got = jim_ladder_step(&f, &c, (q31)(x * 2147483648.0)) / 2147483648.0;
            wrong += (got - want) * (got - want);
            all += want * want;
        }
        const double db = 10 * log10(wrong / all);
        printf("    cutoff at note %3d: %.0f dB apart\n", note, db);
        CHECK(db < -80);
    }
}

static void test_sings(void)
{
    static const int notes[] = { 45, 69, 93, 117 };
    for (unsigned n = 0; n < 4; n++) {
        const jim_ladder_coefs c = jim_ladder_design(notes[n] * 256, JIM_LADDER_K_MAX);
        jim_ladder f = { { 0 } };
        for (int i = 0; i < 4 * N; i++) {
            a[i % N] = jim_ladder_step(&f, &c, i ? 0 : 0x40000000) / 1073741824.0 * (1 - cos(2 * M_PI * i / N));
        }
        double peak = 0;
        for (int i = 0; i < N; i++) {
            peak = cabs(a[i]) > peak ? cabs(a[i]) : peak;
        }
        transform(a);
        int top = 1;
        for (int i = 1; i < N / 2; i++) {
            top = cabs(a[i]) > cabs(a[top]) ? i : top;
        }
        const double l = log(cabs(a[top - 1])), m = log(cabs(a[top])), r = log(cabs(a[top + 1]));
        const double hz = 440 * pow(2, (notes[n] - 69) / 12.0);
        const double cents = 1200 * log2((top + (l - r) / (2 * (l - 2 * m + r))) * 44100 / N / hz);
        printf("    sings at %5.0f Hz %+.1f cents, peak %.2f\n", hz, cents, peak / 2);
        CHECK(fabs(cents) < 10 && peak / 2 > 0.05 && peak / 2 < 1);
    }
}

int main(void)
{
    test_print("test_ladder\n");
    RUN(test_design);
    RUN(test_step);
    RUN(test_sings);
    return test_summary();
}
