/*
 * bar: a struck bar of metal (modules.h), from jim/dsp's resonator alone. A note is a bar of that pitch: five modes at a
 * free bar's ratios, the higher the shorter. Blue the hardness (how much of the high ones), green the length. Six bars, the
 * oldest struck again; each dies away by itself.
 */
#include "modules.h"

#include "jim/dsp/pitch.h"
#include "jim/dsp/resonator.h"

#define BARS 6u
#define MODES 5u
enum { HARD, LENGTH };

typedef struct bar_state {
    jim_resonator mode[BARS * MODES];
    jim_resonator_coefs coefs[BARS * MODES];
    q31 knock[BARS * MODES]; /* for the next frame */
    uint32_t next;
    q15 values[2];
} bar_state;

static void init(void *state, const jim_module_config *config)
{
    (void)config;
    bar_state *s = state;
    s->values[HARD] = jim_test_bar.params[HARD].initial;
    s->values[LENGTH] = jim_test_bar.params[LENGTH].initial;
}

static void strike(bar_state *s, unsigned note, unsigned velocity)
{
    static const uint16_t ratio[MODES] = { 256, 706, 1383, 2287, 3416 }; /* ((2n + 1) / 3.0112)^2, Q8 */
    const unsigned first = s->next++ % BARS * MODES;
    const uint32_t increment = jim_note_increment[note & 127u];
    q31 level = (q31)(velocity << 21); /* an eighth */
    for (unsigned i = 0; i < MODES; i++) {
        const unsigned m = first + i;
        const uint32_t ms = (300u + ((uint32_t)s->values[LENGTH] >> 3)) * 256u / ratio[i];
        const int sounds = increment < (1u << 30) / ratio[i] * 256u; /* above a quarter of the rate, none */
        s->coefs[m] = jim_resonator_design(increment / 256u * ratio[i], JIM_RESONATOR_LOSS((q31)ms));
        s->knock[m] = sounds ? level : 0;
        level = q31_mul_q15(level, s->values[HARD]);
    }
}

static void handle_event(void *state, const jim_event *e)
{
    bar_state *s = state;
    if (e->type == JIM_EVENT_NOTE_ON) {
        strike(s, e->note, e->velocity);
    } else if (e->type == JIM_EVENT_STOP) {
        for (unsigned m = 0; m < BARS * MODES; m++) {
            s->mode[m] = (jim_resonator){ 0, 0 };
        }
    } else if (e->type == JIM_EVENT_PARAM && e->param < 2u) {
        s->values[e->param] = e->value < 0 ? 0 : e->value;
    }
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *left, q31 *right, uint32_t frames)
{
    (void)in_left, (void)in_right;
    bar_state *s = state;
    for (uint32_t n = 0; n < frames; n++) {
        left[n] = 0;
    }
    for (unsigned m = 0; m < BARS * MODES; m++) {
        jim_resonator mode = s->mode[m];
        const jim_resonator_coefs coefs = s->coefs[m];
        q31 knock = s->knock[m];
        for (uint32_t n = 0; n < frames; n++, knock = 0) {
            left[n] = q31_add_sat(left[n], jim_resonator_step(&mode, &coefs, knock));
        }
        s->mode[m] = mode;
        s->knock[m] = knock;
    }
    for (uint32_t n = 0; n < frames; n++) {
        right[n] = left[n];
    }
}

const jim_module jim_test_bar = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_SYNTH,
    .id = TEST_ID,
    .name = TEST_NAME,
    .state_size = sizeof(bar_state),
    .state_align = _Alignof(bar_state),
    .params = { [HARD] = { "hardness", 20000 }, [LENGTH] = { "length", 16384 } },
    .help = { "a struck bar" },
    .init = init,
    .handle_event = handle_event,
    .process = process,
};
