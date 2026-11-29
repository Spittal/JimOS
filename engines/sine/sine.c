/*
 * Sine: the scaffold engine.
 *
 * Musically trivial on purpose. It exists to prove the pipeline end to end:
 * engine ABI, event timing, bit-exact output on Mac and Blackfin, and cycle
 * measurement. Parameters: attack, release, level, (unused).
 */
#include "jim/engines/sine.h"

#include <stdbool.h>
#include <stddef.h>

#include "jim/dsp/osc_sine.h"

#define VOICES 16
#define VOICE_HEADROOM_SHIFT 4 /* 16 voices sum without overflow */

enum { PARAM_ATTACK, PARAM_RELEASE, PARAM_LEVEL };

typedef struct voice {
    jim_phase phase;
    uint32_t increment;
    q31 envelope;        /* 0..Q31_MAX */
    q31 envelope_step;   /* per sample; positive rising, negative falling */
    uint32_t age;        /* note-on order, for stealing the oldest voice */
    uint8_t note;
    bool held;
} voice;

typedef struct sine_state {
    voice voices[VOICES];
    q31 attack_step;
    q31 release_step;
    q15 level;
    uint32_t next_age;
} sine_state;

/* Map a 0..1 parameter to an envelope step: 1 ms (0) to about 2 s (1). */
static q31 time_to_step(q15 value)
{
    uint32_t samples = 44u + (((uint32_t)value * 88200u) >> 15);
    return (q31)(Q31_MAX / samples);
}

static void set_param(sine_state *s, uint8_t index, q15 value)
{
    switch (index) {
    case PARAM_ATTACK: s->attack_step = time_to_step(value); break;
    case PARAM_RELEASE: s->release_step = time_to_step(value); break;
    case PARAM_LEVEL: s->level = value; break;
    default: break;
    }
}

static void init(void *state, const jim_engine_config *config)
{
    (void)config;
    sine_state *s = state;
    for (uint8_t i = 0; i < JIM_PARAM_COUNT; i++) {
        set_param(s, i, jim_engine_sine.params[i].initial);
    }
}

static voice *allocate_voice(sine_state *s)
{
    voice *oldest = &s->voices[0];
    for (size_t i = 0; i < VOICES; i++) {
        voice *v = &s->voices[i];
        if (!v->held && v->envelope == 0) {
            return v;
        }
        if (v->age < oldest->age) {
            oldest = v;
        }
    }
    return oldest;
}

static void handle_event(void *state, const jim_event *event)
{
    sine_state *s = state;
    switch (event->type) {
    case JIM_EVENT_NOTE_ON: {
        voice *v = allocate_voice(s);
        v->note = event->note;
        /* Restart the cycle: makes the output independent of how long the
         * voice idled, and so of the host's block size. */
        v->phase = 0;
        v->increment = jim_note_to_increment(event->note);
        v->envelope_step = s->attack_step;
        v->held = true;
        v->age = s->next_age++;
        break;
    }
    case JIM_EVENT_NOTE_OFF:
        for (size_t i = 0; i < VOICES; i++) {
            voice *v = &s->voices[i];
            if (v->held && v->note == event->note) {
                v->held = false;
                v->envelope_step = -s->release_step;
            }
        }
        break;
    case JIM_EVENT_PARAM:
        set_param(s, event->param, event->value);
        break;
    default:
        break;
    }
}

static q31 advance_envelope(voice *v)
{
    q31 next = q31_add_sat(v->envelope, v->envelope_step);
    if (next < 0) {
        next = 0;
        v->envelope_step = 0;
    } else if (next == Q31_MAX) {
        v->envelope_step = 0; /* sustain */
    }
    v->envelope = next;
    return next;
}

static void render(void *state, q31 *left, q31 *right, uint32_t frames)
{
    sine_state *s = state;
    for (uint32_t n = 0; n < frames; n++) {
        left[n] = 0;
    }
    for (size_t i = 0; i < VOICES; i++) {
        voice *v = &s->voices[i];
        if (v->envelope == 0 && v->envelope_step <= 0) {
            continue;
        }
        for (uint32_t n = 0; n < frames; n++) {
            q15 osc = q31_to_q15(jim_sine_at(v->phase));
            q15 env = q31_to_q15(advance_envelope(v));
            left[n] += q15_mul_q31(osc, env) >> VOICE_HEADROOM_SHIFT;
            v->phase += v->increment;
        }
    }
    for (uint32_t n = 0; n < frames; n++) {
        q31 out = q31_mul_q15(left[n], s->level);
        left[n] = out;
        right[n] = out;
    }
}

const jim_engine jim_engine_sine = {
    .abi_version = JIM_ENGINE_ABI_VERSION,
    .id = "org.jimos.sine",
    .name = "sine",
    .state_size = sizeof(sine_state),
    .state_align = _Alignof(sine_state),
    .params = {
        { "attack", 1000 },
        { "release", 8000 },
        { "level", 26000 },
        { "-", 0 },
    },
    .init = init,
    .handle_event = handle_event,
    .render = render,
};
