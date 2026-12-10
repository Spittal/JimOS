/*
 * The reducer (state.h; ADR 0012). Each case is the whole of what an action does to the shared state.
 */
#include "state.h"

void jim_state_init(jim_state_work *w)
{
    jim_transport_status *s = &w->state;
    s->tempo_x100 = JIM_STATE_TEMPO_START;
    s->rate_q16 = JIM_STATE_RATE_ONE;
    s->armed = 0;
    s->recording = 0;
    s->clock.beats_per_bar = 4;
    s->clock.running = 0;
    w->input.source = 0; /* the inputs list's first (the mic: jim_os_start puts it) */
    w->input.route = JIM_ROUTE_MIC; /* the platform's at start, until the first input module asks (the mic) */
    w->input.monitor = 0;
    w->input.gain_half_db = 0;
    w->input.gain_applied = 0;
    s->changed_by = 0;
    jim_groove_resolve(&s->groove, JIM_GROOVE_SWING16, 0);
    w->locate = 0;
    w->locate_frames = 0;
    w->take = 0;
    w->take_id = 0;
    w->safe = 0;
    w->safe_value = 0;
    w->radio = 0;
    w->radio_value = 0;
    w->clock = 0;
    w->clock_value = 0;
}

static int32_t clamp(int32_t v, int32_t lo, int32_t hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

void jim_state_reduce(jim_state_work *w, const jim_action *a)
{
    jim_transport_status *t = &w->state;
    jim_input_state *in = &w->input;
    const int32_t v = a->value;
    switch (a->type) {
    case JIM_ACTION_SET_TEMPO: /* the OP-1's rule (the owner, 2026-12-04): a tempo set is a new grid, the rate 1 */
        t->tempo_x100 = (uint16_t)clamp(v, (int32_t)JIM_STATE_TEMPO_MIN, (int32_t)JIM_STATE_TEMPO_MAX);
        t->rate_q16 = JIM_STATE_RATE_ONE;
        break;
    case JIM_ACTION_SET_METER:
        if (v < 1 || v > 16) {
            return;
        }
        t->clock.beats_per_bar = (uint8_t)v;
        break;
    case JIM_ACTION_SET_RATE:
        if (v <= 0) {
            return;
        }
        t->rate_q16 = (uint32_t)clamp(v, (int32_t)JIM_STATE_RATE_MIN, (int32_t)JIM_STATE_RATE_MAX);
        break;
    case JIM_ACTION_START:
        t->clock.running = 1;
        break;
    case JIM_ACTION_STOP: /* nothing records stopped */
        t->clock.running = 0;
        t->recording = 0;
        break;
    case JIM_ACTION_ARM:
        t->armed = v != 0;
        break;
    case JIM_ACTION_RECORD:
        t->recording = v != 0;
        break;
    case JIM_ACTION_LOCATE:
        if (v < 0) {
            return;
        }
        w->locate = 1;
        w->locate_frames = (uint32_t)v;
        break;
    case JIM_ACTION_HOST_INPUT_TAKE:
        if (v < 0) {
            return;
        }
        w->take = 1;
        w->take_id = v;
        break;
    case JIM_ACTION_SET_SAFE_AREA: /* the screen's: the main loop checks it against the screen and applies it */
        w->safe = 1;
        w->safe_value = v;
        break;
    case JIM_ACTION_SET_GROOVE: { /* JIM_GROOVE_ACTION(type, amount): resolved here, multiplies only (groove.h) */
        const uint32_t type = ((uint32_t)v >> 8) & 0xFFu;
        if (type >= JIM_GROOVE_TYPES || ((uint32_t)v >> 16)) {
            return;
        }
        jim_groove_resolve(&w->state.groove, (uint8_t)type, (int8_t)(uint8_t)v);
        break;
    }
    case JIM_ACTION_HOST_INPUT_SOURCE:
        if (v < 0 || v > 255) {
            return;
        }
        in->source = (uint8_t)v;
        break;
    case JIM_ACTION_HOST_INPUT_MONITOR:
        in->monitor = v != 0;
        break;
    case JIM_ACTION_HOST_INPUT_GAIN:
        in->gain_half_db = (int16_t)clamp(v, JIM_STATE_GAIN_MIN, JIM_STATE_GAIN_MAX);
        break;
    case JIM_ACTION_HOST_GAIN_APPLIED:
        in->gain_applied = (int16_t)v;
        break;
    case JIM_ACTION_HOST_INPUT_ROUTE: /* E212: the platform's input the input module hears; the main loop switches it */
        if (v < 0 || v >= (int32_t)JIM_ROUTES) {
            return;
        }
        in->route = (uint8_t)v;
        break;
    case JIM_ACTION_HOST_RADIO_TUNE: /* requests for the main loop to hand to the platform: no state changes */
        if (v < (int32_t)JIM_RADIO_FREQ_MIN || v > (int32_t)JIM_RADIO_FREQ_MAX) {
            return;
        }
        w->radio = JIM_ACTION_HOST_RADIO_TUNE;
        w->radio_value = v;
        break;
    case JIM_ACTION_HOST_RADIO_SEEK:
        if (v != 1 && v != -1) {
            return;
        }
        w->radio = JIM_ACTION_HOST_RADIO_SEEK;
        w->radio_value = v;
        break;
    case JIM_ACTION_HOST_TIME_SET: /* E278: for the main loop to hand to the platform's clock: no state changes */
        if (!jim_date_packed_ok((uint32_t)v)) {
            return;
        }
        w->clock = 1;
        w->clock_value = v;
        break;
    default:
        return; /* not an action: nothing changed, nobody to name */
    }
    /* Who changed the transport last: named only by a transport's action. Another service's (the safe area, the
     * input, the radio) leaves it, so a module can still tell its own tempo from someone else's afterwards. */
    switch (a->type) {
    case JIM_ACTION_SET_TEMPO:
    case JIM_ACTION_SET_METER:
    case JIM_ACTION_SET_RATE:
    case JIM_ACTION_START:
    case JIM_ACTION_STOP:
    case JIM_ACTION_ARM:
    case JIM_ACTION_RECORD:
    case JIM_ACTION_LOCATE:
    case JIM_ACTION_SET_GROOVE:
        w->state.changed_by = a->from;
        break;
    default:
        break;
    }
}
