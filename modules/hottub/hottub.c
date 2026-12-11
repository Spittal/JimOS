/*
 * Hot Tub: an analogue-model synth for pads, with a lo-fi control.
 *
 * Per voice:
 *   - three saws, the second and third detuned up and down from the first (faded in with the detune, so at none they
 *     aren't computed), and a square an octave below (sub);
 *   - the voice's level (the shared voice's amp envelope and velocity), before the filter, so the filter hears the
 *     note die away;
 *   - a four-pole ladder low-pass: four one-pole stages in a row, the last one's output fed back to the input (the
 *     resonance), the input through a soft clip (warm saturation, and the loop can't run away). Its own envelope moves
 *     the cutoff, slow when swell is up; the cutoff follows the keyboard half way. A ladder thins the low end as the
 *     resonance rises; half of that is made up after it.
 * Lo-fi, one knob: each voice's pitch drifts by itself, slowly, and the whole instrument wavers (wow), up to about 40
 * and 12 cents; past a twentieth, the output loses bits (16 down to 7) and is held for longer than a sample (down to
 * about a sixth of the rate), the grit of a cheap old sampler.
 *
 * Parameters: cutoff, resonance, detune, lo-fi; with shift: env (how far the filter envelope opens the cutoff), drive
 * (into the ladder's clip), sub, swell (the filter envelope's attack and decay, short to long).
 * Eight voices; the shared voice (jim/dsp/voice.h; the expression service) plays them: the amp envelope, play mode, glide,
 * unison and bend are the host's voice bank (T2).
 *
 * The ladder, a sample: with x the input, g the stages' coefficient, k the feedback,
 *     u = soft_clip(drive x - k y4)   (its small-signal gain 0.75)
 *     y1 += g (u - y1),  y2 += g (y1 - y2),  y3 += g (y2 - y3),  y4 += g (y3 - y4)
 * g from the cutoff's frequency f: w = 2 pi f / 44100, g = w / (1 + w) (one division a tick); the feedback is the last
 * sample's y4 (a sample's delay round the loop). The loop is computed at an eighth of its scale so no sum overflows,
 * and brought back up into the clip with two saturating doublings, as Gears' grind.
 *
 * Control rate as Gears: every TICK frames on an absolute grid the envelopes, pitches, drift and filter are updated and
 * each gain ramps linearly to the next tick's; the output doesn't depend on how the host splits blocks.
 */
#include "jim/engines/hottub.h"

#include <stdbool.h>
#include <stddef.h>

#include "jim/dsp/env.h"
#include "jim/dsp/osc_blep.h"
#include "jim/dsp/osc_sine.h"
#include "jim/dsp/pitch.h"
#include "jim/dsp/voice.h"
#include "jim/gfx.h"
#include "jim/ui.h"
#include "screen.h"

#define VOICES JIM_VOICES
#define TICK JIM_VOICE_TICK
#define TICK_SHIFT 5
#define VOICE_GAIN ((q15)18000) /* 0.55 a voice: the ladder passes about a third of the oscillators */
#define HALF_CYCLE 0x80000000u
#define DETUNE_PER_STEP 573     /* 30 cents at Q15_MAX: 2^(30/1200) - 1 in Q15 */
#define DETUNE_RAMP 8           /* the second and third saws at full by an eighth of the detune */
#define DRIFT_CENTS_Q15 767     /* 40 cents: 2^(40/1200) - 1 in Q15 */
#define WOW_CENTS_Q15 230       /* 12 cents */
#define WOW_STEP 1712532u       /* 0.55 Hz a tick: 2^32 * 0.55 / 1378.125 */
#define DRIFT_EPOCH 700u        /* ticks a drift target holds: about half a second */
#define CRUSH_FROM 1638         /* lo-fi below a twentieth: no crushing */

enum { PARAM_CUTOFF, PARAM_RESONANCE, PARAM_DETUNE, PARAM_LOFI, PARAM_ENV, PARAM_DRIVE, PARAM_SUB, PARAM_SWELL };

/* The filter envelope from swell, in nine steps (TICK = 32 at 44.1 kHz, 1378.125 ticks a second): attack 5 ms to 3 s,
 * step (2^31 - 1) / (t * 1378.125); decay tau 0.25 to 4 s and release tau 0.2 to 2.4 s, exp(-1 / (tau * 1378.125))
 * * 2^31. */
static const int32_t attack_table[9] = { 311652956, 140088454, 62969963, 28305089, 12723179,
                                         5719087,   2570738,   1155550,  519422 };
static const int32_t decay_table[9] = { 2141259626, 2143080729, 2144369379, 2145281059, 2145925948,
                                        2146382071, 2146704657, 2146932789, 2147094117 };
static const int32_t release_table[9] = { 2139706441, 2141780216, 2143301564, 2144417395, 2145235664,
                                          2145835651, 2146275547, 2146598047, 2146834469 };

typedef struct voice {
    /* Audio rate. */
    jim_phase p1, p2, p3, psub;
    uint32_t inc1, inc2, inc3;
    jim_blep_norm norm;     /* the first saw's (the detuned ones within 2 % of it: close enough) */
    uint32_t normed;
    q31 y1, y2, y3, y4;     /* the ladder's stages */
    q31 g, k;               /* its coefficient and feedback (an eighth of it, Q31) */
    q31 level, level_step, level_target; /* the amp envelope times the velocity times the drive (a quarter), ramped */
    q31 gain_l, gain_r;     /* the place in the stereo field, the voice's gain and the ladder's make-up in them */
    /* Control rate. */
    jim_adsr fenv;
    int32_t drift;          /* the voice's own drift now, Q15 of its depth */
    bool active;
} voice;

typedef struct hottub_state {
    voice voices[VOICES];
    jim_voices shared;
    jim_expression_reader style; /* the channel's expression, the core's (T2): read, E283 */
    uint32_t tick_pos;
    uint32_t ticks;         /* ticks since init: the drift's epochs */
    int32_t cutoff;         /* 1/256 semitone */
    int32_t env_amount;     /* 1/256 semitone at the envelope's top */
    q31 k;                  /* the feedback, an eighth of it, Q31 */
    q31 comp;               /* make-up for the ladder's lost low end, Q31: the voice's out is y4 (0.5 + comp) */
    q15 drive;              /* a quarter of the drive into the clip (1..4) */
    int32_t detune;         /* Q15 of DETUNE_PER_STEP's ratio */
    q15 level23, sub;
    jim_adsr_shape fshape;
    /* Lo-fi. */
    q15 lofi;
    int32_t drift_depth, wow_depth; /* Q15 of the increment at full drift and wow */
    uint32_t wow_phase;
    bool crush;
    uint32_t hold_step, hold_acc;   /* the sample-and-hold's rate (2^32: every sample) */
    uint32_t keep;                  /* the bits kept: a mask */
    q31 round_half;
    q31 held_l, held_r;
    q31 dc_x[2], dc_y[2];   /* the offset taken out of the output: each side's last input and output */
    /* The screen's. */
    q15 param[JIM_PARAM_COUNT];
    hottub_view *view;      /* in big memory: the state stays in the synth's fast share; null: none */
    q31 centre[TICK]; /* E200: process()'s mono sum, here and not on the stack (the audio interrupt's, 4 KB) */
    jim_voices_expression expression; /* E326: the notes' own bend, pressure and timbre (per-note expression) */
} hottub_state;

static int32_t lerp9(const int32_t *table, int32_t v)
{
    const int32_t at = v * 8, i = at >> 15 >= 8 ? 7 : at >> 15, f = at - (i << 15);
    const int32_t d = table[i + 1] - table[i];
    return table[i] + (d >> 15) * f + (((d & 32767) * f) >> 15);
}

static void set_lofi(hottub_state *s, int32_t v)
{
    s->lofi = (q15)v;
    s->drift_depth = (v * DRIFT_CENTS_Q15) >> 15;
    s->wow_depth = (v * WOW_CENTS_Q15) >> 15;
    s->crush = v >= CRUSH_FROM;
    const int32_t t = s->crush ? ((v - CRUSH_FROM) * 32767) / (32767 - CRUSH_FROM) : 0; /* 0..1 past the start */
    const uint32_t bits = 16u - (uint32_t)((t * 9) >> 15);                             /* 16 .. 7 */
    s->keep = ~((1u << (32u - bits)) - 1u);
    s->round_half = (q31)(1u << (31u - bits));
    const uint32_t every_q8 = 256u + (uint32_t)((t * 5 * 256) >> 15);                  /* a sample in 1 .. 6 */
    s->hold_step = (0xFFFFFFFFu / every_q8) << 8;
}

static void set_param(hottub_state *s, uint8_t index, q15 value)
{
    const int32_t v = value < 0 ? 0 : value;
    if (index < JIM_PARAM_COUNT) {
        s->param[index] = (q15)v;
    }
    switch (index) {
    case PARAM_CUTOFF: s->cutoff = (24 << 8) + ((v * 25600) >> 15); break; /* notes 24 .. 124 */
    case PARAM_RESONANCE: {
        /* k up to 4.3 (where the loop rings by itself), an eighth of it, with the clip's 0.75 gain: k / 6 */
        s->k = (q31)((uint32_t)v * 46988u); /* 0 .. 0.717, Q31 */
        /* a ladder's low end falls to 1 / (1 + 0.75 k); a third of that made up: 1 + 0.25 k, at half scale 0.5 plus the
         * eighth */
        s->comp = s->k;
        break;
    }
    case PARAM_DETUNE:
        s->detune = (v * DETUNE_PER_STEP) >> 15;
        s->level23 = (q15)(v * DETUNE_RAMP > Q15_MAX ? Q15_MAX : v * DETUNE_RAMP);
        break;
    case PARAM_LOFI: set_lofi(s, v); break;
    case PARAM_ENV: s->env_amount = (v * (48 << 8)) >> 15; break; /* 0 .. 48 semitones */
    case PARAM_DRIVE: s->drive = (q15)(8192 + ((v * 3) >> 2)); break; /* 1 .. 4, a quarter */
    case PARAM_SUB: s->sub = (q15)v; break;
    case PARAM_SWELL:
        s->fshape.attack_step = lerp9(attack_table, v);
        s->fshape.decay_coef = lerp9(decay_table, v);
        s->fshape.release_coef = lerp9(release_table, v);
        break;
    default: break;
    }
}

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    hottub_state *s = state;
    if (config && config->bulk && config->bulk_bytes >= sizeof(hottub_view)) {
        s->view = config->bulk;
    }
    s->fshape.sustain = 858993459; /* 0.4 */
    for (uint8_t i = 0; i < JIM_PARAM_COUNT; i++) {
        set_param(s, i, jim_engine_hottub.params[i].initial);
    }
    jim_voices_init(&s->shared);
    jim_voices_expressive(&s->shared, &s->expression); /* E326 */
    jim_expression_open(&s->style, config ? config->expression : 0);
}

static uint32_t hash(uint32_t x)
{
    x *= 0x9E3779B1u;
    x ^= x >> 15;
    x *= 0x85EBCA77u;
    x ^= x >> 13;
    return x;
}

/* The ladder's coefficient for a cutoff pitch: w = 2 pi f / fs from the pitch's phase increment (f / fs is it over
 * 2^32), then w / (1 + w), Q31. */
static q31 ladder_g(int32_t pitch)
{
    const uint32_t inc = jim_pitch_increment(pitch);
    const uint32_t w = ((inc >> 12) * 6434u) >> 2;          /* Q28: inc pi / 8 = 2 pi inc / 2^32, times 2^28 */
    const uint32_t g16 = w / ((268435456u + w) >> 16);     /* Q16, below 1 */
    return (q31)((g16 > 65535u ? 65535u : g16) << 15);
}

/* The three saws' increments from the voice's pitch now, the drift and the wow on it. */
static void tune(hottub_state *s, voice *v, jim_voice *shared, int32_t wobble)
{
    const uint32_t base = shared->increment;
    const uint32_t inc = base + (uint32_t)((int32_t)(base >> 15) * wobble);
    v->inc1 = inc;
    v->inc2 = inc + (inc >> 15) * (uint32_t)s->detune;
    v->inc3 = inc - (inc >> 15) * (uint32_t)s->detune;
    const uint32_t moved = inc > v->normed ? inc - v->normed : v->normed - inc;
    if (moved > v->normed >> 6) {
        v->norm = jim_blep_norm_for(inc);
        v->normed = inc;
    }
    shared->moved = 0;
}

/* The voice's wobble now, Q15 of its increment: its own drift and the instrument's wow, at the lo-fi's depth. */
static int32_t wobble_of(const hottub_state *s, const voice *v)
{
    return ((v->drift * s->drift_depth) >> 15) + ((jim_sine_q15_at(s->wow_phase) * s->wow_depth) >> 15);
}

/* `timbre`: the notes' timbre (E326) is heard: a constant where it is called, so the steady path (no note expressed)
 * has no test of it a voice, only control_tick's one a tick. */
static inline __attribute__((always_inline)) void voice_control_as(hottub_state *s, voice *v, uint32_t frames,
                                                                   int timbre)
{
    const unsigned slot = (unsigned)(v - s->voices);
    jim_voice *shared = &s->shared.voice[slot];
    const q31 amp = jim_voice_tick(&s->shared, slot);
    const q31 fenv = jim_adsr_tick(&v->fenv, &s->fshape);
    /* the drift: towards a new random place every half second or so, each voice in its own time */
    const uint32_t epoch = (s->ticks + slot * 263u) / DRIFT_EPOCH;
    const int32_t target = (int32_t)(hash(epoch * 8u + slot + 1u) >> 16) - 32768;
    v->drift += (target - v->drift) >> 9;
    tune(s, v, shared, wobble_of(s, v));
    int32_t pitch = s->cutoff + ((s->env_amount * (fenv >> 16)) >> 15) + ((int32_t)shared->note - 60) * 128;
    if (timbre) { /* E326: a note's timbre (MPE's controller 74) opens its */
        pitch += ((int32_t)s->expression.note[slot].timbre - 64) * 96; /* ladder, 24 semitones either way */
    }
    v->g = ladder_g(pitch);
    /* less feedback as the cutoff rises: the loop's delay would ring it louder there */
    v->k = s->k - q31_mul_q31(s->k, v->g >> 1);
    v->level_target = q31_mul_q15(q31_mul_q15(amp, shared->velocity), s->drive); /* the drive in the level: one product */
    const jim_phase pan = (uint32_t)(shared->pan + 32768) << 14; /* centred but in unison */
    const q31 gain_l = q31_mul_q15((q31)jim_sine_q15_at(pan + 0x40000000u) << 16, VOICE_GAIN);
    const q31 gain_r = q31_mul_q15((q31)jim_sine_q15_at(pan) << 16, VOICE_GAIN);
    /* the make-up (half scale out of the ladder, then the low end): 0.5 + comp, in the gains (at most 0.67) */
    v->gain_l = (gain_l >> 1) + q31_mul_q31(gain_l, s->comp);
    v->gain_r = (gain_r >> 1) + q31_mul_q31(gain_r, s->comp);
    v->level_step = frames == TICK ? (v->level_target - v->level) >> TICK_SHIFT
                                   : (v->level_target - v->level) / (int32_t)frames;
}

/* The ladder's stages are quiet once below about -80 dB: a released voice stops only then, so its tail can't click. */
#define SETTLED (1 << 17)

/* The two kinds of control tick (E326). The compiler inlines the plain one into the tick: 1700 cycles a block fewer
 * with eight voices than before (the simulator's count), where gears' is faster kept out of line. */
static void voice_control(hottub_state *s, voice *v, uint32_t frames)
{
    voice_control_as(s, v, frames, 0);
}
static void voice_control_timbre(hottub_state *s, voice *v, uint32_t frames)
{
    voice_control_as(s, v, frames, 1);
}

static inline __attribute__((always_inline)) void control_voices(hottub_state *s, int timbre)
{
    for (size_t i = 0; i < VOICES; i++) {
        voice *v = &s->voices[i];
        if (!v->active) {
            continue;
        }
        v->level = v->level_target;
        if (!s->shared.voice[i].active && v->level == 0 && v->y4 < SETTLED && v->y4 > -SETTLED) {
            v->active = false;
            continue;
        }
        if (timbre) {
            voice_control_timbre(s, v, TICK);
        } else {
            voice_control(s, v, TICK);
        }
    }
}

static void follow(hottub_state *s, uint32_t mask);

static void control_tick(hottub_state *s)
{
    const uint32_t started = jim_voices_tick(&s->shared);
    if (__builtin_expect(started != 0u, 0)) {
        follow(s, started); /* E349: a stolen voice's note, started after its fade */
    }
    s->ticks++;
    s->wow_phase += WOW_STEP;
    if (__builtin_expect(s->shared.expressed != 0, 0)) { /* a note has its own expression: its timbre heard */
        control_voices(s, 1);
    } else {
        control_voices(s, 0);
    }
}

static void start(hottub_state *s, unsigned slot)
{
    voice *v = &s->voices[slot];
    v->normed = 0;
    v->p1 = 0;
    v->p2 = slot << 28;
    v->p3 = (slot << 28) + 0x55555555u;
    v->psub = 0;
    v->y1 = v->y2 = v->y3 = v->y4 = 0;
    v->fenv = (jim_adsr){ 0, JIM_ADSR_IDLE };
    v->drift = (int32_t)(hash(s->ticks / DRIFT_EPOCH * 8u + slot + 1u) >> 16) - 32768; /* already somewhere */
    v->level = 0;
    v->active = true;
}

static void follow(hottub_state *s, uint32_t mask)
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
            voice_control_timbre(s, v, TICK - s->tick_pos);
        }
    }
    for (unsigned i = 0; i < VOICES; i++) {
        if (s->voices[i].active && s->shared.voice[i].moved) {
            tune(s, &s->voices[i], &s->shared.voice[i], wobble_of(s, &s->voices[i]));
        }
    }
}

/* The channel's expression (T2), as the core has it now (the expression service, jim/module.h): taken
 * when its serial moved. A call of its own, so handle_event() carries only the check. */
static __attribute__((noinline)) void restyle(hottub_state *s)
{
    follow(s, JIM_EXPRESSION_FOLLOW(&s->shared, s->style.state));
}

static void handle_event(void *state, const jim_event *event)
{
    hottub_state *s = state;
    if (jim_expression_changed(&s->style)) {
        restyle(s);
    }
    switch (event->type) {
    case JIM_EVENT_NOTE_ON:
        follow(s, jim_voices_note_on_id(&s->shared, event->note, event->velocity, JIM_NOTE_ID(event)));
        break;
    case JIM_EVENT_NOTE_OFF: follow(s, jim_voices_note_off_id(&s->shared, event->note, JIM_NOTE_ID(event))); break;
    case JIM_EVENT_PARAM: set_param(s, event->param, event->value); break;
    case JIM_EVENT_EXPRESSION: /* a note's own bend and pressure (E314, E326): the shared voices play both */
        jim_voices_express(&s->shared, event->velocity, event->note, event->param, event->value);
        follow(s, 0);
        break;
    case JIM_EVENT_BEND: jim_voices_bend(&s->shared, event->value); break;
    case JIM_EVENT_STOP: follow(s, jim_voices_stop(&s->shared)); break;
    default: break;
    }
}

static void render_voice(const hottub_state *s, voice *v, q31 *restrict centre, q31 *restrict left, q31 *restrict right,
                         uint32_t frames)
{
    q31 buffer[TICK];
    /* Pass 1: the saws, each a quarter of full scale; the detuned pair when they sound; the sub when it does. */
    {
        jim_phase p1 = v->p1, p2 = v->p2, p3 = v->p3;
        const uint32_t i1 = v->inc1, i2 = v->inc2, i3 = v->inc3;
        const jim_blep_norm n = v->norm;
        const q15 level23 = s->level23;
        if (level23 > 0) {
            for (uint32_t i = 0; i < frames; i++, p1 += i1, p2 += i2, p3 += i3) {
                const q31 pair = (jim_blep_saw(p2, i2, n) >> 2) + (jim_blep_saw(p3, i3, n) >> 2);
                buffer[i] = (jim_blep_saw(p1, i1, n) >> 2) + q31_mul_q15(pair, level23);
            }
        } else {
            for (uint32_t i = 0; i < frames; i++, p1 += i1) {
                buffer[i] = jim_blep_saw(p1, i1, n) >> 2;
            }
            p2 += i2 * frames; /* silent, but in step: no jump when they fade in */
            p3 += i3 * frames;
        }
        v->p1 = p1;
        v->p2 = p2;
        v->p3 = p3;
        jim_phase ps = v->psub;
        const uint32_t is = i1 >> 1;
        if (s->sub > 0 && n.shift > 0) {
            const jim_blep_norm ns = { n.shift - 1u, n.recip }; /* half the increment: the same reciprocal */
            const q15 sub = s->sub;
            for (uint32_t i = 0; i < frames; i++, ps += is) {
                const q31 square = (jim_blep_saw(ps, is, ns) >> 3) - (jim_blep_saw(ps + HALF_CYCLE, is, ns) >> 3);
                buffer[i] = q31_add_sat(buffer[i], q31_mul_q15(square, sub));
            }
        } else {
            ps += is * frames;
        }
        v->psub = ps;
    }
    /* Pass 2: the level (ramped, the drive in it) and the ladder, in place. Its own loop: with the panning in it there
     * are more live values than the Blackfin has registers (E8). */
    {
        q31 y1 = v->y1, y2 = v->y2, y3 = v->y3, y4 = v->y4;
        const q31 g = v->g, k = v->k;
        q31 level = v->level;
        const q31 step = v->level_step;
        for (uint32_t n = 0; n < frames; n++, level += step) {
            /* an eighth of (drive x - k y4), times four, into the clip: 0.75 (drive x - k y4) for small signals */
            q31 u = q31_sub_sat(q31_mul_q31(buffer[n], level) >> 1, q31_mul_q31(y4, k));
            u = q31_add_sat(u, u);
            u = q31_add_sat(u, u);
            u = q31_soft_clip(u);
            y1 = q31_add_sat(y1, q31_mul_q31(g, q31_sub_sat(u, y1)));
            y2 = q31_add_sat(y2, q31_mul_q31(g, q31_sub_sat(y1, y2)));
            y3 = q31_add_sat(y3, q31_mul_q31(g, q31_sub_sat(y2, y3)));
            y4 = q31_add_sat(y4, q31_mul_q31(g, q31_sub_sat(y3, y4)));
            buffer[n] = y4;
        }
        v->y1 = y1;
        v->y2 = y2;
        v->y3 = y3;
        v->y4 = y4;
        v->level = level;
    }
    /* Pass 3: into the output. A voice in the centre (all but unison's) goes into `centre`, added to both sides once
     * for every voice there: one product a sample, not two. */
    {
        const q31 gain_l = v->gain_l, gain_r = v->gain_r;
        if (gain_l == gain_r) {
            for (uint32_t n = 0; n < frames; n++) {
                centre[n] = q31_add_sat(centre[n], q31_mul_q31(buffer[n], gain_l));
            }
        } else {
            for (uint32_t n = 0; n < frames; n++) {
                left[n] = q31_add_sat(left[n], q31_mul_q31(buffer[n], gain_l));
                right[n] = q31_add_sat(right[n], q31_mul_q31(buffer[n], gain_r));
            }
        }
    }
}

/* Lo-fi's grit on the output: held for longer than a sample, fewer bits. */
static void crush(hottub_state *s, q31 *left, q31 *right, uint32_t frames)
{
    uint32_t acc = s->hold_acc;
    const uint32_t step = s->hold_step, keep = s->keep;
    const q31 half = s->round_half;
    q31 hl = s->held_l, hr = s->held_r;
    for (uint32_t n = 0; n < frames; n++) {
        acc += step;
        if (acc < step) { /* the hold's clock ticked: a new sample */
            hl = (q31)((uint32_t)q31_add_sat(left[n], half) & keep);
            hr = (q31)((uint32_t)q31_add_sat(right[n], half) & keep);
        }
        left[n] = hl;
        right[n] = hr;
    }
    s->hold_acc = acc;
    s->held_l = hl;
    s->held_r = hr;
}

/* log2 of x in Q8 (Gears' E178). */
static uint32_t log2_q8(uint32_t x)
{
    if (x < 2u) {
        return 0;
    }
    uint32_t e = 0;
    while (x >> (e + 1u)) {
        e++;
    }
    const uint32_t frac = e >= 8u ? (x >> (e - 8u)) & 255u : (x << (8u - e)) & 255u;
    return (e << 8) + frac;
}

static int32_t loudness(int32_t heard_x)
{
    const int32_t loud = (((int32_t)log2_q8((uint32_t)(heard_x >> 8)) - 1541) * 51) >> 8;
    return loud < 0 ? 0 : loud > 256 ? 256 : loud;
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *left, q31 *right, uint32_t frames)
{
    (void)in_left; /* a synth: no input (ADR 0007) */
    (void)in_right;
    hottub_state *s = state;
    if (jim_expression_changed(&s->style)) {
        /* the settings only (a shallow call: process()'s stack is counted): what a change leaves for the voices (a
         * play mode changed lets them all go, a unison voice moved) is theirs at the next control tick, and the news
         * is still there for the next event's follow() */
        (void)JIM_EXPRESSION_FOLLOW(&s->shared, s->style.state);
    }
    for (uint32_t n = 0; n < frames; n++) {
        left[n] = 0;
        right[n] = 0;
    }
    uint32_t done = 0;
    while (done < frames) {
        uint32_t span = TICK - s->tick_pos;
        span = span > frames - done ? frames - done : span;
        q31 *const centre = s->centre;
        for (uint32_t n = 0; n < span; n++) {
            centre[n] = 0;
        }
        for (size_t i = 0; i < VOICES; i++) {
            if (s->voices[i].active) {
                render_voice(s, &s->voices[i], centre, left + done, right + done, span);
            }
        }
        for (uint32_t n = 0; n < span; n++) {
            left[done + n] = q31_add_sat(left[done + n], centre[n]);
            right[done + n] = q31_add_sat(right[done + n], centre[n]);
        }
        done += span;
        s->tick_pos += span;
        if (s->tick_pos == TICK) {
            s->tick_pos = 0;
            control_tick(s);
        }
    }
    if (s->crush) {
        crush(s, left, right, frames);
    }
    /* Any offset (the crush rounds, the clip and the sub needn't sum to nothing over a short while) taken out by a
     * one-pole high-pass, y = x - x1 + y1 - y1 / 2^9, its corner about 14 Hz. */
    for (int side = 0; side < 2; side++) {
        q31 *out = side ? right : left;
        q31 x1 = s->dc_x[side], y1 = s->dc_y[side];
        for (uint32_t n = 0; n < frames; n++) {
            const q31 x = out[n];
            y1 = q31_add_sat(q31_sub_sat(x, x1), y1 - (y1 >> 9));
            x1 = x;
            out[n] = y1;
        }
        s->dc_x[side] = x1;
        s->dc_y[side] = y1;
    }
    /* What is heard, for the screen (docs/drawing.md, style 8): the level smoothed over about 0.2 s. */
    hottub_view *view = s->view;
    if (view && frames) {
        uint32_t sum = 0;
        for (uint32_t n = 0; n < frames; n++) {
            const int32_t mono = (left[n] >> 1) + (right[n] >> 1);
            sum += (uint32_t)((mono < 0 ? -mono : mono) >> 16);
        }
        const int32_t level = (int32_t)(sum / frames), k = (int32_t)frames * 7;
        view->heard_x += ((((level << 8) - view->heard_x) >> 4) * k) >> 12;
        view->clock += frames;
    }
}

/* ---- The screen (screen.c draws it). ---- */

/* Before each frame: the steam rises and the ripples go out by the time heard since the last
 * (docs/drawing.md, speed 7), as fast as it is loud; still when silent. */
static JIM_COLD void idle(void *state)
{
    hottub_state *s = state;
    hottub_view *view = s->view;
    if (!view) {
        return;
    }
    uint32_t dt = view->clock - view->seen;
    view->seen = view->clock;
    dt = dt > 4410u ? 4410u : dt;
    const uint32_t loud = (uint32_t)loudness(view->heard_x);
    if (!loud) {
        return;
    }
    view->rise += dt * (64u + loud) / 8u;      /* Q8 frames, 0.25 .. 1.25 of time */
}

/* The cat's breath (E371; the owner: "almost like it's breathing. This motion should be very subtle"): how far he is
 * lifted, in sixteenths of a pixel, 0..16, a sine every 4 s of the frames heard. The drawing's own steps are the
 * motion's: eight a second. */
#define BREATH_FRAMES 176400u
static JIM_COLD int breath_at(uint32_t clock)
{
    const uint32_t turn = (clock % BREATH_FRAMES) * 24347u; /* 2^32 / BREATH_FRAMES */
    return ((32768 + jim_sine_table[turn >> JIM_SINE_INDEX_SHIFT]) * 16 + 32768) >> 16;
}

static JIM_COLD void draw(const void *state, const struct jim_canvas *canvas)
{
    const hottub_state *s = state;
    const hottub_view *view = s->view;
    const int32_t loud = view ? loudness(view->heard_x) : 0;
    const hottub_picture p = {
        .cutoff = s->param[PARAM_CUTOFF],
        .resonance = s->param[PARAM_RESONANCE],
        .detune = s->param[PARAM_DETUNE],
        .lofi = s->lofi,
        .loud = loud,
        .rise = view ? view->rise : 0,
        .breath = view ? breath_at(view->clock) : 0,
    };
    hottub_draw_picture(&p, canvas);
    const jim_rect a = jim_ui_safe();
    jim_ui_note("hottub.bubbling", loud > 0 ? "yes" : "no", a.x0, a.y0, a.x1 - a.x0, HOTTUB_ART_ROWS - a.y0);
}

static JIM_COLD int animating(const void *state)
{
    const hottub_state *s = state;
    for (size_t i = 0; i < VOICES; i++) {
        if (s->voices[i].active) {
            return 1;
        }
    }
    if (s->view && (s->view->heard_x >> 8) > 32) {
        return 1;
    }
    /* At rest only his breath moves: a frame when it has just taken a step (in the last 60 ms), eight a second,
     * not 42 of the same picture. */
    return s->view && breath_at(s->view->clock) != breath_at(s->view->clock - 2646u);
}

static const char *const notes[JIM_HELP_LINES] = {
    "detuned saws, a ladder filter",
    "lo-fi: drift, wow and grit",
};

const jim_module jim_engine_hottub = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_SYNTH,
    .id = "org.jimos.hottub",
    .name = "hottub",
    .state_size = sizeof(hottub_state),
    .state_align = _Alignof(hottub_state),
    .bulk_size = sizeof(hottub_view), /* the screen's view: the state stays at the synth's share */
    .params = {
        { "cutoff", 13000 },
        { "resonance", 9000 },
        { "detune", 11000 },
        { "lo-fi", 0 },
        { "env", 9000 },
        { "drive", 6000 },
        { "sub", 0 },
        { "swell", 18000 },
    },
    .help = { notes[0], notes[1] },
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .draw = draw,
    .animating = animating,
    .idle = idle,
};
