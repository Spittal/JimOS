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

JIM_SLOW_RODATA const q15 jim_voice_initial[JIM_VOICE_SETTINGS] = {
    [JIM_VOICE_OWN_0] = JIM_CURVE_INITIAL_RISE, [JIM_VOICE_OWN_1] = JIM_CURVE_INITIAL_FALL,
    [JIM_VOICE_OWN_2] = JIM_CURVE_INITIAL_LEVEL, [JIM_VOICE_OWN_3] = JIM_CURVE_INITIAL_END,
    [JIM_VOICE_MODE] = JIM_VOICE_INITIAL_MODE, [JIM_VOICE_GLIDE] = JIM_VOICE_INITIAL_GLIDE,
    [JIM_VOICE_DETUNE] = JIM_VOICE_INITIAL_DETUNE, [JIM_VOICE_BEND_RANGE] = JIM_VOICE_INITIAL_BEND_RANGE,
    [JIM_VOICE_PRIORITY] = 0, [JIM_VOICE_GLIDE_WHEN] = 0, [JIM_VOICE_GLIDE_KIND] = 0,
    [JIM_VOICE_VELOCITY] = Q15_MAX, [JIM_VOICE_VELOCITY_TIME] = JIM_VOICE_CENTRE,
    [JIM_VOICE_KEY_LEVEL] = JIM_VOICE_CENTRE, [JIM_VOICE_KEY_TIME] = JIM_VOICE_CENTRE,
    [JIM_VOICE_COUNT] = Q15_MAX,
};

#define NOTE_PITCH(n) ((int32_t)(n) << JIM_VOICE_PITCH_SHIFT)
#define SNAP (1 << (JIM_VOICE_PITCH_SHIFT - 8)) /* 1/256 semitone */
#define FULL (127 * 258)                         /* a voice's velocity at 127 */

/* A choice of n at i * Q15_MAX / (n - 1): the nearest. */
static uint32_t choice(int32_t v, uint32_t n)
{
    return ((uint32_t)v * (n - 1u) + Q15_MAX / 2u) / Q15_MAX;
}

/* Unison: positions in thirds of the detune, for two, three and four voices. */
JIM_SLOW_RODATA static const int8_t unison_thirds[JIM_VOICE_UNISON - 1u][JIM_VOICE_UNISON] = {
    { -3, 3, 0, 0 }, { -3, 0, 3, 0 }, { -3, -1, 1, 3 }
};

static unsigned mono_voices(const jim_voices *vs)
{
    return vs->mode != JIM_VOICE_UNISON_MODE ? 1u : vs->count < JIM_VOICE_UNISON ? vs->count : JIM_VOICE_UNISON;
}

static void place_unison(const jim_voices *vs, jim_voice *v)
{
    if (!v->unison) {
        v->offset = 0;
        v->pan = 0;
        return;
    }
    const int32_t thirds = unison_thirds[mono_voices(vs) - 2u][v->unison - 1];
    const int32_t magnitude = thirds < 0 ? -thirds : thirds;
    const int32_t spread = JIM_VOICE_SET(vs, JIM_VOICE_DETUNE);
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

/* Velocity and key tracking, for a note whose settings aren't the defaults (vs->shaped): the voice's level factor
 * and its curve's speed. Octaves in Q16 throughout; 2^x by jim_curve_exp2_q16. */
static VOICE_COLD __attribute__((noinline)) int32_t shaped_level(const jim_voices *vs, int32_t note, int32_t struck)
{
    const int32_t amount = JIM_VOICE_SET(vs, JIM_VOICE_VELOCITY);
    const int32_t key = JIM_VOICE_SET(vs, JIM_VOICE_KEY_LEVEL) - JIM_VOICE_CENTRE;
    /* amount + (amount >> 14) is 32768 at Q15_MAX: the note's own velocity exactly */
    int32_t level = FULL - (((FULL - struck * 258) * (amount + (amount >> 14))) >> 15);
    if (key) {
        int32_t e = key * 4 * (note - 60) / 12; /* 6 dB an octave at the ends of the setting */
        e = e < -(8 << 16) ? -(8 << 16) : e > (4 << 16) ? (4 << 16) : e;
        const uint32_t gain = jim_curve_exp2_q16((uint32_t)(e + (8 << 16))) >> 12; /* 2^e, 4096 for 1 */
        const uint32_t scaled = ((uint32_t)level * gain) >> 12;
        level = scaled > (uint32_t)FULL ? FULL : (int32_t)scaled;
    }
    return level;
}

static VOICE_COLD __attribute__((noinline)) uint32_t shaped_speed(const jim_voices *vs, int32_t note, int32_t struck)
{
    const int32_t velocity = JIM_VOICE_SET(vs, JIM_VOICE_VELOCITY_TIME) - JIM_VOICE_CENTRE;
    const int32_t key = JIM_VOICE_SET(vs, JIM_VOICE_KEY_TIME) - JIM_VOICE_CENTRE;
    int32_t e = 0;
    if (velocity) {
        e -= velocity * 8 * (127 - struck) / 127; /* two octaves slower at velocity 0, the setting at its top */
    }
    if (key) {
        e += key * 4 * (note - 60) / 12; /* an octave faster an octave up */
    }
    return jim_curve_speed_for(e);
}

static void gate_on(const jim_voices *vs, jim_voice *v)
{
    jim_curve_gate_on(&v->amp, vs->shaped ? shaped_speed(vs, v->note, v->struck) : JIM_CURVE_SPEED_ONE);
    v->news |= JIM_VOICE_TRIGGERED;
}

static void gate_off(const jim_voices *vs, jim_voice *v)
{
    if (v->held || !jim_curve_silent(&v->amp)) {
        jim_curve_gate_off(&v->amp, &vs->curve);
        v->news |= JIM_VOICE_RELEASED;
    }
    v->held = 0;
}

/* A note's tuning, Q16 semitones: its class's offset and the reference, tenths of a cent, to the nearest 1/256
 * semitone (halves away from zero). */
static VOICE_COLD __attribute__((noinline)) int32_t tuned_by(const jim_tuning *t, uint32_t note)
{
    const int32_t tenths = t->offset[note - 12u * ((note * 43u) >> 9)] + t->reference; /* note / 12 for 0..127 */
    const int32_t steps = ((tenths < 0 ? -tenths : tenths) * 256 + 500) / 1000;
    return (tenths < 0 ? -steps : steps) * SNAP;
}

/* A note's pitch: equal-tempered, plus its class's tuning. */
static int32_t note_pitch(const jim_voices *vs, uint32_t note)
{
    int32_t pitch = NOTE_PITCH(note);
    if (vs->tuned) {
        pitch += tuned_by(vs->tuning, note);
    }
    return pitch;
}

/* A voice set to a note: from silence (or stolen) it starts afresh, else it keeps its level and phase. `glide`:
 * whether this note glides to its pitch. */
static void sound(jim_voices *vs, jim_voice *v, uint8_t note, uint8_t struck, int fresh, int glide)
{
    const int32_t target = note_pitch(vs, note);
    if (fresh) {
        v->amp = (jim_curve_at){ 0 };
        v->pitch = glide && vs->last_pitch >= 0 ? vs->last_pitch : target;
        v->news |= JIM_VOICE_STARTED;
    } else if (!glide) {
        v->pitch = target;
    }
    v->target = target;
    v->note = note;
    v->struck = struck;
    v->velocity = (q15)(vs->shaped ? shaped_level(vs, note, struck) : struck * 258); /* 127: 32766 */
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
    *vs = (jim_voices){ .last_pitch = -1, .count = JIM_VOICES };
    for (unsigned i = 0; i < JIM_VOICES; i++) {
        vs->voice[i].at = -1;
    }
    jim_curve_play_classic(&vs->curve, jim_voice_initial[JIM_VOICE_OWN_0], jim_voice_initial[JIM_VOICE_OWN_1],
                           jim_voice_initial[JIM_VOICE_OWN_2], jim_voice_initial[JIM_VOICE_OWN_3]);
    for (unsigned s = 0; s < JIM_VOICE_SETTINGS; s++) {
        jim_voices_set(vs, s, jim_voice_initial[s]);
    }
}

/* Inline: a setting's change is on process()'s stack (jim_voices_follow), which is counted. */
JIM_INLINE void stop_all(jim_voices *vs)
{
    for (unsigned i = 0; i < JIM_VOICES; i++) {
        gate_off(vs, &vs->voice[i]);
    }
    vs->depth = 0;
}

VOICE_COLD uint32_t jim_voices_stop(jim_voices *vs)
{
    stop_all(vs);
    return news_mask(vs);
}

JIM_INLINE void set_glide(jim_voices *vs) /* inline: a setting's change is on init's stack, which is counted */
{
    const q15 v = JIM_VOICE_SET(vs, JIM_VOICE_GLIDE);
    if (!v) {
        vs->glide = 0;
    } else { /* a share of the distance a tick, or (constant rate) a step: an octave in the setting's time */
        vs->glide = jim_curve_knob_interp(vs->glide_rate ? jim_voice_glide_rate_table : jim_voice_glide_table, v);
    }
}

/* A setting's work is all inline in the two that do it (jim_voices_set, jim_voices_follow): jim_voices_follow is on
 * process()'s stack, which is counted, so it is one frame and a leaf below it. */
JIM_INLINE void set_mode(jim_voices *vs, uint8_t mode)
{
    if (mode != vs->mode) {
        stop_all(vs); /* the voices change roles: let them all go (a unison voice keeps its place) */
        vs->mode = mode;
    }
}

JIM_INLINE void set_detune(jim_voices *vs, int32_t v)
{
    vs->detune = v; /* Q15 of 50 cents is Q16 of a semitone */
    for (unsigned i = 0; i < JIM_VOICES; i++) {
        if (vs->voice[i].unison) {
            place_unison(vs, &vs->voice[i]);
        }
    }
}

JIM_INLINE void set_count(jim_voices *vs, uint8_t count)
{
    if (count != vs->count) {
        if (vs->mode == JIM_VOICE_UNISON_MODE) {
            stop_all(vs); /* the stack's voices change places */
        }
        for (unsigned i = count; i < JIM_VOICES; i++) {
            gate_off(vs, &vs->voice[i]);
        }
        vs->count = count;
    }
}

JIM_INLINE void set_one(jim_voices *vs, unsigned setting, q15 value)
{
    const int32_t v = value < 0 ? 0 : value;
    if (setting >= JIM_VOICE_SETTINGS || setting < JIM_VOICE_OWN) {
        return; /* the first are the play-style module's own values: nothing is played by them */
    }
    JIM_VOICE_SET(vs, setting) = (q15)v;
    switch (setting) {
    case JIM_VOICE_MODE: set_mode(vs, (uint8_t)choice(v, JIM_VOICE_MODES)); break;
    case JIM_VOICE_GLIDE: set_glide(vs); break;
    case JIM_VOICE_DETUNE: set_detune(vs, v); break;
    case JIM_VOICE_BEND_RANGE:
        vs->bend_range = ((v * 24 + Q15_MAX / 2) / Q15_MAX) << JIM_VOICE_PITCH_SHIFT;
        break;
    case JIM_VOICE_PRIORITY: vs->priority = (uint8_t)choice(v, JIM_VOICE_PRIORITIES); break;
    case JIM_VOICE_GLIDE_WHEN: vs->glide_legato = (uint8_t)choice(v, 2u); break;
    case JIM_VOICE_GLIDE_KIND:
        vs->glide_rate = (uint8_t)choice(v, 2u);
        set_glide(vs);
        break;
    case JIM_VOICE_VELOCITY:
    case JIM_VOICE_VELOCITY_TIME:
    case JIM_VOICE_KEY_LEVEL:
    case JIM_VOICE_KEY_TIME:
        vs->shaped = JIM_VOICE_SET(vs, JIM_VOICE_VELOCITY) != Q15_MAX ||
                     JIM_VOICE_SET(vs, JIM_VOICE_VELOCITY_TIME) != JIM_VOICE_CENTRE ||
                     JIM_VOICE_SET(vs, JIM_VOICE_KEY_LEVEL) != JIM_VOICE_CENTRE ||
                     JIM_VOICE_SET(vs, JIM_VOICE_KEY_TIME) != JIM_VOICE_CENTRE;
        break;
    case JIM_VOICE_COUNT: set_count(vs, (uint8_t)(choice(v, JIM_VOICES) + 1u)); break;
    default: break;
    }
}

VOICE_COLD uint32_t jim_voices_set(jim_voices *vs, unsigned setting, q15 value)
{
    set_one(vs, setting, value);
    return setting < JIM_VOICE_SETTINGS ? news_mask(vs) : 0u;
}

VOICE_COLD void jim_voices_set_curve(jim_voices *vs, const jim_curve *curve)
{
    const unsigned was_held = vs->curve.held, was_released = vs->curve.released;
    if (!jim_curve_ok(curve)) {
        return;
    }
    jim_curve_play_set(&vs->curve, curve);
    for (unsigned i = 0; i < JIM_VOICES; i++) {
        jim_curve_play_moved(&vs->voice[i].amp, &vs->curve, was_held, was_released);
    }
}

VOICE_COLD int jim_tuning_ok(const jim_tuning *t)
{
    for (unsigned i = 0; i < 12u; i++) {
        if (t->offset[i] < -JIM_TUNING_MAX || t->offset[i] > JIM_TUNING_MAX) {
            return 0;
        }
    }
    return t->reference >= -JIM_TUNING_MAX && t->reference <= JIM_TUNING_MAX && t->zero == 0;
}

VOICE_COLD void jim_voices_set_tuning(jim_voices *vs, const jim_tuning *tuning)
{
    if (tuning && !jim_tuning_ok(tuning)) {
        return;
    }
    vs->tuning = tuning;
    vs->tuned = 0;
    for (unsigned i = 0; tuning && i < 12u; i++) {
        vs->tuned |= (tuning->offset[i] + tuning->reference) != 0;
    }
}

VOICE_COLD uint32_t jim_voices_follow(jim_voices *vs, const q15 *settings, unsigned count)
{
    int changed = 0;
    for (unsigned s = JIM_VOICE_OWN; s < count && s < JIM_VOICE_SETTINGS; s++) {
        if (settings[s] != JIM_VOICE_SET(vs, s)) {
            set_one(vs, s, settings[s]);
            changed = 1;
        }
    }
    return changed ? news_mask(vs) : 0u;
}

void jim_voices_bend(jim_voices *vs, q15 position)
{
    const int32_t p = position < -Q15_MAX ? -Q15_MAX : position;
    /* p * range: |p| < 2^15, range >> 8 <= 24 * 256, so the product fits; >> 15 then << 8 */
    vs->bend_target = (p * (vs->bend_range >> 8)) >> 7;
}

static uint32_t poly_on(jim_voices *vs, uint8_t note, uint8_t struck)
{
    jim_voice *pick = 0;
    int fresh = 1;
    int glide = vs->glide != 0;
    const unsigned count = vs->count;
    if (glide && vs->glide_legato) { /* only a note played while another is held */
        glide = 0;
        for (unsigned i = 0; i < count; i++) {
            glide |= vs->voice[i].held;
        }
    }
    for (unsigned i = 0; i < count && !pick; i++) { /* its own voice, releasing */
        jim_voice *v = &vs->voice[i];
        if (v->active && !v->held && v->note == note) {
            pick = v;
            fresh = 0;
        }
    }
    for (unsigned i = 0; i < count && !pick; i++) { /* a free one */
        if (!vs->voice[i].active) {
            pick = &vs->voice[i];
        }
    }
    for (unsigned pass = 0; pass < 2 && !pick; pass++) { /* the oldest released one, else the oldest */
        for (unsigned i = 0; i < count; i++) {
            jim_voice *v = &vs->voice[i];
            if ((pass || !v->held) && (!pick || v->age < pick->age)) {
                pick = v;
            }
        }
    }
    pick->unison = 0;
    place_unison(vs, pick);
    sound(vs, pick, note, struck, fresh, glide);
    gate_on(vs, pick);
    return news_mask(vs);
}

/* Mono, legato, unison: the held note that sounds, by the note priority (the stack is in the order pressed). */
static uint8_t sounding(const jim_voices *vs)
{
    uint8_t note = vs->stack[vs->depth - 1];
    if (vs->priority != JIM_VOICE_LAST) {
        for (unsigned i = 0; i + 1u < vs->depth; i++) {
            const uint8_t n = vs->stack[i];
            if (vs->priority == JIM_VOICE_LOWEST ? n < note : n > note) {
                note = n;
            }
        }
    }
    return note;
}

/* Mono, legato, unison: `note` sounds on the first mono_voices() voices. */
static VOICE_COLD __attribute__((noinline)) void play(jim_voices *vs, uint8_t note, uint8_t struck, int retrigger,
                                                      int glide)
{
    const unsigned n = mono_voices(vs);
    for (unsigned i = 0; i < n; i++) {
        jim_voice *v = &vs->voice[i];
        const int fresh = !v->active;
        v->unison = n > 1u ? (uint8_t)(i + 1) : 0u;
        place_unison(vs, v);
        sound(vs, v, note, struck, fresh, glide);
        if (retrigger || fresh) {
            gate_on(vs, v);
        }
    }
}

uint32_t jim_voices_note_on(jim_voices *vs, uint8_t note, uint8_t velocity)
{
    note &= 0x7Fu;
    velocity = velocity > 127 ? 127 : velocity;
    uint32_t mask;
    if (vs->mode == JIM_VOICE_POLY) {
        mask = poly_on(vs, note, velocity);
    } else {
        const int was_held = vs->depth > 0;
        const unsigned before = was_held ? sounding(vs) : 0x100u;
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
        const uint8_t now = sounding(vs);
        if (vs->priority == JIM_VOICE_LAST || now != before) { /* else it is held, unheard, under the one sounding */
            play(vs, now, velocity, !(vs->mode == JIM_VOICE_LEGATO && was_held),
                 vs->glide && (!vs->glide_legato || was_held));
        }
        mask = news_mask(vs);
    }
    vs->last_pitch = note_pitch(vs, note);
    return mask;
}

uint32_t jim_voices_note_off(jim_voices *vs, uint8_t note)
{
    note &= 0x7Fu;
    if (vs->mode == JIM_VOICE_POLY) {
        for (unsigned i = 0; i < JIM_VOICES; i++) {
            jim_voice *v = &vs->voice[i];
            if (v->held && v->note == note) {
                gate_off(vs, v);
            }
        }
        return news_mask(vs);
    }
    const int heard = vs->depth && sounding(vs) == note;
    unsigned w = 0;
    for (unsigned r = 0; r < vs->depth; r++) {
        if (vs->stack[r] != note) {
            vs->stack[w++] = vs->stack[r];
        }
    }
    vs->depth = (uint8_t)w;
    if (heard) {
        if (vs->depth) { /* back to a note still held */
            play(vs, sounding(vs), vs->voice[0].struck, vs->mode != JIM_VOICE_LEGATO, vs->glide != 0);
        } else {
            for (unsigned i = 0; i < mono_voices(vs); i++) {
                gate_off(vs, &vs->voice[i]);
            }
        }
    }
    return news_mask(vs);
}

void jim_voices_tick(jim_voices *vs)
{
    jim_curve_play_tick(&vs->curve);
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
            int32_t step;
            if (vs->glide_rate) {
                step = vs->glide < distance ? vs->glide : distance;
            } else {
                step = q31_mul_q31(distance, vs->glide);
                step = step < JIM_VOICE_GLIDE_MIN_STEP ? JIM_VOICE_GLIDE_MIN_STEP : step;
            }
            v->pitch += d < 0 ? -step : step;
        }
    }
    update_increment(vs, v);
}

VOICE_COLD uint32_t jim_voice_shown(unsigned setting, q15 value)
{
    const uint32_t v = value < 0 ? 0u : (uint32_t)value;
    switch (setting) {
    case JIM_VOICE_MODE: return choice((int32_t)v, JIM_VOICE_MODES);
    case JIM_VOICE_GLIDE: return v ? jim_curve_knob_us(5000u, 566484u, value) : 0u; /* 5 ms x 400 */
    case JIM_VOICE_DETUNE: return (v * 500u + Q15_MAX / 2) / Q15_MAX;
    case JIM_VOICE_BEND_RANGE: return (v * 24u + Q15_MAX / 2) / Q15_MAX;
    case JIM_VOICE_PRIORITY: return choice((int32_t)v, JIM_VOICE_PRIORITIES);
    case JIM_VOICE_GLIDE_WHEN:
    case JIM_VOICE_GLIDE_KIND: return choice((int32_t)v, 2u);
    case JIM_VOICE_VELOCITY: return (v * 1000u + Q15_MAX / 2) / Q15_MAX;
    case JIM_VOICE_VELOCITY_TIME:
    case JIM_VOICE_KEY_LEVEL:
    case JIM_VOICE_KEY_TIME: return (v * 2000u + Q15_MAX / 2) / Q15_MAX;
    case JIM_VOICE_COUNT: return choice((int32_t)v, JIM_VOICES) + 1u;
    default: return 0;
    }
}
