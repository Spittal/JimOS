/*
 * Sub: a two-oscillator subtractive synth, the M1 reference voice.
 *
 * Per voice: a band-limited saw, a band-limited pulse (difference of two
 * saws) a few cents above it with its width swept by a slow LFO, a
 * trapezoidal state-variable low-pass, amp and filter ADSRs, velocity, and a
 * fixed stereo position. Eight voices; the shared voice (jim/dsp/voice.h, JIM_FLAG_VOICE) plays them: the amp
 * envelope, play mode, glide, unison and bend are the host's voice bank (T2), the same on every engine.
 *
 * Parameters (one per encoder): cutoff, resonance, filter envelope amount,
 * detune.
 *
 * Control rate. Envelopes, the LFO, filter coefficients and gains are
 * computed once per TICK frames on an absolute grid the engine tracks
 * itself, and gains are interpolated linearly per sample. Because the grid
 * is absolute, output does not depend on how the host splits blocks (the
 * block-size test proves it). Events act at their exact frame: a note-on
 * starts its oscillators there and ramps its gain to the next tick, a pitch
 * change (mono, legato) lands there; note-offs and parameter changes take
 * effect at the next tick (at most 0.7 ms later).
 *
 * Build with JIM_SUB_MONO to render without the stereo spread (both outputs
 * equal; one gain per voice instead of two). The benchmark builds both to
 * measure what stereo costs.
 */
#include "jim/engines/sub.h"

#include <stdbool.h>
#include <stddef.h>

#include "jim/dsp/env.h"
#include "jim/dsp/osc_blep.h"
#include "jim/dsp/osc_sine.h"
#include "jim/dsp/svf.h"
#include "jim/dsp/voice.h"

#ifndef JIM_SUB_MONO
#define JIM_SUB_MONO 0
#endif
/* JIM_SUB_BLEP4: 4-point polyBLEP oscillators (E13) instead of 2-point. */
#ifndef JIM_SUB_BLEP4
#define JIM_SUB_BLEP4 0
#endif
#ifndef JIM_SUB_DESCRIPTOR
#define JIM_SUB_DESCRIPTOR jim_engine_sub
#endif

#define VOICES JIM_VOICES
#define TICK JIM_VOICE_TICK
#define TICK_SHIFT 5
#define VOICE_GAIN ((q15)11469) /* 0.35 a voice */

enum { PARAM_CUTOFF, PARAM_RESONANCE, PARAM_ENV_AMOUNT, PARAM_DETUNE };

/*
 * The filter envelope's constants for TICK = 32 at 44.1 kHz (1378.125 ticks
 * per second), from attack time t: step = (2^31 - 1) / (t * 1378.125); from a
 * decay or release time constant tau: coef = exp(-1 / (tau * 1378.125)) * 2^31.
 * The amp envelope is the voice bank's (jim/dsp/voice.h).
 */
static const jim_adsr_shape filter_shape = {
    .attack_step = 519421593,  /* 3 ms */
    .decay_coef = 2142295709,  /* tau 300 ms */
    .sustain = 429496729,      /* 0.2 */
    .release_coef = 2142295709 /* tau 300 ms */
};

#define LFO_INCREMENT_PER_TICK 2181571u /* 0.7 Hz */
#define DETUNE_PER_STEP 573              /* 30 cents at Q15_MAX: 2^(30/1200) - 1 in Q15 */

typedef struct voice {
    /* Audio rate, read every sample. */
    jim_phase phase1, phase2;
    uint32_t increment1, increment2;
    jim_blep_norm norm1, norm2;
    uint32_t normed1, normed2;      /* the increments norm1 and norm2 were made for */
    uint32_t width, width_step;     /* pulse width as a phase offset */
    jim_svf filter;
    jim_svf_coefs coefs;
    q31 gain_l, step_l, target_l;   /* per-sample gain ramps, Q31 */
#if !JIM_SUB_MONO
    q31 gain_r, step_r, target_r;
#endif
    /* Control rate. */
    jim_adsr fenv;
    uint32_t lfo;
    q15 pan_l, pan_r;  /* the slot's place in the stereo field (unison places its own) */
    bool active;       /* rendering: the shared voice sounds, or its gain ramp hasn't landed */
} voice;

typedef struct sub_state {
    voice voices[VOICES];
    jim_voices shared;   /* the amp envelope, play mode and pitch of each voice (voice i is shared.voice[i]) */
    uint32_t tick_pos;   /* frames since the last tick, 0..TICK-1 */
    int32_t cutoff;      /* base cutoff pitch, 1/256 semitone */
    q31 damping;
    int32_t env_amount;  /* 1/256 semitone at full envelope */
    int32_t detune;      /* Q15 fraction of 30 cents' ratio */
} sub_state;

static void set_param(sub_state *s, uint8_t index, q15 value)
{
    int32_t v = value < 0 ? 0 : value;
    switch (index) {
    case PARAM_CUTOFF: s->cutoff = (24 << 8) + ((v * 25600) >> 15); break;  /* notes 24..124 */
    case PARAM_RESONANCE: s->damping = jim_svf_damping((q15)v); break;
    case PARAM_ENV_AMOUNT: s->env_amount = (v * 18432) >> 15; break;        /* 0..72 semitones */
    case PARAM_DETUNE: s->detune = (v * DETUNE_PER_STEP) >> 15; break;
    default: break;
    }
}

/* Each voice slot has a fixed place in the stereo field: constant power, spread 70%. */
static void place_voices(sub_state *s)
{
    for (uint32_t i = 0; i < VOICES; i++) {
        /* Positions -3..+4 (of 4) in a scattered order so neighbours differ. */
        int32_t position = (int32_t)((i * 5u) % VOICES) - 3;
        /* angle in [0, 1] quarter cycles, Q16: 0.5 + 0.7 * position / 8 */
        int32_t angle = 32768 + (position * 45875) / 8;
        jim_phase phase = (uint32_t)angle << 14;
        s->voices[i].pan_l = jim_sine_q15_at(phase + 0x40000000u); /* cos */
        s->voices[i].pan_r = jim_sine_q15_at(phase);               /* sin */
    }
}

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    (void)config;
    sub_state *s = state;
    for (uint8_t i = 0; i < JIM_PARAM_COUNT; i++) {
        set_param(s, i, JIM_SUB_DESCRIPTOR.params[i].initial);
    }
    place_voices(s);
    jim_voices_init(&s->shared);
}

/* Triangle LFO, -2^29..2^29, from a phase. */
static int32_t triangle(uint32_t phase)
{
    uint32_t folded = phase & 0x80000000u ? ~phase : phase;
    return (int32_t)(folded >> 1) - (1 << 29);
}

/*
 * Advance one voice's control state by one tick and set its ramps to reach
 * the new targets over `frames` frames (TICK, or what is left of the
 * current tick for a note that starts mid-way).
 */
/* A polyBLEP norm kept within 1/64 of its increment: while glide or bend move the pitch every tick, it is remade only
 * when the increment has moved more than that since (a 32-bit division, about 190 cycles; bench_voice). The
 * correction's shape is then off by at most 1.6 %, against a correction that is itself a few percent of the step. */
static void renorm(uint32_t increment, uint32_t *normed, jim_blep_norm *norm)
{
    const uint32_t moved = increment > *normed ? increment - *normed : *normed - increment;
    if (moved > *normed >> 6) {
        *norm = jim_blep_norm_for(increment);
        *normed = increment;
    }
}

/* The oscillators' increments from the shared voice's pitch now (glide, bend and unison in it). */
static void tune(const sub_state *s, voice *v, jim_voice *shared)
{
    v->increment1 = shared->increment;
    v->increment2 = v->increment1 + (v->increment1 >> 15) * (uint32_t)s->detune;
    renorm(v->increment1, &v->normed1, &v->norm1);
    renorm(v->increment2, &v->normed2, &v->norm2);
    shared->moved = 0;
}

static void voice_control(sub_state *s, voice *v, uint32_t frames)
{
    const unsigned slot = (unsigned)(v - s->voices);
    jim_voice *shared = &s->shared.voice[slot];
    q31 amp = jim_voice_tick(&s->shared, slot);
    q31 fenv = jim_adsr_tick(&v->fenv, &filter_shape);
    if (shared->moved) {
        tune(s, v, shared);
    }

    int32_t pitch = s->cutoff + ((s->env_amount * (fenv >> 16)) >> 15)
                    + ((int32_t)shared->note - 60) * 128; /* half keyboard tracking */
    v->coefs = jim_svf_design(pitch, s->damping);

    v->lfo += LFO_INCREMENT_PER_TICK;
    uint32_t width_target = 0x80000000u + (uint32_t)((triangle(v->lfo) >> 1) * 5); /* 50% +- 31% */

    q31 level = q31_mul_q15(q31_mul_q15(amp, shared->velocity), VOICE_GAIN);
#if JIM_SUB_MONO
    v->target_l = level;
#else
    q15 pan_l = v->pan_l, pan_r = v->pan_r;
    if (s->shared.mode != JIM_VOICE_POLY) { /* mono and legato in the centre, unison voices in their spread */
        const jim_phase phase = (uint32_t)(shared->pan + 32768) << 14;
        pan_l = jim_sine_q15_at(phase + 0x40000000u);
        pan_r = jim_sine_q15_at(phase);
    }
    v->target_l = q31_mul_q15(level, pan_l);
    v->target_r = q31_mul_q15(level, pan_r);
#endif
    if (frames == TICK) {
        v->step_l = (v->target_l - v->gain_l) >> TICK_SHIFT;
#if !JIM_SUB_MONO
        v->step_r = (v->target_r - v->gain_r) >> TICK_SHIFT;
#endif
        v->width_step = (uint32_t)((int32_t)(width_target - v->width) >> TICK_SHIFT);
    } else {
        v->step_l = (v->target_l - v->gain_l) / (int32_t)frames;
#if !JIM_SUB_MONO
        v->step_r = (v->target_r - v->gain_r) / (int32_t)frames;
#endif
        v->width_step = (uint32_t)((int32_t)(width_target - v->width) / (int32_t)frames);
    }
}

/* At each tick boundary: snap ramps to their targets, then plan the next tick. */
static void control_tick(sub_state *s)
{
    jim_voices_tick(&s->shared);
    for (size_t i = 0; i < VOICES; i++) {
        voice *v = &s->voices[i];
        if (!v->active) {
            continue;
        }
        v->gain_l = v->target_l;
#if !JIM_SUB_MONO
        v->gain_r = v->target_r;
#endif
        if (!s->shared.voice[i].active && v->gain_l == 0) {
            v->active = false; /* released to silence, and the ramp has landed */
            continue;
        }
        voice_control(s, v, TICK);
    }
}

/* A new note on voice `slot` (the shared voice chose it): its oscillators and filter start afresh, from phases that
 * depend only on the slot, so the result doesn't depend on history. */
static void start(sub_state *s, unsigned slot)
{
    voice *v = &s->voices[slot];
    v->normed1 = v->normed2 = 0; /* norms made afresh */
    tune(s, v, &s->shared.voice[slot]);
    v->phase1 = 0;
    v->phase2 = slot << 28;
    v->lfo = slot << 28;
    v->width = 0x80000000u;
    v->filter = (jim_svf){ 0, 0 };
    v->fenv = (jim_adsr){ 0, JIM_ADSR_IDLE };
    v->gain_l = 0;
#if !JIM_SUB_MONO
    v->gain_r = 0;
#endif
    v->active = true;
}

/* What the shared voice did at an event, applied to the voices it names (`mask`). */
static void follow(sub_state *s, uint32_t mask)
{
    for (unsigned i = 0; mask; i++, mask >>= 1) {
        if (!(mask & 1u)) {
            continue;
        }
        voice *v = &s->voices[i];
        const uint32_t news = jim_voice_take(&s->shared, i);
        if (news & JIM_VOICE_STARTED) {
            start(s, i);
        }
        if (news & JIM_VOICE_TRIGGERED) {
            jim_adsr_gate_on(&v->fenv);
        }
        if (news & JIM_VOICE_RELEASED) {
            jim_adsr_gate_off(&v->fenv);
        }
        if (news & JIM_VOICE_STARTED) {
            voice_control(s, v, TICK - s->tick_pos); /* ramp in from here to the next tick */
        }
    }
    /* A new pitch at the event's frame (mono, legato, unison), not a tick later. */
    for (unsigned i = 0; i < VOICES; i++) {
        if (s->voices[i].active && s->shared.voice[i].moved) {
            tune(s, &s->voices[i], &s->shared.voice[i]);
        }
    }
}

static void handle_event(void *state, const jim_event *event)
{
    sub_state *s = state;
    switch (event->type) {
    case JIM_EVENT_NOTE_ON:
        follow(s, jim_voices_note_on(&s->shared, event->note, event->velocity));
        break;
    case JIM_EVENT_NOTE_OFF:
        follow(s, jim_voices_note_off(&s->shared, event->note));
        break;
    case JIM_EVENT_PARAM:
        set_param(s, event->param, event->value);
        break;
    case JIM_EVENT_VOICE:
        follow(s, jim_voices_set(&s->shared, event->param, event->value));
        break;
    case JIM_EVENT_BEND:
        jim_voices_bend(&s->shared, event->value);
        break;
    case JIM_EVENT_STOP:
        follow(s, jim_voices_stop(&s->shared));
        break;
    default:
        break;
    }
}

/*
 * The audio-rate voice, in three passes over at most TICK samples. One loop
 * doing everything has more live values than the Blackfin has registers, and
 * GCC spills (E8 measured 13 stack spills and 43 spill moves per sample);
 * three tight loops each fit in registers, at the price of a buffer that
 * stays in L1.
 */
static void render_voice(voice *v, q31 *restrict left, q31 *restrict right, uint32_t frames)
{
    q31 buffer[TICK];

    /* Pass 1: oscillators. */
    {
        jim_phase p1 = v->phase1, p2 = v->phase2;
        const uint32_t inc1 = v->increment1, inc2 = v->increment2;
        const jim_blep_norm n1 = v->norm1, n2 = v->norm2;
        uint32_t width = v->width;
        const uint32_t width_step = v->width_step;
#define OSC_LOOP(SAW)                                                                         \
    for (uint32_t n = 0; n < frames; n++) {                                                  \
        q31 saw = SAW(p1, inc1, n1);                                                         \
        q31 pulse = (SAW(p2, inc2, n2) >> 1) - (SAW(p2 + width, inc2, n2) >> 1);             \
        buffer[n] = (saw >> 2) + (pulse >> 2); /* +-0.5: headroom for resonance */           \
        p1 += inc1;                                                                          \
        p2 += inc2;                                                                          \
        width += width_step;                                                                 \
    }
#if JIM_SUB_BLEP4
        /* Fundamentals above 11 kHz (fewer than four samples a cycle) keep the 2-point form. */
        if (inc1 < JIM_BLEP4_MAX_INCREMENT && inc2 < JIM_BLEP4_MAX_INCREMENT) {
            OSC_LOOP(jim_blep4_saw)
        } else {
            OSC_LOOP(jim_blep_saw)
        }
#else
        OSC_LOOP(jim_blep_saw)
#endif
#undef OSC_LOOP
        v->phase1 = p1;
        v->phase2 = p2;
        v->width = width;
    }

    /* Pass 2: filter, in place. */
    {
        jim_svf filter = v->filter;
        const jim_svf_coefs coefs = v->coefs;
        for (uint32_t n = 0; n < frames; n++) {
            buffer[n] = jim_svf_lowpass(&filter, &coefs, buffer[n]);
        }
        v->filter = filter;
    }

    /* Pass 3: gain ramps, accumulated into the outputs. */
    {
        q31 gain_l = v->gain_l;
        const q31 step_l = v->step_l;
#if !JIM_SUB_MONO
        q31 gain_r = v->gain_r;
        const q31 step_r = v->step_r;
#else
        (void)right;
#endif
        for (uint32_t n = 0; n < frames; n++) {
            left[n] = q31_add_sat(left[n], q31_mul_q31(buffer[n], gain_l));
            gain_l += step_l;
#if !JIM_SUB_MONO
            right[n] = q31_add_sat(right[n], q31_mul_q31(buffer[n], gain_r));
            gain_r += step_r;
#endif
        }
        v->gain_l = gain_l;
#if !JIM_SUB_MONO
        v->gain_r = gain_r;
#endif
    }
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *left, q31 *right,
                    uint32_t frames)
{
    (void)in_left; /* a synth: no input (ADR 0007) */
    (void)in_right;
    sub_state *s = state;
    for (uint32_t n = 0; n < frames; n++) {
        left[n] = 0;
#if !JIM_SUB_MONO
        right[n] = 0;
#endif
    }
    uint32_t done = 0;
    while (done < frames) {
        uint32_t span = TICK - s->tick_pos;
        if (span > frames - done) {
            span = frames - done;
        }
        for (size_t i = 0; i < VOICES; i++) {
            if (s->voices[i].active) {
                render_voice(&s->voices[i], left + done, right + done, span);
            }
        }
        done += span;
        s->tick_pos += span;
        if (s->tick_pos == TICK) {
            s->tick_pos = 0;
            control_tick(s);
        }
    }
#if JIM_SUB_MONO
    for (uint32_t n = 0; n < frames; n++) {
        right[n] = left[n];
    }
#endif
}

/* Factory presets (the Presets lane, docs/plans/m5-presets.md): cutoff, resonance, env, detune. The shift layer's
 * values are 0 until it has parameters. */
static const jim_module_preset factory[] = {
    { "bass", { 8000, 9000, 14000, 4000 }, 0, 0 },
    { "pluck", { 6000, 14000, 26000, 6000 }, 0, 0 },
    { "pad", { 18000, 6000, 6000, 16000 }, 0, 0 },
    { "lead", { 22000, 16000, 12000, 10000 }, 0, 0 },
    { "brass", { 12000, 8000, 22000, 12000 }, 0, 0 },
    { "sweep", { 4000, 24000, 30000, 8000 }, 0, 0 },
    { "bright", { 28000, 10000, 8000, 14000 }, 0, 0 },
};

const jim_module JIM_SUB_DESCRIPTOR = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_SYNTH,
    .id = JIM_SUB_MONO ? "org.jimos.sub-mono" : JIM_SUB_BLEP4 ? "org.jimos.sub-blep4" : "org.jimos.sub",
    .name = JIM_SUB_MONO ? "sub (mono)" : JIM_SUB_BLEP4 ? "sub (blep4)" : "sub",
    .state_size = sizeof(sub_state),
    .state_align = _Alignof(sub_state),
    .flags = JIM_FLAG_VOICE,
    .params = {
        { "cutoff", 14000 },
        { "resonance", 12000 },
        { "env", 16000 },
        { "detune", 9000 },
    },
    .help = { 0 }, /* notes only: the host shows the controls (ui-kit.md) */
    .presets = factory,
    .preset_count = sizeof factory / sizeof factory[0],
    .init = init,
    .handle_event = handle_event,
    .process = process,
};
