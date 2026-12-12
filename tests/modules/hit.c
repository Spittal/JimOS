/*
 * hit: the core's test drum (modules.h). Four voices; a key is a pitch, a square as long as green says, under the
 * drum channel's envelope (the expression service, jim/dsp/drum_env.h). Blue the level, green the length. Two kits.
 */
#include "modules.h"

#include "jim/dsp/drum_env.h"
#include "jim/dsp/pitch.h"

#ifndef TEST_ID
#define TEST_ID "test.hit"
#define TEST_NAME "hit"
#endif
#define VOICES 4u
#define TICK 32u
enum { LEVEL, LENGTH };

typedef struct hit_state {
    jim_expression_reader style;
    jim_drum_env_shape shape;
    jim_drum_env env[VOICES];
    uint32_t phase[VOICES], increment[VOICES], left[VOICES]; /* left: frames of the hit still to come */
    q31 amp[VOICES];
    uint32_t tick_left, next;
    q15 values[2];
} hit_state;

static void init(void *state, const jim_module_config *config)
{
    hit_state *s = state;
    jim_drum_env_init(&s->shape);
    jim_expression_open(&s->style, config ? config->expression : 0);
    s->values[LEVEL] = jim_test_hit.params[LEVEL].initial;
    s->values[LENGTH] = jim_test_hit.params[LENGTH].initial;
}

static void handle_event(void *state, const jim_event *e)
{
    hit_state *s = state;
    if (jim_expression_changed(&s->style)) {
        jim_drum_env_follow(&s->shape, s->style.state->setting);
    }
    if (e->type == JIM_EVENT_NOTE_ON) {
        const unsigned v = s->next++ % VOICES;
        const uint32_t frames = 2205u + (uint32_t)s->values[LENGTH] * 8u / 15u * 5u / 4u; /* 50 ms to 0.55 s */
        s->increment[v] = jim_note_increment[e->note & 127u];
        s->left[v] = frames;
        s->phase[v] = 0;
        jim_drum_env_start(&s->env[v], frames, TICK);
    } else if (e->type == JIM_EVENT_STOP) {
        for (unsigned v = 0; v < VOICES; v++) {
            s->left[v] = 0;
        }
    } else if (e->type == JIM_EVENT_PARAM && e->param < 2u) {
        s->values[e->param] = e->value < 0 ? 0 : e->value;
    }
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *left, q31 *right, uint32_t frames)
{
    (void)in_left, (void)in_right;
    hit_state *s = state;
    if (jim_expression_changed(&s->style)) {
        jim_drum_env_follow(&s->shape, s->style.state->setting);
    }
    for (uint32_t n = 0; n < frames; n++) {
        q31 out = 0;
        if (s->tick_left == 0) {
            for (unsigned v = 0; v < VOICES; v++) {
                s->amp[v] = s->left[v] ? jim_drum_env_apply(&s->env[v], &s->shape, q15_to_q31(s->values[LEVEL]) >> 3)
                                       : 0;
            }
            s->tick_left = TICK;
        }
        s->tick_left--;
        for (unsigned v = 0; v < VOICES; v++) {
            if (s->left[v]) {
                s->left[v]--;
                s->phase[v] += s->increment[v];
                out += (s->phase[v] >> 31) ? s->amp[v] : -s->amp[v];
            }
        }
        left[n] = right[n] = out;
    }
}

static const jim_module_preset presets[] = {
    { "short", { 22937, 0 }, 0, 0 },
    { "long", { 22937, Q15_MAX }, 0, 0 },
};

const jim_module jim_test_hit = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_DRUM,
    .id = TEST_ID,
    .name = TEST_NAME,
    .state_size = sizeof(hit_state),
    .state_align = _Alignof(hit_state),
    .params = { [LEVEL] = { "level", 22937 }, [LENGTH] = { "length", 9830 } },
    .help = { "the core's test drum" },
    .preset_count = 2,
    .presets = presets,
    .init = init,
    .handle_event = handle_event,
    .process = process,
};
