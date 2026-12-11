/*
 * Toad: a formant synth (docs/plans/engine-series.md). A source (the vocal folds: a pulse, a saw or noise) through three
 * band-pass filters in parallel, the formants, whose places make a vowel.
 *
 * Parameters (the plan's, the owner 2026-12-06): vowel, murk, buzz, size; with shift: talk, glide, source, vibrato.
 *   vowel    u, o, a, e, i across the knob: the formants' pitches and levels interpolated from a table
 *   murk     breath noise in the source, and wider formants (up to four times their bandwidth)
 *   buzz     roughness: each pitch cycle a little off in pitch (up to 4 %) and level (up to half), and above half way
 *            every other cycle quieter (a croak an octave down)
 *   size     every formant moved together, an octave down (a big toad) to an octave up (a little one); not the pitch
 *   talk     the vowel stepped through a pattern by itself, 0.5 .. 8 steps a second; off at 0
 *   glide    how the vowel moves to a new one: 5 ms .. 0.5 s
 *   source   pulse (a quarter wide) to saw to noise
 *   vibrato  5.5 Hz, up to a semitone either way
 *
 * Eight voices, the shared voice (the expression service): amp envelope, play modes, glide of the pitch, unison and bend. A
 * formant's band-pass output peaks at 1/k (k = 1/Q, the SVF's damping), so each is scaled by its k times its level:
 * a formant's peak is its level, whatever its width. Control rate as Gears (TICK frames, an absolute grid).
 * Prototype (the owner: rapid): no presets, the standard screen.
 */
#include "jim/engines/toad.h"

#include <stdbool.h>
#include <stddef.h>

#include "jim/dsp/osc_blep.h"
#include "jim/dsp/osc_sine.h"
#include "jim/dsp/svf.h"
#include "jim/dsp/voice.h"
#include "jim/gfx.h"
#include "jim/ui.h"
#include "screen.h"

#define VOICES JIM_VOICES
#define TICK JIM_VOICE_TICK
#define TICK_SHIFT 5
#define VOICE_GAIN ((q15)16384) /* 0.5 a voice: the formants pass a part of the source */
#define FORMANTS 3
#define VOWELS 5
#define QUARTER 0x40000000u

enum { PARAM_VOWEL, PARAM_MURK, PARAM_BUZZ, PARAM_SIZE, PARAM_TALK, PARAM_GLIDE, PARAM_SOURCE, PARAM_VIBRATO };

/* The vowels' formants (an adult's, Peterson and Barney's averages, rounded): pitch in 1/256 semitone (MIDI 69 * 256
 * is 440 Hz) and level, Q15. u 300/870/2240 Hz, o 450/800/2830, a 730/1090/2440, e 530/1840/2480, i 270/2290/3010. */
static const int32_t vowel_pitch[VOWELS][FORMANTS] = {
    { 15967, 20685, 24877 }, { 17764, 20314, 25913 }, { 19908, 21684, 25256 },
    { 18489, 24005, 25328 }, { 15500, 24975, 26186 },
};
static const int32_t vowel_level[VOWELS][FORMANTS] = {
    { 32767, 14745, 3932 }, { 32767, 19660, 4915 }, { 32767, 22937, 8192 },
    { 32767, 16384, 9830 }, { 32767, 11468, 9830 },
};
/* Each formant's damping k = 1/Q at no murk, Q28: Q 8, 12, 16. */
static const q31 formant_k[FORMANTS] = { 33554432, 22369621, 16777216 };
/* Talk's steps, in vowels from the knob's (wrapping round the five). */
static const int8_t talk_steps[8] = { 0, 2, 4, 1, 3, 0, 4, 2 };

typedef struct voice {
    jim_phase phase;
    uint32_t increment; /* the voice's now (vibrato in it), and this cycle's (buzz in it) */
    uint32_t cycle_inc;
    q15 cycle_level;    /* buzz: this cycle's level */
    bool odd;           /* every other cycle (buzz's croak) */
    jim_blep_norm norm;
    uint32_t normed;
    uint32_t rng;
    int32_t vowel;      /* where it is, Q16 vowels (0 .. 4), gliding to the target */
    jim_svf filter[FORMANTS];
    jim_svf_coefs coefs[FORMANTS];
    q31 scale[FORMANTS]; /* k times the level: the formant's peak */
    q31 level, level_step, level_target;
    q31 gain_l, gain_r;
    bool active;
} voice;

typedef struct toad_state {
    voice voices[VOICES];
    jim_voices shared;
    jim_expression_reader style; /* the channel's expression, the core's (T2): read, E283 */
    uint32_t tick_pos;
    int32_t vowel;       /* the knob's, Q16 vowels */
    q15 murk, buzz;
    int32_t size;        /* the formants' shift, 1/256 semitone */
    uint32_t talk_step;  /* a tick's advance of talk's phase; 0: off */
    uint32_t talk_phase;
    uint8_t talk_at;     /* its place in talk_steps */
    q15 glide;           /* the vowel's move a tick, Q15 of the way */
    q15 source;
    q15 vibrato;
    uint32_t vibrato_phase;
    toad_view *view;     /* the screen's, in big memory (screen.h); null: none */
    jim_voices_expression expression; /* E326: the notes' own bend, pressure and timbre (per-note expression) */
} toad_state;

#define VIBRATO_STEP 5495811u /* 5.5 Hz a tick: 2^32 * 5.5 / 1378.125 */

static uint32_t random_next(uint32_t *x)
{
    uint32_t v = *x;
    v ^= v << 13;
    v ^= v >> 17;
    v ^= v << 5;
    *x = v;
    return v;
}

static q15 random_signed(uint32_t *x)
{
    return (q15)((int32_t)(random_next(x) >> 16) - 32768);
}

/* 2^(-7 t) of `top` over t = v / Q15_MAX, a line between whole steps. */
static int32_t falling(int32_t top, int32_t v)
{
    const int32_t at = v * 7, i = at >> 15, f = at & 0x7FFF;
    const int32_t a = top >> i, b = top >> (i + 1);
    return a - (((a - b) * f) >> 15);
}

static void set_param(toad_state *s, uint8_t index, q15 value)
{
    const int32_t v = value < 0 ? 0 : value;
    switch (index) {
    case PARAM_VOWEL: s->vowel = v * 8; break; /* Q16 vowels, 0 .. 4 */
    case PARAM_MURK: s->murk = (q15)v; break;
    case PARAM_BUZZ: s->buzz = (q15)v; break;
    case PARAM_SIZE: s->size = ((v - 16384) * 3072) / 16384; break; /* +-12 semitones */
    case PARAM_TALK:
        if (!v) {
            s->talk_step = 0;
            break;
        }
        { /* 0.5 .. 8 steps a second, 16^t; a tick's share of a step (2^32): 1558329 at 0.5 a second */
            const int32_t t4 = v * 4, i = t4 >> 15 > 3 ? 3 : t4 >> 15, f = t4 - (i << 15) > 32767 ? 32767 : t4 - (i << 15);
            const uint32_t a = 1558329u << i, b = a << 1;
            s->talk_step = a + ((b - a) >> 15) * (uint32_t)f;
        }
        break;
    case PARAM_GLIDE: s->glide = (q15)falling(14174, v); break; /* a tick takes 0.43 of the way .. 1/300 (0.2 s) */
    case PARAM_SOURCE: s->source = (q15)v; break;
    case PARAM_VIBRATO: s->vibrato = (q15)v; break;
    default: break;
    }
}

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    toad_state *s = state;
    if (config && config->bulk && config->bulk_bytes >= sizeof(toad_view)) {
        s->view = config->bulk;
    }
    for (uint8_t i = 0; i < JIM_PARAM_COUNT; i++) {
        set_param(s, i, jim_engine_toad.params[i].initial);
    }
    jim_voices_init(&s->shared);
    jim_voices_expressive(&s->shared, &s->expression); /* E326 */
    jim_expression_open(&s->style, config ? config->expression : 0);
}

/* The vowel the voices head for now: the knob's, and talk's step from it. */
static int32_t target_vowel(const toad_state *s)
{
    int32_t v = s->vowel;
    if (s->talk_step) {
        v += talk_steps[s->talk_at] * 65536;
        v -= v > 4 * 65536 ? 5 * 65536 : 0;
        v = v < 0 ? 0 : v > 4 * 65536 ? 4 * 65536 : v;
    }
    return v;
}

static void voice_control(toad_state *s, voice *v, uint32_t frames)
{
    const unsigned slot = (unsigned)(v - s->voices);
    jim_voice *shared = &s->shared.voice[slot];
    const q31 amp = jim_voice_tick(&s->shared, slot);
    shared->moved = 0;
    /* Pitch: the voice's, vibrato on it (up to 6 % either way: a semitone). */
    const int32_t wobble = (jim_sine_q15_at(s->vibrato_phase) * s->vibrato) >> 15;
    v->increment = shared->increment + (shared->increment >> 15) * (uint32_t)((wobble * 3932) >> 15);
    if (v->normed == 0 || (v->increment > v->normed ? v->increment - v->normed : v->normed - v->increment) >
                              v->normed >> 6) {
        v->norm = jim_blep_norm_for(v->increment);
        v->normed = v->increment;
    }
    /* The vowel, gliding; its formants. */
    v->vowel += (((target_vowel(s) - v->vowel) >> 4) * s->glide) >> 11;
    const int32_t i = v->vowel >> 16 >= 4 ? 3 : v->vowel >> 16, f = (v->vowel - (i << 16)) >> 1; /* Q15 */
    const int32_t widen = 32768 + 3 * s->murk; /* 1 .. 4, Q15 */
    for (unsigned k = 0; k < FORMANTS; k++) {
        const int32_t pitch = vowel_pitch[i][k] + (((vowel_pitch[i + 1][k] - vowel_pitch[i][k]) * f) >> 15) + s->size;
        const int32_t level = vowel_level[i][k] + (((vowel_level[i + 1][k] - vowel_level[i][k]) * f) >> 15);
        const q31 damping = (q31)(((uint32_t)formant_k[k] >> 15) * (uint32_t)widen);
        v->coefs[k] = jim_svf_design(pitch, damping);
        v->scale[k] = q31_mul_q15(damping << 3, (q15)level); /* k (Q31) times the level */
    }
    v->level_target = q31_mul_q15(amp, shared->velocity);
    /* every note in the centre (the owner, 2026-12-07), unison's voices in their spread (jim_voice's pan: 0 but
     * unison) */
    const jim_phase phase = (uint32_t)(shared->pan + 32768) << 14;
    v->gain_l = q31_mul_q15((q31)jim_sine_q15_at(phase + 0x40000000u) << 16, VOICE_GAIN);
    v->gain_r = q31_mul_q15((q31)jim_sine_q15_at(phase) << 16, VOICE_GAIN);
    v->level_step = frames == TICK ? (v->level_target - v->level) >> TICK_SHIFT
                                   : (v->level_target - v->level) / (int32_t)frames;
}

static void follow(toad_state *s, uint32_t mask);

static void control_tick(toad_state *s)
{
    const uint32_t started = jim_voices_tick(&s->shared);
    if (__builtin_expect(started != 0u, 0)) {
        follow(s, started); /* E349: a stolen voice's note, started after its fade */
    }
    s->vibrato_phase += VIBRATO_STEP;
    if (s->talk_step) {
        const uint32_t next = s->talk_phase + s->talk_step;
        if (next < s->talk_phase) {
            s->talk_at = (uint8_t)((s->talk_at + 1u) & 7u);
        }
        s->talk_phase = next;
    }
    for (size_t i = 0; i < VOICES; i++) {
        voice *v = &s->voices[i];
        if (!v->active) {
            continue;
        }
        v->level = v->level_target;
        if (!s->shared.voice[i].active && v->level == 0) {
            v->active = false;
            continue;
        }
        voice_control(s, v, TICK);
    }
}

static void start(toad_state *s, unsigned slot)
{
    voice *v = &s->voices[slot];
    v->phase = 0;
    v->normed = 0;
    v->rng = 0x9E3779B9u * (slot + 1u);
    v->vowel = target_vowel(s); /* a new note starts on the vowel, not gliding from the last */
    for (unsigned k = 0; k < FORMANTS; k++) {
        v->filter[k] = (jim_svf){ 0, 0 };
    }
    v->cycle_level = Q15_MAX;
    v->odd = false;
    v->level = 0;
    v->active = true;
}

static void follow(toad_state *s, uint32_t mask)
{
    for (unsigned i = 0; mask; i++, mask >>= 1) {
        if ((mask & 1u) && (jim_voice_take(&s->shared, i) & JIM_VOICE_STARTED)) {
            start(s, i);
            voice_control(s, &s->voices[i], TICK - s->tick_pos);
            s->voices[i].cycle_inc = s->voices[i].increment;
        }
    }
}

/* The channel's expression (T2), as the core has it now (the expression service, jim/module.h): taken
 * when its serial moved. A call of its own, so handle_event() carries only the check. */
static __attribute__((noinline)) void restyle(toad_state *s)
{
    follow(s, JIM_EXPRESSION_FOLLOW(&s->shared, s->style.state));
}

static void handle_event(void *state, const jim_event *event)
{
    toad_state *s = state;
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

/* One voice: the source (buzz on each cycle), breath, the three formants summed, its level, its place. */
static void render_voice(const toad_state *s, voice *v, q31 *restrict left, q31 *restrict right, uint32_t frames)
{
    const q15 source = s->source, buzz = s->buzz, breath = (q15)(s->murk >> 1);
    const q15 pulse_to_saw = (q15)(source < 16384 ? source * 2 : Q15_MAX);
    const q15 saw_to_noise = (q15)(source < 16384 ? 0 : (source - 16384) * 2);
    jim_phase phase = v->phase;
    uint32_t inc = v->cycle_inc, rng = v->rng;
    q15 cycle_level = v->cycle_level;
    bool odd = v->odd;
    const jim_blep_norm norm = v->norm;
    jim_svf f0 = v->filter[0], f1 = v->filter[1], f2 = v->filter[2];
    const jim_svf_coefs c0 = v->coefs[0], c1 = v->coefs[1], c2 = v->coefs[2];
    const q31 s0 = v->scale[0], s1 = v->scale[1], s2 = v->scale[2];
    q31 level = v->level;
    const q31 lstep = v->level_step, gl = v->gain_l, gr = v->gain_r;
    for (uint32_t n = 0; n < frames; n++, level += lstep) {
        /* The folds: pulse to saw to noise. */
        const q31 saw = jim_blep_saw(phase, inc, norm) >> 1;
        const q31 pulse = saw - (jim_blep_saw(phase + QUARTER, inc, norm) >> 1);
        const q31 noise = (q31)random_next(&rng) >> 2;
        q31 x = pulse + q31_mul_q15(saw - pulse, pulse_to_saw);
        x += q31_mul_q15(noise - x, saw_to_noise);
        x = q31_mul_q15(x, cycle_level);
        x += q31_mul_q15(noise, breath); /* murk's breath */
        /* A new cycle: buzz picks its pitch and level. */
        const jim_phase next = phase + inc;
        if (next < phase) {
            odd = !odd;
            const int32_t jitter = (random_signed(&rng) * buzz) >> 15;
            inc = v->increment + (v->increment >> 15) * (uint32_t)((jitter * 1311) >> 15); /* up to 4 % */
            int32_t lvl = Q15_MAX - (((int32_t)(random_next(&rng) >> 18) * buzz) >> 15); /* down to a half */
            if (odd && buzz > 16384) {
                lvl = (lvl * (Q15_MAX - (buzz - 16384) * 2 * 6 / 10)) >> 15; /* the croak: every other cycle quieter */
            }
            cycle_level = (q15)lvl;
        }
        phase = next;
        /* The formants, each at its level. */
        q31 y = q31_mul_q31(jim_svf_step(&f0, &c0, x).band, s0);
        y = q31_add_sat(y, q31_mul_q31(jim_svf_step(&f1, &c1, x).band, s1));
        y = q31_add_sat(y, q31_mul_q31(jim_svf_step(&f2, &c2, x).band, s2));
        y = q31_mul_q31(y, level);
        left[n] = q31_add_sat(left[n], q31_mul_q31(y, gl));
        right[n] = q31_add_sat(right[n], q31_mul_q31(y, gr));
    }
    v->phase = phase;
    v->cycle_inc = inc;
    v->rng = rng;
    v->cycle_level = cycle_level;
    v->odd = odd;
    v->filter[0] = f0;
    v->filter[1] = f1;
    v->filter[2] = f2;
    v->level = level;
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

/* What is heard, for the screen (docs/drawing.md, style 8): the output's level, and the vowel the loudest voice sings,
 * smoothed over about 0.2 s; the flies' clock runs 0.6 .. 2.2 times as fast as it gets louder. */
static void follow_sound(toad_state *s, const q31 *left, const q31 *right, uint32_t frames)
{
    toad_view *view = s->view;
    uint32_t sum = 0;
    for (uint32_t n = 0; n < frames; n++) {
        const int32_t mono = (left[n] >> 1) + (right[n] >> 1);
        sum += (uint32_t)((mono < 0 ? -mono : mono) >> 16);
    }
    int32_t vowel = view->vowel_x >> 8;
    q31 loudest = 0;
    for (size_t i = 0; i < VOICES; i++) {
        if (s->voices[i].active && s->voices[i].level > loudest) {
            loudest = s->voices[i].level;
            vowel = s->voices[i].vowel;
        }
    }
    if (!loudest) {
        vowel = target_vowel(s); /* silent: the mouth takes the knob's vowel */
    }
    const int32_t level = (int32_t)(sum / frames), k = (int32_t)frames * 7;
    view->heard_x += ((((level << 8) - view->heard_x) >> 4) * k) >> 12;
    view->vowel_x += ((((vowel << 8) - view->vowel_x) >> 6) * k) >> 10; /* Q16 vowels, 8 bits more (up to 2^26) */
    int32_t loud = (((int32_t)log2_q8((uint32_t)(view->heard_x >> 8)) - 1541) * 51) >> 8;
    loud = loud < 0 ? 0 : loud > 256 ? 256 : loud;
    view->flies += frames * (154u + (uint32_t)((loud * 410) >> 8)); /* Q8: 0.6 .. 2.2 */
    view->clock += frames;
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *left, q31 *right, uint32_t frames)
{
    (void)in_left;
    (void)in_right;
    toad_state *s = state;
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
        for (size_t i = 0; i < VOICES; i++) {
            if (s->voices[i].active) {
                render_voice(s, &s->voices[i], left + done, right + done, span);
            }
        }
        done += span;
        s->tick_pos += span;
        if (s->tick_pos == TICK) {
            s->tick_pos = 0;
            control_tick(s);
        }
    }
    if (s->view && frames) {
        follow_sound(s, left, right, frames);
    }
}

/* ---- The screen (screen.c draws it). ---- */

static JIM_COLD void draw(const void *state, const struct jim_canvas *canvas)
{
    const toad_state *s = state;
    const toad_view *view = s->view;
    int32_t loud = view ? (((int32_t)log2_q8((uint32_t)(view->heard_x >> 8)) - 1541) * 51) >> 8 : 0;
    loud = loud < 0 ? 0 : loud > 256 ? 256 : loud;
    const toad_picture p = {
        .vowel = view ? view->vowel_x >> 8 : s->vowel,
        .murk = s->murk,
        .buzz = s->buzz,
        .size = (q15)((s->size * 16384) / 3072 + 16384 > Q15_MAX ? Q15_MAX : (s->size * 16384) / 3072 + 16384),
        .loud = loud,
        .clock = view ? view->clock : 0,
        .flies = view ? view->flies : 0,
    };
    toad_draw_picture(&p, canvas);
    const jim_rect a = jim_ui_safe();
    jim_ui_note("toad.singing", loud > 0 ? "yes" : "no", a.x0, a.y0, a.x1 - a.x0, 136 - a.y0);
}

/* Redrawn while it sounds, and while the sound dies away (the mouth closes, the throat settles). */
static JIM_COLD int animating(const void *state)
{
    const toad_state *s = state;
    for (size_t i = 0; i < VOICES; i++) {
        if (s->voices[i].active) {
            return 1;
        }
    }
    return s->view && (s->view->heard_x >> 8) > 32;
}

static const char *const notes[JIM_HELP_LINES] = {
    "a voice through its vowels",
    "size: big toad or little",
};

const jim_module jim_engine_toad = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_SYNTH,
    .id = "org.jimos.toad",
    .name = "toad",
    .state_size = sizeof(toad_state),
    .state_align = _Alignof(toad_state),
    .bulk_size = sizeof(toad_view), /* the screen's view: the state is at the synth's share */
    .params = {
        { "vowel", 16384 },
        { "murk", 4915 },
        { "buzz", 6554 },
        { "size", 16384 },
        { "talk", 0 },
        { "glide", 9830 },
        { "source", 0 },
        { "vibrato", 0 },
    },
    .help = { notes[0], notes[1] },
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .draw = draw,
    .animating = animating,
};
