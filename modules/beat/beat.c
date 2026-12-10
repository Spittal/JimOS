/*
 * beat: a JimOS clock, from `jimos module new --kind clock` (docs/modules.md, "Your first module"), its id
 * org.jimos.beat. Kept as the second clock the shift + tempo list chooses (E336, tests/ui/clocks.jss); not shipped.
 *
 * A clock is the tempo key's page and the click. The tempo itself is the core's (the transport service, the
 * capability "transport"): blue asks for a BPM more or less a detent, and the page shows what the state says,
 * whoever set it. While the transport plays, process() gives a short click on every beat, found from the clock's
 * ticks (96 a beat: jim/dsp/tick.h), at the same frame whatever the block size; the core adds it to the master.
 * It says hello in JimOS's log (config->log, the capability "log").
 */
#include "jim/engines/beat.h"

#include "jim/dsp/tick.h"
#include "jim/gfx.h"

#define CLICK_FRAMES 220u /* 5 ms */

typedef struct beat_state {
    const jim_log_service *log;             /* the core's tables (not into this state): kept from init */
    const jim_transport_service *transport;
    jim_tick_reader reader;
    uint32_t click_left; /* frames of the click still to come */
    q15 level;
} beat_state;

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    beat_state *s = state;
    s->log = config->log;
    s->transport = config->transport;
    s->level = jim_engine_beat.params[BEAT_PARAM_LEVEL].initial;
    jim_log(s->log, JIM_LOG_INFO, "hello from beat");
}

static void handle_event(void *state, const jim_event *event)
{
    beat_state *s = state;
    if (event->type == JIM_EVENT_TURN && event->param == BEAT_PARAM_TEMPO && s->transport) {
        const int32_t now = s->transport->state->tempo_x100; /* ask from the state; the core keeps it in range */
        (void)jim_transport_tempo(s->transport, (uint32_t)(now + event->value * 100));
    } else if (event->type == JIM_EVENT_PARAM && event->param == BEAT_PARAM_LEVEL) {
        s->level = event->value < 0 ? 0 : event->value;
    }
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *out_left, q31 *out_right,
                    uint32_t frames)
{
    (void)in_left, (void)in_right;
    beat_state *s = state;
    const jim_clock *clock = s->transport ? &s->transport->state->clock : 0;
    uint32_t ticks[4], at[4], next = 0;
    const uint32_t n = clock ? jim_tick_read(&s->reader, clock->tick, clock->tick_fraction,
                                             clock->frames_per_tick_q16, frames, ticks, at, 4) : 0u;
    const q31 loud = q15_to_q31(s->level) >> 2;
    for (uint32_t i = 0; i < frames; i++) {
        if (next < n && at[next] == i) { /* a tick starts on this frame: every 96th is a beat */
            s->click_left = clock->running && ticks[next] % JIM_PPQN == 0u ? CLICK_FRAMES : s->click_left;
            next++;
        }
        q31 v = 0;
        if (s->click_left) { /* a square wave, 16 frames up and 16 down: 1378 Hz */
            v = (s->click_left-- & 16u) ? loud : -loud;
        }
        out_left[i] = v;
        out_right[i] = v;
    }
}

/* The tempo in words ("120.0"), from the core's state; the level the host's way. */
static JIM_COLD int show(const void *state, uint32_t param, char *text, uint32_t max)
{
    const beat_state *s = state;
    if (param != BEAT_PARAM_TEMPO || !s->transport || max < 8u) {
        return -2;
    }
    const int32_t tempo = s->transport->state->tempo_x100; /* one field: whole, even as the audio path publishes */
    char n[12];
    jim_decimal(n, tempo / 100);
    jim_str_copy(text, (int)max, n);
    jim_str_append(text, (int)max, ".");
    jim_decimal(n, tempo % 100 / 10);
    jim_str_append(text, (int)max, n);
    return (tempo - 4000) * 1000 / 26000; /* 40 to 300 BPM */
}

const jim_module jim_engine_beat = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_CLOCK,
    .id = "org.jimos.beat",
    .name = "beat",
    .state_size = sizeof(beat_state),
    .state_align = _Alignof(beat_state),
    .endless = 1u << BEAT_PARAM_TEMPO, /* the tempo is the core's: a turn asks, the host keeps no value */
    .params = { [BEAT_PARAM_TEMPO] = { "tempo", 0 }, [BEAT_PARAM_LEVEL] = { "click", 16384 } },
    .help = { "the tempo, and a click on each beat" },
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .show = show,
};
