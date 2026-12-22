/* A spectrum in doubles, for a host test that compares a signal with the ideal one: N samples, a whole number of cycles. */
#ifndef JIM_TEST_SPECTRUM_H
#define JIM_TEST_SPECTRUM_H

#include <complex.h>
#include <math.h>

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

#endif
