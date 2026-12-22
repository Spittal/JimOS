/* The resonator against the ideal, e^(-loss n) sin(w n), over its whole decay: every pitch and every length. */
#include "jim/dsp/osc_sine.h"
#include "jim/dsp/pitch.h"
#include "jim/dsp/resonator.h"
#include "modules/modules.h"
#include "support/test.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static void test_against_ideal(void)
{
    static const int notes[] = { 0, 21, 45, 69, 93, 117, 124 }, lengths[] = { 5, 50, 500, 5000, 20000 };
    for (unsigned n = 0; n < sizeof notes / sizeof notes[0]; n++) {
        const uint32_t increment = jim_note_increment[notes[n]];
        const double w = 2 * M_PI * increment / 4294967296.0;
        printf("    %5.0f Hz:", w * 44100 / (2 * M_PI));
        for (unsigned t = 0; t < sizeof lengths / sizeof lengths[0]; t++) {
            const q31 loss = JIM_RESONATOR_LOSS(lengths[t]);
            const jim_resonator_coefs c = jim_resonator_design(increment, loss);
            const double r = 1 - loss / 2147483648.0;
            const double cents = 1200 * log2(atan2(c.s, c.c) / w);
            const double ms = -log(1000) / log(hypot(c.s, c.c) / 2147483648.0) / 44.1;
            jim_resonator f = { 0, 0 };
            double worst = 0;
            for (int i = 0; i < lengths[t] * 441 / 10; i++) {
                const double y = jim_resonator_step(&f, &c, i ? 0 : 1 << 30) / 1073741824.0;
                worst = fmax(worst, fabs(y - pow(r, i) * sin(w * i)));
            }
            printf("  %5d ms %4.0f dB", lengths[t], 20 * log10(worst));
            CHECK(fabs(cents) < 0.01);
            CHECK(fabs(ms / lengths[t] - 1) < (lengths[t] < 50 ? 0.02 : 0.005));
            CHECK(worst < 0.001);
        }
        printf("\n");
    }
}

/* Struck again and again it saturates, and then dies away as ever. */
static void test_overdriven(void)
{
    const jim_resonator_coefs c = jim_resonator_design(jim_note_increment[60], JIM_RESONATOR_LOSS(1000));
    jim_resonator f = { 0, 0 };
    for (int i = 0; i < 200000; i++) {
        (void)jim_resonator_step(&f, &c, i % 337 ? 0 : Q31_MAX);
    }
    for (int i = 0; i < 4 * 44100; i++) {
        (void)jim_resonator_step(&f, &c, 0);
    }
    CHECK(q31_abs_sat(f.x) < 1 << 14 && q31_abs_sat(f.y) < 1 << 14 /* -102 dB */);
}

/* The struck bar: it sounds, it dies away, and it is the same whatever the block. */
static void test_bar(void)
{
    static _Alignas(16) char state[2][4096];
    static q31 out[2][44100], right[44100];
    const jim_module *m = &jim_test_bar;
    CHECK(m->state_size <= sizeof state[0]);
    for (int k = 0; k < 2; k++) {
        const int block = k ? 61 : 64;
        m->init(state[k], 0);
        for (int note = 60; note < 100; note += 13) {
            const jim_event on = { .type = JIM_EVENT_NOTE_ON, .note = (uint8_t)note, .velocity = 127 };
            m->handle_event(state[k], &on);
        }
        for (int at = 0; at < 44100; at += block) {
            m->process(state[k], right, right, out[k] + at, right + at, (uint32_t)(44100 - at < block ? 44100 - at : block));
        }
    }
    CHECK(memcmp(out[0], out[1], sizeof out[0]) == 0);
    q31 early = 0, late = 0;
    for (int i = 0; i < 4410; i++) {
        early = q31_abs_sat(out[0][i]) > early ? q31_abs_sat(out[0][i]) : early;
        late = q31_abs_sat(out[0][39690 + i]) > late ? q31_abs_sat(out[0][39690 + i]) : late;
    }
    CHECK(early > 1 << 27 && early < Q31_MAX && late < early / 4 && late > 0);
}

int main(void)
{
    RUN(test_against_ideal);
    RUN(test_overdriven);
    RUN(test_bar);
    return test_summary();
}
