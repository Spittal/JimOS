/*
 * Sine: the scaffold engine.
 *
 * Musically trivial on purpose. It exists to prove the pipeline end to end:
 * engine ABI, event timing, bit-exact output on Mac and Blackfin, and cycle
 * measurement. It plays the shared voice (jim/dsp/voice.h; the expression service):
 * the envelope, play mode, glide, unison and bend are the host's voice bank
 * (T2). Its one parameter is the level.
 *
 * Control rate, as gears: every JIM_VOICE_TICK frames on an absolute grid the
 * voices' levels and pitches are updated, and each gain ramps linearly to its
 * next value; a sustaining voice has a flat gain and takes the fast kernel.
 */
#include "jim/engines/sine.h"

#include <stdbool.h>
#include <stddef.h>

#include "jim/dsp/osc_sine.h"
#include "jim/dsp/voice.h"

#define VOICES JIM_VOICES
#define TICK JIM_VOICE_TICK
#define TICK_SHIFT 5
#define VOICE_HEADROOM_SHIFT 4 /* a voice at full level is 1/16 of full scale */

enum { PARAM_LEVEL };

typedef struct voice {
    jim_phase phase;
    uint32_t increment;
    q31 envelope;        /* the gain now, 0..Q31_MAX */
    q31 envelope_step;   /* per sample, to reach `target` at the next tick */
    q31 target;
    bool active;         /* rendering: the shared voice sounds, or the ramp hasn't landed */
} voice;

typedef struct sine_state {
    voice voices[VOICES];
    jim_voices shared;   /* voice i is shared.voice[i] */
    jim_voices_expression expression; /* E314: the notes' own bend and pressure (MPE): shared's to keep */
    jim_expression_reader style; /* the channel's expression, the core's (T2): read, E283 */
    uint32_t tick_pos;   /* frames since the last tick, 0..TICK-1 */
    q15 level;
} sine_state;

static void set_param(sine_state *s, uint8_t index, q15 value)
{
    if (index == PARAM_LEVEL) {
        s->level = value < 0 ? 0 : value;
    }
}

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    sine_state *s = state;
    for (uint8_t i = 0; i < JIM_PARAM_COUNT; i++) {
        set_param(s, i, jim_engine_sine.params[i].initial);
    }
    jim_voices_init(&s->shared);
    jim_voices_expressive(&s->shared, &s->expression);
    jim_expression_open(&s->style, config ? config->expression : 0);
}

/* The voice's next level, and the ramp to it over `frames` frames. */
static void voice_control(sine_state *s, unsigned i, uint32_t frames)
{
    voice *v = &s->voices[i];
    jim_voice *shared = &s->shared.voice[i];
    const q31 level = jim_voice_tick(&s->shared, i);
    if (shared->moved) {
        v->increment = shared->increment;
        shared->moved = 0;
    }
    v->target = q31_mul_q15(level, shared->velocity);
    v->envelope_step = frames == TICK ? (v->target - v->envelope) >> TICK_SHIFT
                                      : (v->target - v->envelope) / (int32_t)frames;
}

static void follow(sine_state *s, uint32_t mask);

static void control_tick(sine_state *s)
{
    const uint32_t started = jim_voices_tick(&s->shared);
    if (__builtin_expect(started != 0u, 0)) {
        follow(s, started); /* E349: a stolen voice's note, started after its fade */
    }
    for (unsigned i = 0; i < VOICES; i++) {
        voice *v = &s->voices[i];
        if (!v->active) {
            continue;
        }
        v->envelope = v->target;
        if (!s->shared.voice[i].active && v->envelope == 0) {
            v->active = false;
            continue;
        }
        voice_control(s, i, TICK);
    }
}

/* What the shared voice did at an event, for the voices in `mask`; a new pitch lands at the event's frame. */
static void follow(sine_state *s, uint32_t mask)
{
    for (unsigned i = 0; mask; i++, mask >>= 1) {
        if ((mask & 1u) && (jim_voice_take(&s->shared, i) & JIM_VOICE_STARTED)) {
            voice *v = &s->voices[i];
            /* Restart the cycle: the output is independent of how long the voice idled. */
            v->phase = 0;
            v->increment = s->shared.voice[i].increment;
            s->shared.voice[i].moved = 0;
            v->envelope = 0;
            v->active = true;
            voice_control(s, i, TICK - s->tick_pos);
        }
    }
    for (unsigned i = 0; i < VOICES; i++) {
        if (s->voices[i].active && s->shared.voice[i].moved) {
            s->voices[i].increment = s->shared.voice[i].increment;
            s->shared.voice[i].moved = 0;
        }
    }
}

/* The channel's expression (T2), as the core has it now (the expression service, jim/module.h): taken
 * when its serial moved. A call of its own, so handle_event() carries only the check. */
static __attribute__((noinline)) void restyle(sine_state *s)
{
    follow(s, JIM_EXPRESSION_FOLLOW(&s->shared, s->style.state));
}

static void handle_event(void *state, const jim_event *event)
{
    sine_state *s = state;
    if (jim_expression_changed(&s->style)) {
        restyle(s);
    }
    switch (event->type) {
    case JIM_EVENT_NOTE_ON:
        follow(s, jim_voices_note_on_id(&s->shared, event->note, event->velocity, JIM_NOTE_ID(event)));
        break;
    case JIM_EVENT_NOTE_OFF: follow(s, jim_voices_note_off_id(&s->shared, event->note, JIM_NOTE_ID(event))); break;
    case JIM_EVENT_EXPRESSION: /* a note's own bend and pressure (E314): the shared voices play both */
        jim_voices_express(&s->shared, event->velocity, event->note, event->param, event->value);
        follow(s, 0);
        break;
    case JIM_EVENT_PARAM: set_param(s, event->param, event->value); break;
    case JIM_EVENT_BEND: jim_voices_bend(&s->shared, event->value); break;
    case JIM_EVENT_STOP: follow(s, jim_voices_stop(&s->shared)); break;
    default: break;
    }
}

/* A ramping voice: the gain moves by envelope_step every sample (it stays within 0..Q31_MAX: the ramp ends on the
 * target, which is). */
static void render_ramp(voice *v, q31 *restrict acc, uint32_t frames)
{
    jim_phase phase = v->phase;
    q31 envelope = v->envelope;
    const q31 step = v->envelope_step;
    const uint32_t increment = v->increment;
    /* Computed, not carried out of the loop: keeps GCC from adding a counter. */
    const jim_phase end_phase = phase + increment * frames;
    for (uint32_t n = 0; n < frames; n++) {
        envelope += step;
        q31 sample = q15_mul_q31(jim_sine_q15_at(phase), q31_to_q15(envelope));
        acc[n] += sample >> VOICE_HEADROOM_SHIFT;
        phase += increment;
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
    if (jim_expression_changed(&s->style)) {
        /* the settings only (a shallow call: process()'s stack is counted): what a change leaves for the voices (a
         * play mode changed lets them all go, a unison voice moved) is theirs at the next control tick, and the news
         * is still there for the next event's follow() */
        (void)JIM_EXPRESSION_FOLLOW(&s->shared, s->style.state);
    }
    if (frames == 0) {
        return;
    }
    for (uint32_t n = 0; n < frames; n++) {
        left[n] = 0;
    }
    uint32_t done = 0;
    while (done < frames) {
        uint32_t span = TICK - s->tick_pos;
        if (span > frames - done) {
            span = frames - done;
        }
        for (size_t i = 0; i < VOICES; i++) {
            voice *v = &s->voices[i];
            if (!v->active) {
                continue;
            }
            if (v->envelope_step == 0) { /* sustaining (or silent): constant gain, the cheapest path */
                if (v->envelope != 0) {
                    v->phase = jim_sine_mix_block(left + done, v->phase, v->increment, q31_to_q15(v->envelope),
                                                  VOICE_HEADROOM_SHIFT, span);
                } else {
                    v->phase += v->increment * span;
                }
            } else {
                render_ramp(v, left + done, span);
            }
        }
        done += span;
        s->tick_pos += span;
        if (s->tick_pos == TICK) {
            s->tick_pos = 0;
            control_tick(s);
        }
    }
    q31_mul_q15_block(left, left, s->level, frames);
    for (uint32_t n = 0; n < frames; n++) {
        right[n] = left[n];
    }
}

/* Factory presets (the Presets lane, docs/plans/m5-presets.md): level only. Their envelopes (bell's fast attack,
 * swell's slow one) moved to the voice bank on T2 with the Voice lane; they come back when sounds keep the bank. */
static const jim_module_preset factory[] = {
    { "bell", { 26000 }, 0, 0 },
    { "soft keys", { 24000 }, 0, 0 },
    { "organ", { 22000 }, 0, 0 },
    { "swell", { 24000 }, 0, 0 },
};

const jim_module jim_engine_sine = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_SYNTH,
    .id = "org.jimos.sine",
    .name = "sine",
    .state_size = sizeof(sine_state),
    .state_align = _Alignof(sine_state),
    .params = {
        { "level", 26000 }, /* blue alone: the other encoders are unused */
    },
    .help = { 0 }, /* notes only: the host shows the controls (ui-kit.md); the envelope is on T2 */
    .presets = factory,
    .preset_count = sizeof factory / sizeof factory[0],
    .init = init,
    .handle_event = handle_event,
    .process = process,
};
