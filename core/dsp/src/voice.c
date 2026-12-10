#include "jim/dsp/voice.h"

#include "jim/dsp/pitch.h"
#include "tables.h"

/* Off the audio path's steady state (JIM_COLD, which this layer can't include): set-up, settings changed, stop. On the
 * unit such code runs from SDRAM through the instruction cache (E95), keeping L1 for the per-tick and per-note code. */
#if defined(__GNUC__)
#define VOICE_COLD __attribute__((cold))
#else
#define VOICE_COLD
#endif

const q15 jim_voice_initial[JIM_VOICE_SETTINGS] = {
    [JIM_VOICE_ATTACK] = JIM_VOICE_INITIAL_ATTACK, [JIM_VOICE_DECAY] = JIM_VOICE_INITIAL_DECAY,
    [JIM_VOICE_SUSTAIN] = JIM_VOICE_INITIAL_SUSTAIN, [JIM_VOICE_RELEASE] = JIM_VOICE_INITIAL_RELEASE,
    [JIM_VOICE_MODE] = JIM_VOICE_INITIAL_MODE, [JIM_VOICE_GLIDE] = JIM_VOICE_INITIAL_GLIDE,
    [JIM_VOICE_DETUNE] = JIM_VOICE_INITIAL_DETUNE, [JIM_VOICE_BEND_RANGE] = JIM_VOICE_INITIAL_BEND_RANGE,
};

#define NOTE_PITCH(n) ((int32_t)(n) << JIM_VOICE_PITCH_SHIFT)
#define SNAP (1 << (JIM_VOICE_PITCH_SHIFT - 8)) /* 1/256 semitone */

VOICE_COLD int32_t jim_voice_interp(const int32_t *table, q15 v)
{
    const uint32_t u = v < 0 ? 0u : (uint32_t)v;
    const uint32_t i = u >> 8, f = u & 255u;
    const int32_t d = table[i + 1] - table[i];
    /* floor(d * f / 256) exactly: d = 256 * (d >> 8) + (d & 255) */
    return table[i] + (d >> 8) * (int32_t)f + (int32_t)(((uint32_t)d & 255u) * f >> 8);
}

/* Unison: positions -1, -1/3, +1/3, +1 (in thirds). */
static const int8_t unison_thirds[JIM_VOICE_UNISON] = { -3, -1, 1, 3 };

static void place_unison(const jim_voices *vs, jim_voice *v)
{
    if (!v->unison) {
        v->offset = 0;
        v->pan = 0;
        return;
    }
    const int32_t thirds = unison_thirds[v->unison - 1];
    const int32_t magnitude = thirds < 0 ? -thirds : thirds;
    const int32_t spread = vs->setting[JIM_VOICE_DETUNE] < 0 ? 0 : vs->setting[JIM_VOICE_DETUNE];
    /* x / 3 as a multiply: 21846 / 65536 = 1/3 + 2^-17, exact enough and the same everywhere; on magnitudes, so the
     * left and right voices mirror each other exactly */
    const int32_t offset = (vs->detune * magnitude * 21846) >> 16;
    const int32_t pan = (Q15_MAX * magnitude * 21846 >> 16) * spread >> 15;
    v->offset = thirds < 0 ? -offset : offset;
    v->pan = (q15)(thirds < 0 ? -pan : pan);
}

static void update_increment(const jim_voices *vs, jim_voice *v)
{
    const int32_t at = (v->pitch + v->offset + vs->bend) >> (JIM_VOICE_PITCH_SHIFT - 8);
    if (at != v->at) {
        v->at = at;
        v->increment = jim_pitch_increment(at);
        v->moved = 1;
    }
}

static void gate_on(jim_voice *v)
{
    jim_adsr_gate_on(&v->amp);
    v->news |= JIM_VOICE_TRIGGERED;
}

static void gate_off(jim_voice *v)
{
    if (v->held || v->amp.stage != JIM_ADSR_IDLE) {
        jim_adsr_gate_off(&v->amp);
        v->news |= JIM_VOICE_RELEASED;
    }
    v->held = 0;
}

/* A voice set to a note: from silence (or stolen) it starts afresh, else it keeps its level and phase. */
static void sound(jim_voices *vs, jim_voice *v, uint8_t note, q15 velocity, int fresh)
{
    const int32_t target = NOTE_PITCH(note);
    if (fresh) {
        v->amp = (jim_adsr){ 0, JIM_ADSR_IDLE };
        v->pitch = vs->glide && vs->last_pitch >= 0 ? vs->last_pitch : target;
        v->news |= JIM_VOICE_STARTED;
    } else if (!vs->glide) {
        v->pitch = target;
    }
    v->target = target;
    v->note = note;
    v->velocity = velocity;
    v->held = 1;
    v->active = 1;
    v->age = vs->next_age++;
    update_increment(vs, v);
}

static uint32_t news_mask(const jim_voices *vs)
{
    uint32_t mask = 0;
    for (unsigned i = 0; i < JIM_VOICES; i++) {
        mask |= vs->voice[i].news ? 1u << i : 0u;
    }
    return mask;
}

VOICE_COLD void jim_voices_init(jim_voices *vs)
{
    *vs = (jim_voices){ .last_pitch = -1 };
    for (unsigned i = 0; i < JIM_VOICES; i++) {
        vs->voice[i].at = -1;
    }
    for (unsigned s = 0; s < JIM_VOICE_SETTINGS; s++) {
        jim_voices_set(vs, s, jim_voice_initial[s]);
    }
}

VOICE_COLD uint32_t jim_voices_stop(jim_voices *vs)
{
    for (unsigned i = 0; i < JIM_VOICES; i++) {
        gate_off(&vs->voice[i]);
    }
    vs->depth = 0;
    return news_mask(vs);
}

VOICE_COLD uint32_t jim_voices_set(jim_voices *vs, unsigned setting, q15 value)
{
    const int32_t v = value < 0 ? 0 : value;
    if (setting >= JIM_VOICE_SETTINGS) {
        return 0;
    }
    vs->setting[setting] = (q15)v;
    switch (setting) {
    case JIM_VOICE_ATTACK: vs->shape.attack_step = jim_voice_interp(jim_voice_attack_table, (q15)v); break;
    case JIM_VOICE_DECAY: vs->shape.decay_coef = jim_voice_interp(jim_voice_fall_table, (q15)v); break;
    case JIM_VOICE_SUSTAIN: vs->shape.sustain = q15_to_q31((q15)v); break;
    case JIM_VOICE_RELEASE: vs->shape.release_coef = jim_voice_interp(jim_voice_fall_table, (q15)v); break;
    case JIM_VOICE_MODE: {
        const uint8_t mode = (uint8_t)((v * (JIM_VOICE_MODES - 1) + Q15_MAX / 2) / Q15_MAX);
        if (mode != vs->mode) {
            jim_voices_stop(vs); /* the voices change roles: let them all go (a unison voice keeps its place) */
            vs->mode = mode;
        }
        break;
    }
    case JIM_VOICE_GLIDE: vs->glide = v ? jim_voice_interp(jim_voice_glide_table, (q15)v) : 0; break;
    case JIM_VOICE_DETUNE:
        vs->detune = v; /* Q15 of 50 cents is Q16 of a semitone */
        for (unsigned i = 0; i < JIM_VOICES; i++) {
            if (vs->voice[i].unison) {
                place_unison(vs, &vs->voice[i]);
            }
        }
        break;
    case JIM_VOICE_BEND_RANGE:
        vs->bend_range = ((v * 24 + Q15_MAX / 2) / Q15_MAX) << JIM_VOICE_PITCH_SHIFT;
        break;
    default: break;
    }
    return news_mask(vs);
}

VOICE_COLD uint32_t jim_voices_follow(jim_voices *vs, const q15 *settings)
{
    uint32_t news = 0;
    for (unsigned s = 0; s < JIM_VOICE_SETTINGS; s++) {
        if (settings[s] != vs->setting[s]) {
            news = jim_voices_set(vs, s, settings[s]);
        }
    }
    return news;
}

void jim_voices_bend(jim_voices *vs, q15 position)
{
    const int32_t p = position < -Q15_MAX ? -Q15_MAX : position;
    /* p * range: |p| < 2^15, range >> 8 <= 24 * 256, so the product fits; >> 15 then << 8 */
    vs->bend_target = (p * (vs->bend_range >> 8)) >> 7;
}

static uint32_t poly_on(jim_voices *vs, uint8_t note, q15 velocity)
{
    jim_voice *pick = 0;
    int fresh = 1;
    for (unsigned i = 0; i < JIM_VOICES && !pick; i++) { /* its own voice, releasing */
        jim_voice *v = &vs->voice[i];
        if (v->active && !v->held && v->note == note) {
            pick = v;
            fresh = 0;
        }
    }
    for (unsigned i = 0; i < JIM_VOICES && !pick; i++) { /* a free one */
        if (!vs->voice[i].active) {
            pick = &vs->voice[i];
        }
    }
    for (unsigned pass = 0; pass < 2 && !pick; pass++) { /* the oldest released one, else the oldest */
        for (unsigned i = 0; i < JIM_VOICES; i++) {
            jim_voice *v = &vs->voice[i];
            if ((pass || !v->held) && (!pick || v->age < pick->age)) {
                pick = v;
            }
        }
    }
    pick->unison = 0;
    place_unison(vs, pick);
    sound(vs, pick, note, velocity, fresh);
    gate_on(pick);
    return news_mask(vs);
}

static unsigned mono_voices(const jim_voices *vs)
{
    return vs->mode == JIM_VOICE_UNISON_MODE ? JIM_VOICE_UNISON : 1u;
}

/* Mono, legato, unison: the stack's top sounds on the first mono_voices() voices. */
static void play_top(jim_voices *vs, q15 velocity, int retrigger)
{
    const uint8_t note = vs->stack[vs->depth - 1];
    for (unsigned i = 0; i < mono_voices(vs); i++) {
        jim_voice *v = &vs->voice[i];
        const int fresh = !v->active;
        v->unison = vs->mode == JIM_VOICE_UNISON_MODE ? (uint8_t)(i + 1) : 0u;
        place_unison(vs, v);
        sound(vs, v, note, velocity, fresh);
        if (retrigger || fresh) {
            gate_on(v);
        }
    }
}

uint32_t jim_voices_note_on(jim_voices *vs, uint8_t note, uint8_t velocity)
{
    note &= 0x7Fu;
    const q15 vel = (q15)((velocity > 127 ? 127 : velocity) * 258); /* 127: 32766 */
    uint32_t mask;
    if (vs->mode == JIM_VOICE_POLY) {
        mask = poly_on(vs, note, vel);
    } else {
        const int was_held = vs->depth > 0;
        unsigned w = 0;
        for (unsigned r = 0; r < vs->depth; r++) { /* the note moves to the top */
            if (vs->stack[r] != note) {
                vs->stack[w++] = vs->stack[r];
            }
        }
        vs->depth = (uint8_t)w;
        if (vs->depth == JIM_VOICE_STACK) { /* full: the oldest goes */
            for (unsigned r = 1; r < JIM_VOICE_STACK; r++) {
                vs->stack[r - 1] = vs->stack[r];
            }
            vs->depth--;
        }
        vs->stack[vs->depth++] = note;
        play_top(vs, vel, !(vs->mode == JIM_VOICE_LEGATO && was_held));
        mask = news_mask(vs);
    }
    vs->last_pitch = NOTE_PITCH(note);
    return mask;
}

uint32_t jim_voices_note_off(jim_voices *vs, uint8_t note)
{
    note &= 0x7Fu;
    if (vs->mode == JIM_VOICE_POLY) {
        for (unsigned i = 0; i < JIM_VOICES; i++) {
            jim_voice *v = &vs->voice[i];
            if (v->held && v->note == note) {
                gate_off(v);
            }
        }
        return news_mask(vs);
    }
    int top = vs->depth && vs->stack[vs->depth - 1] == note;
    unsigned w = 0;
    for (unsigned r = 0; r < vs->depth; r++) {
        if (vs->stack[r] != note) {
            vs->stack[w++] = vs->stack[r];
        }
    }
    vs->depth = (uint8_t)w;
    if (top) {
        if (vs->depth) { /* back to the newest note still held */
            play_top(vs, vs->voice[0].velocity, vs->mode != JIM_VOICE_LEGATO);
        } else {
            for (unsigned i = 0; i < mono_voices(vs); i++) {
                gate_off(&vs->voice[i]);
            }
        }
    }
    return news_mask(vs);
}

void jim_voices_tick(jim_voices *vs)
{
    const int32_t d = vs->bend_target - vs->bend;
    vs->bend = d > -16 && d < 16 ? vs->bend_target : vs->bend + (d >> 4);
}

void jim_voice_retune(jim_voices *vs, jim_voice *v)
{
    const int32_t d = v->target - v->pitch;
    if (d) {
        const int32_t distance = d < 0 ? -d : d;
        if (!vs->glide || distance <= SNAP) {
            v->pitch = v->target;
        } else {
            int32_t step = q31_mul_q31(distance, vs->glide);
            step = step < JIM_VOICE_GLIDE_MIN_STEP ? JIM_VOICE_GLIDE_MIN_STEP : step;
            v->pitch += d < 0 ? -step : step;
        }
    }
    update_increment(vs, v);
}

/* 2^x for x in Q16 (x < 2^20), Q16: a cubic for the fraction (within 0.02 %), for showing values only. */
static VOICE_COLD uint32_t exp2_q16_shown(uint32_t x)
{
    const uint32_t f = x & 0xFFFFu;
    uint32_t p = 5157u;
    p = 14820u + (p * f >> 16);
    p = 45559u + (p * f >> 16);
    p = 65536u + (p * f >> 16);
    return p << (x >> 16);
}

/* base * ratio^(v / Q15_MAX), with log2(ratio) in Q16. */
static VOICE_COLD uint32_t knob_time_us(uint32_t base_us, uint32_t log2_ratio_q16, q15 value)
{
    const uint32_t v = value < 0 ? 0u : (uint32_t)value;
    const uint32_t x = (v * (log2_ratio_q16 >> 8) / Q15_MAX) << 8;
    const uint32_t e = exp2_q16_shown(x & 0xFFFFu);
    return (base_us * (e >> 4) >> 12) << (x >> 16);
}

VOICE_COLD uint32_t jim_voice_shown(unsigned setting, q15 value)
{
    const uint32_t v = value < 0 ? 0u : (uint32_t)value;
    switch (setting) {
    case JIM_VOICE_ATTACK: return knob_time_us(1000u, 870824u, value);   /* 1 ms x 10^4 */
    case JIM_VOICE_DECAY:
    case JIM_VOICE_RELEASE: return knob_time_us(5000u, 718654u, value);  /* 5 ms x 2000 */
    case JIM_VOICE_SUSTAIN: return (v * 1000u + Q15_MAX / 2) / Q15_MAX;
    case JIM_VOICE_MODE: return (v * (JIM_VOICE_MODES - 1) + Q15_MAX / 2) / Q15_MAX;
    case JIM_VOICE_GLIDE: return v ? knob_time_us(5000u, 566484u, value) : 0u; /* 5 ms x 400 */
    case JIM_VOICE_DETUNE: return (v * 500u + Q15_MAX / 2) / Q15_MAX;
    case JIM_VOICE_BEND_RANGE: return (v * 24u + Q15_MAX / 2) / Q15_MAX;
    default: return 0;
    }
}
