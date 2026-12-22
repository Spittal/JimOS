/* jim/dsp/smooth.h and jim/dsp/level.h: glides land, never pass their target and take the time they say; the DC blocker
 * takes out an offset and leaves the rest; a level followed settles on what it follows. */
#include "jim/dsp/level.h"
#include "jim/dsp/smooth.h"
#include "support/test.h"

static void check_glide(int32_t from, int32_t to, int shift, int32_t most)
{
    int32_t v = from;
    int calls = 0;
    while (v != to && calls < 1 << 22) {
        const int32_t next = most ? jim_glide_within(v, to, shift, most) : jim_glide(v, to, shift);
        CHECK(to > v ? next > v && next <= to : next < v && next >= to);
        if (most) {
            const int32_t step = next > v ? next - v : v - next;
            CHECK(step <= most || next == to);
        }
        v = next;
        calls++;
    }
    CHECK_EQ_I(v, to);
}

static void test_glides(void)
{
    static const int32_t at[] = { 0, 1, 100, 1 << 20, Q31_MAX };
    for (unsigned a = 0; a < 5; a++) {
        for (unsigned b = 0; b < 5; b++) {
            check_glide(at[a], at[b], 3, 0);
            check_glide(at[a], at[b], 8, 0);
            if (at[a] < Q31_MAX && at[b] < Q31_MAX) {
                check_glide(at[a], at[b], 6, 2048);
            }
        }
    }
    int32_t v = 0; /* 2^shift calls: 1 - 1/e of the way */
    for (int i = 0; i < 256; i++) {
        v = jim_glide(v, 1 << 30, 8);
    }
    CHECK(v > 677000000 && v < 681000000); /* 0.6328 of it */
}

static void test_ramp(void)
{
    CHECK_EQ_I(jim_ramp(0, 100, 30), 30);
    CHECK_EQ_I(jim_ramp(90, 100, 30), 100);
    CHECK_EQ_I(jim_ramp(0, -100, 30), -30);
    CHECK_EQ_I(jim_ramp(-90, -100, 30), -100);
    CHECK_EQ_I(jim_ramp(7, 7, 30), 7);
}

static void test_lowpass(void)
{
    q31 y = 0;
    for (int i = 0; i < 1000; i++) {
        y = jim_lowpass(y, 1 << 30, 1 << 25);
    }
    CHECK((1 << 30) - y < 1 << 10); /* (1 - 1/64)^1000 left, and the rounding */
    y = jim_lowpass(Q31_MIN, Q31_MAX, Q31_MAX); /* the difference saturates: no wrap */
    CHECK(y <= 0 && y > -16);
}

static void test_dc(void)
{
    jim_dc whole = { 0 }, step = { 0 };
    q31 buffer[64];
    int32_t mean = 0;
    for (uint32_t block = 0; block < 400; block++) {
        for (uint32_t n = 0; n < 64; n++) { /* a square of 689 Hz on an offset of a quarter */
            buffer[n] = (n & 32u ? 1 << 28 : -(1 << 28)) + (1 << 29);
        }
        q31 one[64];
        for (uint32_t n = 0; n < 64; n++) {
            one[n] = jim_dc_step(&step, buffer[n], 9);
        }
        jim_dc_block(&whole, buffer, 64, 9);
        mean = 0;
        for (uint32_t n = 0; n < 64; n++) {
            CHECK(buffer[n] == one[n]);
            mean += buffer[n] >> 6;
        }
    }
    CHECK(mean < 1 << 12 && mean > -(1 << 12));      /* the offset gone: -114 dB */
    CHECK(buffer[63] > (1 << 28) - (1 << 25) && buffer[63] < 1 << 28); /* the square there, drooping a little */
}

static void test_level(void)
{
    q31 left[32], right[32];
    for (int n = 0; n < 32; n++) {
        left[n] = right[n] = n & 1 ? 1 << 26 : -(1 << 26); /* -30 dB */
    }
    CHECK(jim_level_mean(left, right, 32) == 1023 || jim_level_mean(left, right, 32) == 1024);
    int32_t heard = 0, at_tau = 0;
    for (int i = 0; i < 4000; i++) {
        jim_level_follow(&heard, 1024, 32);
        at_tau = i == 292 ? heard : at_tau; /* 65536 / 7 frames */
    }
    CHECK(heard > 1022 * 256 && heard <= 1024 * 256);
    CHECK(at_tau > 1024 * 256 / 100 * 62 && at_tau < 1024 * 256 / 100 * 65);
    CHECK_EQ_I(jim_level_loudness(0), 0);
    CHECK_EQ_I(jim_level_loudness(65 * 256), 0);
    CHECK(jim_level_loudness(1024 * 256) > 200 && jim_level_loudness(1024 * 256) < 206); /* four of the five octaves */
    CHECK_EQ_I(jim_level_loudness(Q15_MAX * 256), 256);
    for (int k = 1; k <= 4; k++) {
        CHECK_EQ_I(jim_level_swell(0, k), 0);
        CHECK(jim_level_swell(256, k) >= 254 && jim_level_swell(256, k) <= 260);
        CHECK(jim_level_swell(128, k) < 128);
    }
}

int main(void)
{
    test_print("test_smooth\n");
    RUN(test_glides);
    RUN(test_ramp);
    RUN(test_lowpass);
    RUN(test_dc);
    RUN(test_level);
    return test_summary();
}
