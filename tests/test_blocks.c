/* Three modules made from jim/dsp's blocks alone (tests/modules: pluck, chorus, fold), each held to what it is for: the
 * string in tune, the chorus bright, the folder's harmonics its own. And the same whatever the block size. */
#include "jim/dsp/ring.h"
#include "modules/modules.h"
#include "support/spectrum.h"
#include "support/test.h"

#include <stdio.h>
#include <string.h>

static _Alignas(16) char state[8192];
static int32_t bulk[16384];
static q31 in[3 * N], left[3 * N], right[3 * N];
static double complex a[N];

static void open_module(const jim_module *m)
{
    CHECK(m->state_size <= sizeof state && m->bulk_size <= sizeof bulk);
    memset(state, 0, sizeof state);
    memset(bulk, 0, sizeof bulk);
    const jim_module_config config = { .bulk = bulk };
    m->init(state, &config);
}

static void send(const jim_module *m, int type, int param, int value)
{
    const jim_event e = { .type = (uint8_t)type, .param = (uint8_t)param, .value = (q15)value };
    m->handle_event(state, &e);
}

static void run(const jim_module *m, int frames, int block)
{
    for (int at = 0; at < frames; at += block) {
        const int n = frames - at < block ? frames - at : block;
        m->process(state, in + at, in + at, left + at, right + at, (uint32_t)n);
    }
}

static void sine(int cycles, double level)
{
    for (int i = 0; i < 3 * N; i++) {
        in[i] = (q31)(level * 2147483647.0 * sin(2 * M_PI * cycles * (double)(i % N) / N));
    }
}

/* `at` frames in: the spectrum of N samples, under a Hann window if `window`. */
static void spectrum(const q31 *x, int at, int window)
{
    for (int i = 0; i < N; i++) {
        a[i] = x[at + i] / 2147483648.0 * (window ? 1 - cos(2 * M_PI * i / N) : 1);
    }
    transform(a);
}

/* The string's pitch, by the peak of its first harmonic (a parabola through its three bins, in dB). */
static void test_string_in_tune(void)
{
    const jim_module *m = &jim_test_pluck;
    for (int bright = 0; bright <= Q15_MAX; bright += Q15_MAX) {
        printf("    brightness %3d%%:", bright * 100 / Q15_MAX);
        for (int note = 33; note <= 93; note += 12) {
            open_module(m);
            send(m, JIM_EVENT_PARAM, 0, bright);
            send(m, JIM_EVENT_PARAM, 1, Q15_MAX);
            const jim_event on = { .type = JIM_EVENT_NOTE_ON, .note = (uint8_t)note, .velocity = 100 };
            m->handle_event(state, &on);
            run(m, N + 8192, 64);
            spectrum(left, 8192, 1);
            const double hz = 440 * pow(2, (note - 69) / 12.0), bin = hz * N / 44100;
            int top = (int)(bin * 0.97);
            for (int i = top; i < bin * 1.03; i++) {
                top = cabs(a[i]) > cabs(a[top]) ? i : top;
            }
            const double l = log(cabs(a[top - 1])), c = log(cabs(a[top])), r = log(cabs(a[top + 1]));
            const double cents = 1200 * log2((top + (l - r) / (2 * (l - 2 * c + r))) / bin);
            printf("  %4.0f Hz %+.1f", hz, cents);
            CHECK(fabs(cents) < (bright || note < 90 ? 0.5 : 10)); /* high and dull, it is gone in a moment: a wide peak */
        }
        printf(" cents\n");
    }
}

/* A delay half way between two words: four words lose what the curve says they do, two lose more. */
static void test_read_between(void)
{
    static const struct { double hz, two, four; } t[] = { { 1000, -0.02, -0.0 }, { 10000, -2.4, -0.7 }, { 15000, -6.4, -3.5 } };
    for (unsigned k = 0; k < 3; k++) {
        const int cycles = (int)(t[k].hz * N / 44100);
        sine(cycles, 0.5);
        for (int i = 0; i < N; i++) {
            left[i] = jim_ring_at(in, 2, (2u << 12) + 2048u, (uint32_t)i);
            right[i] = jim_ring_at4(in + 1, 2, (2u << 12) + 2048u, (uint32_t)i);
        }
        spectrum(left, 0, 0);
        const double two = 20 * log10(4 * cabs(a[cycles]) / N);
        spectrum(right, 0, 0);
        const double four = 20 * log10(4 * cabs(a[cycles]) / N);
        printf("    %5.0f Hz: two words %.2f dB, four %.2f dB\n", t[k].hz, two, four);
        CHECK(fabs(two - t[k].two) < 0.1 && fabs(four - t[k].four) < 0.1);
    }
}

/* The chorus: no click, however fast and deep it sways, and nothing but the sine and its own swaying near it. */
static void test_chorus(void)
{
    const jim_module *m = &jim_test_chorus;
    open_module(m);
    send(m, JIM_EVENT_PARAM, 0, Q15_MAX);
    send(m, JIM_EVENT_PARAM, 1, Q15_MAX);
    sine(1486, 0.5); /* 1 kHz */
    run(m, 2 * N, 64);
    spectrum(left, N, 1);
    double near = 0, far = 0;
    for (int i = 1; i < N / 2; i++) {
        *(i > 1000 && i < 2000 ? &near : &far) += creal(a[i] * conj(a[i]));
    }
    printf("    1 kHz, 5 Hz, all the way: what is far from it %.0f dB\n", 10 * log10(far / near));
    CHECK(10 * log10(far / near) < -70); /* the four words' own error */
}

static void test_fold(void)
{
    const jim_module *m = &jim_test_fold;
    static const struct { int cycles; double most; } t[] = { { 653, -100 }, { 1307, -100 }, { 2617, -100 } };
    for (int lean = 0; lean <= Q15_MAX; lean += Q15_MAX) {
        for (unsigned k = 0; k < 3; k++) {
            open_module(m);
            send(m, JIM_EVENT_PARAM, 0, Q15_MAX);
            send(m, JIM_EVENT_PARAM, 1, lean);
            sine(t[k].cycles, 0.9);
            run(m, 3 * N, 64);
            spectrum(left, 2 * N, 0);
            double own = 0, junk = 0;
            for (int i = 1; i < 23777; i++) {
                *(i % t[k].cycles ? &junk : &own) += creal(a[i] * conj(a[i]));
            }
            const double db = 10 * log10(junk / own);
            printf("    %4.0f Hz, all its folds, lean %d: %.0f dB of what isn't a harmonic\n", t[k].cycles * 44100.0 / N,
                   lean > 0, db);
            CHECK(db < t[k].most);
        }
    }
}

/* Any block size, the same bits: with the knobs moving and three notes. */
static void test_block_size(void)
{
    static const jim_module *const modules[] = { &jim_test_pluck, &jim_test_chorus, &jim_test_fold };
    static const int blocks[] = { 64, 1, 7, 32 };
    sine(653, 0.5);
    for (unsigned k = 0; k < 3; k++) {
        uint32_t want = 0;
        for (unsigned b = 0; b < 4; b++) {
            open_module(modules[k]);
            static const uint8_t notes[] = { 40, 67, 100 };
            for (unsigned n = 0; n < 3; n++) {
                const jim_event on = { .type = JIM_EVENT_NOTE_ON, .note = notes[n], .velocity = 100 };
                modules[k]->handle_event(state, &on);
            }
            send(modules[k], JIM_EVENT_PARAM, 0, 9000);
            send(modules[k], JIM_EVENT_PARAM, 1, 21000);
            run(modules[k], 4000, blocks[b]);
            const uint32_t hash = test_hash_stereo(2166136261u, left, right, 4000);
            want = b ? want : hash;
            CHECK(hash == want);
        }
    }
}

int main(void)
{
    test_print("test_blocks\n");
    RUN(test_string_in_tune);
    RUN(test_read_between);
    RUN(test_chorus);
    RUN(test_fold);
    RUN(test_block_size);
    return test_summary();
}
