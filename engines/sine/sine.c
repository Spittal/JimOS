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

static JIM_COLD void init(void *state, const jim_module_config *config)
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

/*
 * A ramping voice: the envelope moves by envelope_step every sample.
 *
 * Saturating at Q31_MAX and clamping at 0 reproduce the envelope's end
 * points without branches: once a rising envelope saturates, further steps
 * keep it at Q31_MAX, and once a falling one clamps, it stays at 0. So the
 * loop needs no per-sample state change; the step is cleared after the
 * block. (A falling envelope that lands exactly on 0 keeps a negative step
 * until the next block; either way render() skips the voice, so the output
 * is identical.)
 */
static void render_ramp(voice *v, q31 *restrict acc, uint32_t frames)
{
    jim_phase phase = v->phase;
    q31 envelope = v->envelope;
    const q31 step = v->envelope_step;
    const uint32_t increment = v->increment;
    /* Computed, not carried out of the loop: keeps GCC from adding a counter. */
    const jim_phase end_phase = phase + increment * frames;
    for (uint32_t n = 0; n < frames; n++) {
        envelope = q31_add_sat(envelope, step);
        envelope = envelope < 0 ? 0 : envelope;
        q31 sample = q15_mul_q31(jim_sine_q15_at(phase), q31_to_q15(envelope));
        acc[n] += sample >> VOICE_HEADROOM_SHIFT;
        phase += increment;
    }
    if (envelope == 0 || envelope == Q31_MAX) {
        v->envelope_step = 0; /* silent, or sustaining */
    }
    v->envelope = envelope;
    v->phase = end_phase;
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *left, q31 *right,
                    uint32_t frames)
{
    (void)in_left; /* a synth: no input (ADR 0007) */
    (void)in_right;
    sine_state *s = state;
    if (frames == 0) {
        return;
    }
    for (uint32_t n = 0; n < frames; n++) {
        left[n] = 0;
    }
    for (size_t i = 0; i < VOICES; i++) {
        voice *v = &s->voices[i];
        if (v->envelope_step == 0) {
            if (v->envelope == 0) {
                continue; /* idle */
            }
            /* Sustaining: constant gain, the cheapest path. */
            v->phase = jim_sine_mix_block(left, v->phase, v->increment, q31_to_q15(v->envelope),
                                          VOICE_HEADROOM_SHIFT, frames);
        } else if (v->envelope == 0 && v->envelope_step < 0) {
            continue; /* released to silence */
        } else {
            render_ramp(v, left, frames);
        }
    }
    q31_mul_q15_block(left, left, s->level, frames);
    for (uint32_t n = 0; n < frames; n++) {
        right[n] = left[n];
    }
}

/* Factory presets (the Presets lane, docs/plans/m5-presets.md): attack, release, level. */
static const jim_module_preset factory[] = {
    { "bell", { 0, 22000, 26000 }, 0, 0 },
    { "soft keys", { 6000, 12000, 24000 }, 0, 0 },
    { "organ", { 500, 1500, 22000 }, 0, 0 },
    { "swell", { 20000, 20000, 24000 }, 0, 0 },
};

const jim_module jim_engine_sine = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_SYNTH,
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
    .help = { 0 }, /* notes only: the host shows the controls (ui-kit.md) */
    .presets = factory,
    .preset_count = sizeof factory / sizeof factory[0],
    .init = init,
    .handle_event = handle_event,
    .process = process,
};
