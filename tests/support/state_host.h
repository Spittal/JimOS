/*
 * A test's host for the core's state (ADR 0012) and its services (ADR 0020). The transport service (E257) is
 * host_transport: the state a module reads (host_state) and its requests, which run the core's reducer at once
 * (host_post) and copy what it decided into the state (the ticks stay the test's: it sets host_state.clock and
 * grid_q16 itself). Every action is kept, in order, in host_log; the last LOCATE in host_locate (-1: none since
 * host_reset). host_post is also the test's own way to ask as the core does (a key: from 0).
 *
 * And for the services (ADR 0020): tables as the core's, for a module's config. Each request is kept in host_log as the
 * host action the core's table posts (state.h's JIM_ACTION_HOST_*), so host_posted counts them; the states are the
 * test's to set (host_radio_status: what the receiver reports). The input service's requests run the reducer at once,
 * as host_post does, and its state follows (host_input_status; its peak and cable the test's to set).
 */
#ifndef JIM_TEST_STATE_HOST_H
#define JIM_TEST_STATE_HOST_H

#include "../../core/os/src/state.h"

static jim_state_work host_work;
static jim_transport_status host_state;
static jim_input_status host_input_status;
static jim_action host_log[256];
static unsigned host_logged;
static int32_t host_locate = -1;

static inline void host_sync(void)
{
    const jim_transport_status *w = &host_work.state;
    host_state.tempo_x100 = w->tempo_x100;
    host_state.rate_q16 = w->rate_q16;
    host_state.armed = w->armed;
    host_state.recording = w->recording;
    host_state.clock.running = w->clock.running;
    host_state.clock.beats_per_bar = w->clock.beats_per_bar;
    host_input_status.route = host_work.input.route;
    host_input_status.monitor = host_work.input.monitor;
    host_input_status.gain_half_db = host_work.input.gain_half_db;
    host_input_status.gain_applied = host_work.input.gain_applied;
    host_state.changed_by = w->changed_by;
    host_state.groove = w->groove;
}

/* The radio service (E243): the band's limits as the core's, the rest the test's to set; requests kept in host_log. */
static jim_radio_status host_radio_status;
static inline int host_log_request(uint8_t type, int32_t value)
{
    if (host_logged < sizeof host_log / sizeof host_log[0]) {
        host_log[host_logged++] = (jim_action){ type, 0, 0, value };
    }
    return 0;
}
static inline int host_radio_tune(const jim_radio_service *radio, uint32_t freq)
{
    (void)radio;
    return freq >= JIM_RADIO_FREQ_MIN && freq <= JIM_RADIO_FREQ_MAX
               ? host_log_request(JIM_ACTION_HOST_RADIO_TUNE, (int32_t)freq) : -1;
}
static inline int host_radio_seek(const jim_radio_service *radio, int direction)
{
    (void)radio;
    return direction ? host_log_request(JIM_ACTION_HOST_RADIO_SEEK, direction > 0 ? 1 : -1) : -1;
}
static const jim_radio_service host_radio = { &host_radio_status, host_radio_tune, host_radio_seek };

/* The starting state, with a clock: `frames_per_tick_q16` heard and on the grid (0: none), at bpm_x100, in `beats`. */
static inline void host_reset(uint32_t frames_per_tick_q16, uint16_t bpm_x100, uint8_t beats)
{
    jim_state_init(&host_work);
    host_work.state.tempo_x100 = bpm_x100 ? bpm_x100 : 12000u;
    host_work.state.clock.beats_per_bar = beats ? beats : 4u;
    host_state = (jim_transport_status){ 0 };
    host_input_status = (jim_input_status){ 0 };
    host_state.clock.frames_per_tick_q16 = frames_per_tick_q16;
    host_state.clock.bpm_x100 = bpm_x100;
    host_state.grid_q16 = frames_per_tick_q16;
    host_sync();
    host_radio_status = (jim_radio_status){ 0, JIM_RADIO_FREQ_MIN, JIM_RADIO_FREQ_MAX, 0, 0, 0 };
    host_logged = 0;
    host_locate = -1;
}

static inline int host_post(const void *self, const jim_action *a)
{
    (void)self;
    if (host_logged < sizeof host_log / sizeof host_log[0]) {
        host_log[host_logged++] = *a;
    }
    jim_state_reduce(&host_work, a);
    if (host_work.locate) {
        host_work.locate = 0;
        host_locate = (int32_t)host_work.locate_frames;
    }
    host_sync();
    return 0;
}

/* The transport service (E257): each request checked as the core's table checks it, then through the reducer at once,
 * as asked by HOST_WHO (the state's changed_by). */
#define HOST_WHO 7u
static inline int host_transport_ask(int ok, uint8_t type, int32_t value)
{
    const jim_action a = { type, HOST_WHO, 0, value };
    return ok ? host_post(0, &a) : -1;
}
static inline int host_set_tempo(const jim_transport_service *t, uint32_t bpm_x100)
{
    (void)t;
    return host_transport_ask(bpm_x100 <= 0x7FFFFFFFu, JIM_ACTION_SET_TEMPO, (int32_t)bpm_x100);
}
static inline int host_set_meter(const jim_transport_service *t, uint32_t beats)
{
    (void)t;
    return host_transport_ask(beats >= 1u && beats <= 16u, JIM_ACTION_SET_METER, (int32_t)beats);
}
static inline int host_set_rate(const jim_transport_service *t, uint32_t rate_q16)
{
    (void)t;
    return host_transport_ask(rate_q16 >= 1u && rate_q16 <= 0x7FFFFFFFu, JIM_ACTION_SET_RATE, (int32_t)rate_q16);
}
static inline int host_start(const jim_transport_service *t)
{
    (void)t;
    return host_transport_ask(1, JIM_ACTION_START, 0);
}
static inline int host_stop(const jim_transport_service *t)
{
    (void)t;
    return host_transport_ask(1, JIM_ACTION_STOP, 0);
}
static inline int host_arm(const jim_transport_service *t, int on)
{
    (void)t;
    return host_transport_ask(1, JIM_ACTION_ARM, on != 0);
}
static inline int host_record(const jim_transport_service *t, int on)
{
    (void)t;
    return host_transport_ask(1, JIM_ACTION_RECORD, on != 0);
}
static inline int host_locate_to(const jim_transport_service *t, uint32_t frames)
{
    (void)t;
    return host_transport_ask(frames <= 0x7FFFFFFFu, JIM_ACTION_LOCATE, (int32_t)frames);
}
static inline int host_set_groove(const jim_transport_service *t, uint32_t type, int amount)
{
    (void)t;
    return host_transport_ask(type < JIM_GROOVE_TYPES && amount >= -100 && amount <= 100, JIM_ACTION_SET_GROOVE,
                              JIM_GROOVE_ACTION(type, amount));
}
static const jim_transport_service host_transport = { &host_state, HOST_WHO, host_set_tempo, host_set_meter,
                                                      host_set_rate, host_start, host_stop, host_arm, host_record,
                                                      host_locate_to, host_set_groove };

/* The input service (E246): each request through the reducer at once, as the core's table posts it. */
static inline int host_input_ask(uint8_t type, int32_t value)
{
    const jim_action a = { type, 0, 0, value };
    return host_post(0, &a);
}
static inline int host_input_set_route(const jim_input_service *input, uint32_t route)
{
    (void)input;
    return route < JIM_ROUTES ? host_input_ask(JIM_ACTION_HOST_INPUT_ROUTE, (int32_t)route) : -1;
}
static inline int host_input_set_gain(const jim_input_service *input, int32_t half_db)
{
    (void)input;
    return host_input_ask(JIM_ACTION_HOST_INPUT_GAIN, half_db);
}
static inline int host_input_set_monitor(const jim_input_service *input, int on)
{
    (void)input;
    return host_input_ask(JIM_ACTION_HOST_INPUT_MONITOR, on != 0);
}
static inline int host_input_take_sample(const jim_input_service *input, int32_t id)
{
    (void)input;
    return id >= 0 ? host_input_ask(JIM_ACTION_HOST_INPUT_TAKE, id) : -1;
}
static const jim_input_service host_input = { &host_input_status, host_input_set_route, host_input_set_gain,
                                              host_input_set_monitor, host_input_take_sample };

/* How many actions of `type` were posted since host_reset; the last one's value in *value (if any). */
static inline unsigned host_posted(uint8_t type, int32_t *value)
{
    unsigned n = 0;
    for (unsigned i = 0; i < host_logged; i++) {
        if (host_log[i].type == type) {
            n++;
            if (value) {
                *value = host_log[i].value;
            }
        }
    }
    return n;
}

#endif
