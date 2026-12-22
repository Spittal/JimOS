/* jim/dsp/noise.h: evenly spread, no offset, white and pink as flat as they say, smooth random without a jump. */
#include "jim/dsp/noise.h"
#include "support/test.h"

#define GOLDEN 0x9994592au

/* n numbers in 16 equal ranges: each holds its share, within 10 %. */
static void check_even(const uint32_t *counts, uint32_t n)
{
    for (int i = 0; i < 16; i++) {
        CHECK(counts[i] > n / 16u - n / 160u && counts[i] < n / 16u + n / 160u);
    }
}

static void test_even(void)
{
    uint32_t random[16] = { 0 }, hashed[16] = { 0 }, pairs[16] = { 0 };
    uint32_t seed = 1;
    for (uint32_t n = 1; n <= 32768u; n++) {
        random[jim_random(&seed) >> 28]++;
        const uint32_t h = jim_hash(n);
        hashed[h >> 28]++;
        pairs[(h >> 30 << 2) | jim_hash(n + 1u) >> 30]++; /* one number says nothing of the next */
    }
    check_even(random, 32768u);
    check_even(hashed, 32768u);
    check_even(pairs, 32768u);
}

static void test_smooth_random(void)
{
    q15 last = jim_random_smooth(0, 0);
    int32_t most = 0;
    for (uint32_t n = 0; n < 200u; n++) {
        CHECK_EQ_I(jim_random_smooth(n, 0), (int32_t)jim_hash(n) >> 16);
        for (uint32_t at = 0; at < 65536u; at += 256u) {
            const q15 v = jim_random_smooth(n, at);
            const int32_t step = v > last ? v - last : last - v;
            most = step > most ? step : most;
            last = v;
        }
    }
    CHECK(most < 65536 * 3 / 2 / 256 + 8); /* the ease's steepest, from one end to the other */
}

static void test_same_bits(void)
{
    jim_pink pink = { .seed = 5 };
    uint32_t hash = TEST_HASH_START;
    for (uint32_t n = 0; n < 4096u; n++) {
        const q31 a = jim_pink_step(&pink), b = jim_random_smooth(n >> 6, (n & 63u) << 10);
        hash = test_hash_stereo(hash, &a, &b, 1);
    }
    if (hash != GOLDEN) {
        test_print_hex(hash);
        test_print("\n");
    }
    CHECK(hash == GOLDEN);
}

#ifdef JIM_TEST_HOST
#include <stdio.h>

#include "support/spectrum.h"

/* The power in each octave from 20 Hz, dB, over many blocks. */
static void octaves(int is_pink, double *db)
{
    static double complex a[N];
    double power[10] = { 0 };
    uint32_t seed = 3;
    jim_pink pink = { .seed = 9 };
    for (int block = 0; block < 40; block++) {
        for (int i = 0; i < N; i++) {
            a[i] = (is_pink ? jim_pink_step(&pink) : (q31)jim_random(&seed)) / 2147483648.0;
        }
        transform(a);
        for (int o = 0; o < 9; o++) {
            for (int k = (int)(20.0 * (1 << o) * N / 44100); k < (int)(40.0 * (1 << o) * N / 44100); k++) {
                power[o] += creal(a[k] * conj(a[k])) / N / N * 2 / 40;
            }
        }
    }
    for (int o = 0; o < 9; o++) {
        db[o] = 10 * log10(power[o]);
        printf(" %.1f", db[o]);
    }
    printf("  dB\n");
}

static void test_colours(void)
{
    double db[9];
    printf("    white, each octave from 20 Hz:");
    octaves(0, db);
    for (int o = 4; o < 9; o++) {
        CHECK(fabs(db[o] - db[8] - 10 * log10(2) * (o - 8)) < 0.3);
    }
    printf("    pink:");
    octaves(1, db);
    for (int o = 0; o < 9; o++) {
        CHECK(fabs(db[o] - db[8]) < 0.6); /* the low octaves have few cycles in them: a wider mark */
    }
}
#endif

int main(void)
{
    test_print("test_noise\n");
    RUN(test_even);
    RUN(test_smooth_random);
    RUN(test_same_bits);
#ifdef JIM_TEST_HOST
    RUN(test_colours);
#endif
    return test_summary();
}
