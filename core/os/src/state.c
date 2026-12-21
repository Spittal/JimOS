/*
 * The reducer (state.h; ADR 0012). Each case is the whole of what an action does to the shared state.
 */
#include "state.h"

#include "jim/dsp/curve.h"
#include "jim/dsp/drum_env.h"
#include "jim/dsp/voice.h"

unsigned jim_state_style_count(unsigned channel)
{
    return channel == 0 ? JIM_EXPRESSION_SYNTH_SETTINGS : channel == 1 ? JIM_EXPRESSION_DRUM_SETTINGS : 0u;
}

JIM_COLD q15 jim_state_style_initial(unsigned channel, unsigned setting)
{
    static const q15 drum[JIM_EXPRESSION_DRUM_SETTINGS] = { JIM_DRUM_ENV_INITIAL_LEVEL, JIM_DRUM_ENV_INITIAL_LEVEL,
                                                            JIM_DRUM_ENV_INITIAL_LEVEL, JIM_DRUM_ENV_INITIAL_REGION };
    if (setting >= jim_state_style_count(channel)) {
        return 0;
    }
    const int32_t v = channel == 0 ? jim_voice_initial[setting] : drum[setting];
    if (channel == 0 && (setting == JIM_VOICE_MODE || setting >= JIM_VOICE_PRIORITY)) {
        return (q15)v; /* a choice, or a setting whose default is exact (a centre, an end): as it is */
    }
    return (q15)(((v * 100 + Q15_MAX / 2) / Q15_MAX) * Q15_MAX / 100); /* on the grid of 101, as the page steps */
}

JIM_COLD void jim_state_shapes_initial(jim_play_shapes *shapes)
{
    q15 row[JIM_EXPRESSION_OWN];
    for (unsigned i = 0; i < JIM_EXPRESSION_OWN; i++) {
        row[i] = jim_state_style_initial(0, i);
    }
    *shapes = (jim_play_shapes){ 0 };
    jim_curve_classic(&shapes->curve, row[0], row[1], row[2], row[3]);
}

/* E292: a staged shape into the state, if it is one the voices can play (a shape half written by the main loop when
 * the audio path came by isn't: its own action follows). `curve`, `tuning`: which. Off the audio path's usual way. */
JIM_COLD static __attribute__((noinline)) void shapes_take(jim_state_work *w, unsigned from, int curve, int tuning)
{
    if (!w->shapes || !w->shapes_staged) {
        return;
    }
    const jim_play_shapes *in = &w->shapes_staged[from];
    if (curve && jim_curve_ok(&in->curve)) {
        w->shapes->curve = in->curve;
        w->style_changed |= JIM_STYLE_CHANGED_SHAPES | 1u;
    }
    if (tuning && jim_tuning_ok(&in->tuning)) {
        w->shapes->tuning = in->tuning;
        w->style_changed |= JIM_STYLE_CHANGED_SHAPES | 1u;
    }
}

JIM_COLD void jim_state_init(jim_state_work *w)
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
    w->deemphasis = 0;
    for (unsigned c = 0; c < JIM_EXPRESSION_CHANNELS; c++) {
        for (unsigned i = 0; i < JIM_EXPRESSION_MAX; i++) {
            w->style[c][i] = jim_state_style_initial(c, i);
        }
    }
    w->style_changed = ((1u << JIM_EXPRESSION_CHANNELS) - 1u) | JIM_STYLE_CHANGED_SHAPES; /* published at once */
    w->shapes = 0;
    w->shapes_staged = 0;
    w->midi_out = 0;
}

JIM_COLD int jim_state_midi_ok(uint32_t word)
{
    const uint32_t status = word & 0xFFu, d1 = (word >> 8) & 0xFFu, d2 = (word >> 16) & 0xFFu;
    if (word >> 24) {
        return 0;
    }
    if (status >= 0xF0u) { /* the clock, start, continue, stop */
        return (status == 0xF8u || status == 0xFAu || status == 0xFBu || status == 0xFCu) && !d1 && !d2;
    }
    if (status < 0x80u || d1 > 127u || d2 > 127u) {
        return 0;
    }
    const uint32_t kind = status >> 4;
    return kind == 0xCu || kind == 0xDu ? d2 == 0u : kind == 0x9u ? d2 != 0u : 1;
}

/* E313: a message a module asked to send, into the queue out. Off the audio path's steady state (a message now and
 * then): not in fast memory. */
JIM_COLD __attribute__((noinline)) static void midi_send(jim_midi_out *out, uint32_t word)
{
    if (!out || !jim_state_midi_ok(word)) {
        return;
    }
    const uint32_t head = out->head;
    if (head - out->tail >= JIM_MIDI_OUT) {
        out->dropped = out->dropped + 1u;
        return;
    }
    out->word[head % JIM_MIDI_OUT] = word;
    __asm__ volatile("" ::: "memory"); /* written before the main loop can see it */
    out->head = head + 1u;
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
    case JIM_ACTION_HOST_RADIO_DEEMPHASIS: /* issue #66: for the main loop to hand to the platform */
        if (v != (int32_t)JIM_RADIO_DEEMPHASIS_50 && v != (int32_t)JIM_RADIO_DEEMPHASIS_75) {
            return;
        }
        w->deemphasis = (uint8_t)v;
        break;
    case JIM_ACTION_HOST_TIME_SET: /* E278: for the main loop to hand to the platform's clock: no state changes */
        if (!jim_date_packed_ok((uint32_t)v)) {
            return;
        }
        w->clock = 1;
        w->clock_value = v;
        break;
    case JIM_ACTION_HOST_MIDI_SEND: /* E313: a message out, for the main loop to hand to the platform */
        midi_send(w->midi_out, (uint32_t)v);
        return; /* no state changed: nobody is named as its last asker */
    case JIM_ACTION_HOST_EXPRESSION: { /* E283: one setting of a channel's expression */
        const uint32_t channel = (uint32_t)v >> 24, setting = ((uint32_t)v >> 16) & 0xFFu;
        const int32_t value = (int16_t)((uint32_t)v & 0xFFFFu);
        if (channel >= JIM_EXPRESSION_CHANNELS || setting >= jim_state_style_count(channel)) {
            return;
        }
        w->style[channel][setting] = (q15)clamp(value, 0, Q15_MAX);
        w->style_changed |= (uint8_t)(1u << channel);
        break;
    }
    case JIM_ACTION_HOST_EXPRESSION_ALL: /* a channel's whole row, as the main loop staged it (a sound loaded) */
        if (v < 0 || v >= (int32_t)JIM_EXPRESSION_CHANNELS || !w->style_staged) {
            return;
        }
        for (unsigned i = 0; i < jim_state_style_count((unsigned)v); i++) {
            w->style[v][i] = (q15)clamp(w->style_staged[v][i], 0, Q15_MAX);
        }
        w->style_changed |= (uint8_t)(1u << v);
        if (v == 0) { /* E292: the synth channel's shapes come with its row */
            shapes_take(w, JIM_SHAPES_SOUND, 1, 1);
        }
        break;
    case JIM_ACTION_HOST_PLAY_CURVE: /* E292: the curve a module asked for, staged */
        shapes_take(w, JIM_SHAPES_ASKED, 1, 0);
        break;
    case JIM_ACTION_HOST_PLAY_TUNING:
        shapes_take(w, JIM_SHAPES_ASKED, 0, 1);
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
