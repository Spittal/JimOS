/*
 * tick: the core's test clock (modules.h). Blue asks the transport for a BPM more or less a detent and shows the
 * tempo the state has; green the click's level; orange asks for the swing's amount 10 more or less a detent and shows
 * the groove the state has. While the transport runs, a 5 ms click on each beat.
 */
#include "modules.h"

#include "jim/dsp/tick.h"
#include "jim/gfx.h"

#ifndef TEST_ID
#define TEST_ID "test.tick"
#define TEST_NAME "tick"
#endif
#define CLICK_FRAMES 220u

typedef struct tick_state {
    const jim_transport_service *transport;
    jim_tick_reader reader;
    uint32_t click_left;
    q15 level;
} tick_state;

static void init(void *state, const jim_module_config *config)
{
    tick_state *s = state;
    s->transport = config ? config->transport : 0;
    s->level = jim_test_tick.params[1].initial;
}

static void handle_event(void *state, const jim_event *e)
{
    tick_state *s = state;
    if (e->type == JIM_EVENT_TURN && e->param == 0 && s->transport) {
        (void)jim_transport_tempo(s->transport, (uint32_t)(s->transport->state->tempo_x100 + e->value * 100));
    } else if (e->type == JIM_EVENT_TURN && e->param == 3 && s->transport) {
        int amount = s->transport->state->groove.amount + e->value * 10;
        amount = amount < -100 ? -100 : amount > 100 ? 100 : amount;
        (void)jim_transport_groove(s->transport, JIM_GROOVE_SWING16, amount);
    } else if (e->type == JIM_EVENT_PARAM && e->param == 1) {
        s->level = e->value < 0 ? 0 : e->value;
    }
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *left, q31 *right, uint32_t frames)
{
    (void)in_left, (void)in_right;
    tick_state *s = state;
    const jim_clock *clock = s->transport ? &s->transport->state->clock : 0;
    uint32_t ticks[4], at[4], next = 0;
    const uint32_t n = clock ? jim_tick_read(&s->reader, clock->tick, clock->tick_fraction,
                                             clock->frames_per_tick_q16, frames, ticks, at, 4) : 0u;
    const q31 loud = q15_to_q31(s->level) >> 2;
    for (uint32_t i = 0; i < frames; i++) {
        if (next < n && at[next] == i) {
            s->click_left = clock->running && ticks[next] % JIM_PPQN == 0u ? CLICK_FRAMES : s->click_left;
            next++;
        }
        q31 v = 0;
        if (s->click_left) {
            v = (s->click_left-- & 16u) ? loud : -loud;
        }
        left[i] = right[i] = v;
    }
}

static JIM_COLD int show(const void *state, uint32_t param, char *text, uint32_t max)
{
    const tick_state *s = state;
    if ((param != 0 && param != 3) || !s->transport || max < 8u) {
        return -2;
    }
    if (param == 3) { /* the groove's amount, as the state has it */
        jim_decimal(text, s->transport->state->groove.amount);
        return (s->transport->state->groove.amount + 100) * 1000 / 200;
    }
    const int32_t tempo = s->transport->state->tempo_x100;
    char n[12];
    jim_decimal(text, tempo / 100);
    jim_str_append(text, (int)max, ".");
    jim_decimal(n, tempo % 100 / 10);
    jim_str_append(text, (int)max, n);
    return (tempo - 4000) * 1000 / 26000;
}

const jim_module jim_test_tick = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_CLOCK,
    .id = TEST_ID,
    .name = TEST_NAME,
    .state_size = sizeof(tick_state),
    .state_align = _Alignof(tick_state),
    .endless = 1u | 1u << 3,
    .params = { { "tempo", 0 }, { "click", 16384 }, { 0, 0 }, { "groove", 0 } },
    .help = { "the core's test clock" },
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .show = show,
};
