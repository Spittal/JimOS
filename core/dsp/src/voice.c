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
    [JIM_VOICE_NOTE_BEND_RANGE] = JIM_VOICE_CENTRE, /* 48 semitones: MPE's default */
    [JIM_VOICE_PRESSURE] = Q15_MAX,                 /* to the level */
    [JIM_VOICE_BEND_GLIDE] = JIM_VOICE_INITIAL_BEND_GLIDE, /* E352: 1/16 a tick, as ever */
};

#define NOTE_PITCH(n) ((int32_t)(n) << JIM_VOICE_PITCH_SHIFT)
#define SNAP (1 << (JIM_VOICE_PITCH_SHIFT - 8)) /* 1/256 semitone */
#define FULL (127 * 258)                         /* a voice's velocity at 127 */
#define JIM_PPQN_VOICE 96u                       /* clock ticks a beat (jim/module.h's JIM_PPQN) */
#define JIM_VOICE_TEMPO_120 15052800u            /* frames a clock tick at 120 BPM, Q16: 44100 x 60 / 120 / 96 */

/* A choice of n at i * Q15_MAX / (n - 1): the nearest. */
static uint32_t choice(int32_t v, uint32_t n)
{
    return ((uint32_t)v * (n - 1u) + Q15_MAX / 2u) / Q15_MAX;
}

/* E314: the engine's block of per-note expression (vs->expression isn't 0). */
JIM_INLINE jim_voices_expression *expression_of(const jim_voices *vs)
{
    return (jim_voices_expression *)((char *)(uintptr_t)vs + vs->expression);
}

/* A voice's note's own bend, Q16 semitones. */
static VOICE_COLD __attribute__((noinline)) int32_t own_bend(const jim_voices *vs, const jim_voice *v)
{
    return expression_of(vs)->note[v - vs->voice].bend * 256;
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
    const int32_t offset = (spread * magnitude * 21846) >> 16; /* Q15 of 50 cents is Q16 of a semitone */
    const int32_t pan = (Q15_MAX * magnitude * 21846 >> 16) * spread >> 15;
    v->offset = thirds < 0 ? -offset : offset;
    v->pan = (q15)(thirds < 0 ? -pan : pan);
}

/* E314: a voice leaves its note's expression behind. */
static VOICE_COLD void unexpress(jim_voices *vs, unsigned i)
{
    const uint8_t others = (uint8_t)~(1u << i);
    expression_of(vs)->note[i] = (jim_note_expression){ 0, 0, Q15_MAX, 0, 64 };
    vs->expressed &= others;
    vs->pressed &= others;
    vs->moving &= others;
}

/* A voice that has a new note isn't expressed, its old note was: found here, before the next tick and before any
 * expression is taken, so a note on does nothing for it. What place_unison and sound() gave the new note has nothing
 * of the old one's in it. */
static VOICE_COLD __attribute__((noinline)) void forget(jim_voices *vs)
{
    const jim_voices_expression *x = expression_of(vs);
    for (unsigned i = 0; i < JIM_VOICES; i++) {
        if ((vs->expressed >> i & 1u) && x->age[i] != vs->voice[i].age) {
            unexpress(vs, i);
        }
    }
}

JIM_INLINE void update_increment(const jim_voices *vs, jim_voice *v)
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

/* E349: a note waiting on a fading voice, given up (a stop, fewer voices): the voice goes silent where it is, so its
 * next tick ramps it to 0 as the fade would have. */
JIM_INLINE void cancel_steal(jim_voice *v)
{
    if (v->stealing) {
        v->stealing = 0;
        v->amp = (jim_curve_at){ 0 };
    }
}

/* Inline: a setting's change is on process()'s stack (jim_voices_follow), which is counted. */
JIM_INLINE void stop_all(jim_voices *vs)
{
    for (unsigned i = 0; i < JIM_VOICES; i++) {
        cancel_steal(&vs->voice[i]);
        gate_off(vs, &vs->voice[i]);
    }
    vs->depth = 0;
}

VOICE_COLD uint32_t jim_voices_stop(jim_voices *vs)
{
    stop_all(vs);
    return news_mask(vs);
}

/* E352: the bend glide's division, synced: a choice of JIM_VOICE_BEND_DIVISIONS over its half. */
static VOICE_COLD uint32_t division_of(uint32_t v)
{
    return ((v - (uint32_t)JIM_VOICE_BEND_SYNC) * (JIM_VOICE_BEND_DIVISIONS - 1u) + 8191u) / 16383u;
}

/* E352: the bend glide's division (synced) in clock ticks. */
static VOICE_COLD uint32_t division_ticks(unsigned division, unsigned bar)
{
    return division + 1u < JIM_VOICE_BEND_DIVISIONS ? (JIM_PPQN_VOICE / 8u) << division : JIM_PPQN_VOICE * bar;
}

/* E352: the share of a distance a tick for a time constant of `ticks_q8` control ticks (Q8): 1 - e^(-x), x = 1 / ticks,
 * as x - x^2/2 + x^3/6 (x is at most 1/4 here: below 4 ticks, 2.9 ms, the bend is at once; the series is then within
 * 2^-11 of it, and at a synced division's 30 ticks or more within 2^-21). x by one 32-bit division. */
static VOICE_COLD q31 share_of(uint32_t ticks_q8)
{
    if (ticks_q8 < 4u * 256u) {
        return Q31_MAX;
    }
    ticks_q8 = ticks_q8 < (1u << 24) ? ticks_q8 : (1u << 24) - 1u; /* 47 s at most */
    const q31 x = (q31)((0xFFFFFFFFu / ticks_q8) << 7); /* 2^39 / ticks_q8, within 2^-8 of it at 47 s, 2^-12 at 2 s */
    const q31 x2 = q31_mul_q31(x, x), x3 = q31_mul_q31(x2, x);
    return x - (x2 >> 1) + x3 / 6;
}

/* E352: the bend glide from setting 18; synced, at the tempo given (frames a clock tick, Q16: 0, 120 BPM; beats a
 * bar: 0, four). */
JIM_INLINE void set_bend_glide(jim_voices *vs, uint32_t tick, unsigned bar)
{
    const q15 v = JIM_VOICE_SET(vs, JIM_VOICE_BEND_GLIDE);
    if (v == JIM_VOICE_INITIAL_BEND_GLIDE) {
        vs->bend_glide = JIM_VOICE_BEND_CLASSIC; /* exactly as JimOS always bent */
    } else if (v <= 0) {
        vs->bend_glide = Q31_MAX; /* at once */
    } else if (v < JIM_VOICE_BEND_SYNC) {
        vs->bend_glide = jim_curve_knob_interp(jim_voice_bend_glide_table, (q15)(v * 2));
    } else { /* a control tick is JIM_VOICE_TICK frames: (tick >> 8) / JIM_VOICE_TICK is Q8 control ticks */
        const uint32_t ticks = division_ticks(division_of((uint32_t)v), bar ? bar : 4u);
        vs->bend_glide = share_of(ticks * ((tick ? tick : JIM_VOICE_TEMPO_120) >> 13));
    }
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

/* The detune is the setting itself (E352: no copy of it, to keep the bank's size), read by place_unison. */
JIM_INLINE void set_detune(jim_voices *vs)
{
    for (unsigned i = 0; i < JIM_VOICES; i++) {
        if (vs->voice[i].unison) {
            place_unison(vs, &vs->voice[i]);
            if (vs->expressed >> i & 1u) {
                vs->voice[i].offset += own_bend(vs, &vs->voice[i]); /* its note's own bend stays */
            }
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
            cancel_steal(&vs->voice[i]);
            gate_off(vs, &vs->voice[i]);
        }
        vs->count = count;
    }
}

JIM_INLINE void set_one(jim_voices *vs, unsigned setting, q15 value)
{
    const int32_t v = value < 0 ? 0 : value;
    if (setting >= JIM_VOICE_SETTINGS || setting < JIM_VOICE_OWN) {
        return; /* the first are the expression module's own values: nothing is played by them */
    }
    JIM_VOICE_SET(vs, setting) = (q15)v;
    switch (setting) {
    case JIM_VOICE_MODE: set_mode(vs, (uint8_t)choice(v, JIM_VOICE_MODES)); break;
    case JIM_VOICE_GLIDE: set_glide(vs); break;
    case JIM_VOICE_DETUNE: set_detune(vs); break;
    case JIM_VOICE_BEND_RANGE:
        vs->bend_range = (uint8_t)((v * 24 + Q15_MAX / 2) / Q15_MAX);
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
    case JIM_VOICE_NOTE_BEND_RANGE: /* read when a note is expressed (jim_voices_express) */
    case JIM_VOICE_PRESSURE: break;
    case JIM_VOICE_BEND_GLIDE: set_bend_glide(vs, 0u, 0u); break;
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

VOICE_COLD void jim_voices_tempo(jim_voices *vs, uint32_t frames_per_tick_q16, unsigned beats_per_bar)
{
    if (JIM_VOICE_SET(vs, JIM_VOICE_BEND_GLIDE) >= JIM_VOICE_BEND_SYNC) {
        set_bend_glide(vs, frames_per_tick_q16, beats_per_bar < 255u ? beats_per_bar : 255u);
    }
}

/* E352: a bend's step this tick towards `d` away (|d| at least 16), its share `share` other than the classic 1/16: at
 * once, or rounded to the unit from d << 8 (the product's three LSB of error a 256th of a unit; |d| is under 2^22: two
 * bends of 24 semitones apart), so a long time keeps its length; at least one unit. Off the steady state: a bend on
 * its way at another time than the default's. */
static __attribute__((noinline)) int32_t bend_step(int32_t d, q31 share)
{
    if (share == Q31_MAX) {
        return d;
    }
    const int32_t step = (q31_mul_q31(d * 256, share) + 128) >> 8;
    return step ? step : d > 0 ? 1 : -1;
}

void jim_voices_bend(jim_voices *vs, q15 position)
{
    const int32_t p = position < -Q15_MAX ? -Q15_MAX : position;
    /* p * range: |p| < 2^15, range in 1/256 semitone <= 24 * 256, so the product fits; >> 15 then << 8 */
    vs->bend_target = (p * ((int32_t)vs->bend_range << 8)) >> 7;
}

static uint32_t poly_on(jim_voices *vs, uint8_t note, uint8_t struck, uint8_t id)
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
        if (v->active && !v->held && !v->stealing && v->note == note && v->id == id) {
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
    /* E349: taken from a note still sounding: faded first (jim/dsp/voice.h, poly) */
    const int steal = fresh && (pick->stealing || (pick->active && !jim_curve_silent(&pick->amp)));
    pick->unison = 0;
    pick->id = id;
    place_unison(vs, pick);
    if (steal) {
        sound(vs, pick, note, struck, 0, glide); /* its level and phases kept for the fade */
        pick->stealing = pick->stealing ? pick->stealing : 1u;
        return news_mask(vs);
    }
    sound(vs, pick, note, struck, fresh, glide);
    gate_on(vs, pick);
    return news_mask(vs);
}

/* Mono, legato, unison: the held note that sounds, by the note priority (the stack is in the order pressed): its
 * place in the stack. */
static unsigned sounding_at(const jim_voices *vs)
{
    unsigned at = vs->depth - 1u;
    if (vs->priority != JIM_VOICE_LAST) {
        for (unsigned i = 0; i + 1u < vs->depth; i++) {
            const uint8_t n = vs->stack[i], note = vs->stack[at];
            if (vs->priority == JIM_VOICE_LOWEST ? n < note : n > note) {
                at = i;
            }
        }
    }
    return at;
}

/* The note there and its id, as one number. */
static unsigned held_at(const jim_voices *vs, unsigned at)
{
    return (unsigned)vs->stack[at] | (vs->expression ? (unsigned)expression_of(vs)->stack_id[at] << 8 : 0u);
}

/* Mono, legato, unison: `note` sounds on the first mono_voices() voices. */
static VOICE_COLD __attribute__((noinline)) void play(jim_voices *vs, unsigned held, uint8_t struck, int retrigger,
                                                      int glide)
{
    const unsigned n = mono_voices(vs);
    const uint8_t note = (uint8_t)held, id = (uint8_t)(held >> 8);
    for (unsigned i = 0; i < n; i++) {
        jim_voice *v = &vs->voice[i];
        const int fresh = !v->active;
        v->unison = n > 1u ? (uint8_t)(i + 1) : 0u;
        v->id = id;
        place_unison(vs, v);
        sound(vs, v, note, struck, fresh, glide);
        if (retrigger || fresh) {
            gate_on(vs, v);
        }
    }
}

/* The held note that sounds: its number and its id. */
static VOICE_COLD __attribute__((noinline)) unsigned held(const jim_voices *vs)
{
    return held_at(vs, sounding_at(vs));
}

/* The held notes without this one (its number and its id). */
static VOICE_COLD __attribute__((noinline)) void unstack(jim_voices *vs, unsigned held)
{
    uint8_t *const ids = vs->expression ? expression_of(vs)->stack_id : 0;
    unsigned w = 0;
    for (unsigned r = 0; r < vs->depth; r++) {
        if (held_at(vs, r) != held) {
            vs->stack[w] = vs->stack[r];
            if (ids) {
                ids[w] = ids[r];
            }
            w++;
        }
    }
    vs->depth = (uint8_t)w;
}

/* Mono, legato, unison: the key down joins the held notes, at the top (the oldest goes when they are full). */
static VOICE_COLD __attribute__((noinline)) void stack_on(jim_voices *vs, uint8_t note, uint8_t id)
{
    unstack(vs, (unsigned)note | (unsigned)id << 8);
    uint8_t *const ids = vs->expression ? expression_of(vs)->stack_id : 0;
    if (vs->depth == JIM_VOICE_STACK) {
        for (unsigned r = 1; r < JIM_VOICE_STACK; r++) {
            vs->stack[r - 1] = vs->stack[r];
            if (ids) {
                ids[r - 1] = ids[r];
            }
        }
        vs->depth--;
    }
    if (ids) {
        ids[vs->depth] = id;
    }
    vs->stack[vs->depth++] = note;
}

/* The plain note on is the whole of it, so it costs what it did; one with an id leaves the id in vs->id first. */
uint32_t jim_voices_note_on(jim_voices *vs, uint8_t note, uint8_t velocity)
{
    note &= 0x7Fu;
    velocity = velocity > 127 ? 127 : velocity;
    const uint8_t id = vs->id;
    uint32_t mask;
    if (vs->mode == JIM_VOICE_POLY) {
        mask = poly_on(vs, note, velocity, id);
    } else {
        const int was_held = vs->depth > 0;
        const unsigned before = was_held ? held(vs) : 0x10000u;
        stack_on(vs, note, id);
        const unsigned now = held(vs);
        if (vs->priority == JIM_VOICE_LAST || now != before) { /* else it is held, unheard, under the one sounding */
            play(vs, now, velocity, !(vs->mode == JIM_VOICE_LEGATO && was_held),
                 vs->glide && (!vs->glide_legato || was_held));
        }
        mask = news_mask(vs);
    }
    vs->last_pitch = note_pitch(vs, note);
    return mask;
}

uint32_t jim_voices_note_on_id(jim_voices *vs, uint8_t note, uint8_t velocity, uint8_t id)
{
    vs->id = vs->expression ? id : 0u; /* an engine that doesn't play expression: a plain note */
    const uint32_t mask = jim_voices_note_on(vs, note, velocity);
    vs->id = 0;
    return mask;
}

uint32_t jim_voices_note_off(jim_voices *vs, uint8_t note)
{
    note &= 0x7Fu;
    const uint8_t id = vs->id;
    if (vs->mode == JIM_VOICE_POLY) {
        for (unsigned i = 0; i < JIM_VOICES; i++) {
            jim_voice *v = &vs->voice[i];
            if (v->held && v->note == note && v->id == id) {
                gate_off(vs, v);
            }

        }
        return news_mask(vs);
    }
    const unsigned this = (unsigned)note | (unsigned)id << 8;
    const int heard = vs->depth && held(vs) == this;
    unstack(vs, this);
    if (heard) {
        if (vs->depth) { /* back to a note still held */
            play(vs, held(vs), vs->voice[0].struck, vs->mode != JIM_VOICE_LEGATO, vs->glide != 0);
        } else {
            for (unsigned i = 0; i < mono_voices(vs); i++) {
                gate_off(vs, &vs->voice[i]);
            }
        }
    }
    return news_mask(vs);
}

uint32_t jim_voices_note_off_id(jim_voices *vs, uint8_t note, uint8_t id)
{
    vs->id = vs->expression ? id : 0u;
    const uint32_t mask = jim_voices_note_off(vs, note);
    vs->id = 0;
    return mask;
}

VOICE_COLD void jim_voices_expressive(jim_voices *vs, jim_voices_expression *expression)
{
    *expression = (jim_voices_expression){ 0 };
    for (unsigned i = 0; i < JIM_VOICES; i++) {
        expression->note[i] = (jim_note_expression){ 0, 0, Q15_MAX, 0, 64 }; /* unexpressed */
    }
    vs->expression = (int16_t)((const char *)expression - (const char *)vs);
}

/* E314: a voice's `velocity` with its touch in it: the note's level (as sound() made it) times touch, exactly that
 * level at Q15_MAX. */
static VOICE_COLD void retouch(const jim_voices *vs, jim_voice *v, int32_t touch)
{
    const int32_t level = vs->shaped ? shaped_level(vs, v->note, v->struck) : v->struck * 258;
    v->velocity = (q15)((level * (touch + 1)) >> 15);
}

/* A voice's increment made again, from an event off the fast path. */
static VOICE_COLD __attribute__((noinline)) void reincrement(const jim_voices *vs, jim_voice *v)
{
    update_increment(vs, v);
}

/* The touch a note's pressure asks for (the pressure setting at `level`: a quarter of the level up to all of it). */
static VOICE_COLD int32_t touch_of(const jim_voices *vs, const jim_voices_expression *x, unsigned i)
{
    const int level = choice(JIM_VOICE_SET(vs, JIM_VOICE_PRESSURE), JIM_VOICE_PRESSURES) == JIM_VOICE_PRESSURE_LEVEL;
    return level && (vs->pressed >> i & 1u) ? JIM_VOICE_TOUCH_FLOOR + ((x->note[i].pressure * 258 * 3) >> 2) : Q15_MAX;
}

/* E314: a note's own bend, pressure or timbre, to the voices that sound it. Off the steady state: an event. */
VOICE_COLD void jim_voices_express(jim_voices *vs, uint8_t id, uint8_t note, unsigned what, q15 value)
{
    jim_voices_expression *const x = vs->expression ? expression_of(vs) : 0;
    const int at_once = (what & JIM_VOICE_EXPRESS_START) != 0;
    what &= ~(unsigned)JIM_VOICE_EXPRESS_START;
    if (!x || what >= JIM_VOICE_EXPRESSIONS) {
        return;
    }
    forget(vs);
    const int32_t range = (JIM_VOICE_SET(vs, JIM_VOICE_NOTE_BEND_RANGE) * 96 + Q15_MAX / 2) / Q15_MAX; /* semitones */
    for (unsigned i = 0; i < JIM_VOICES; i++) {
        jim_voice *v = &vs->voice[i];
        jim_note_expression *n = &x->note[i];
        if (!v->active || (id ? v->id != id : note != JIM_NOTE_ANY && v->note != note)) {
            continue;
        }
        vs->expressed |= (uint8_t)(1u << i);
        x->age[i] = v->age;
        if (what == JIM_VOICE_EXPRESS_BEND) {
            const int32_t p = value < -Q15_MAX ? -Q15_MAX : value;
            n->bend_to = (int16_t)((p * range) >> 7); /* 1/256 semitone: 96 semitones is 24576 */
            if (at_once) {
                v->offset += (n->bend_to - n->bend) * 256;
                n->bend = n->bend_to;
                reincrement(vs, v);
            }
        } else {
            const uint8_t seven = (uint8_t)(value < 0 ? 0 : value >> 8);
            if (what == JIM_VOICE_EXPRESS_TIMBRE) {
                n->timbre = seven;
                continue;
            }
            n->pressure = seven;
            vs->pressed |= (uint8_t)(1u << i);
            if (at_once) {
                n->touch = (q15)touch_of(vs, x, i);
                retouch(vs, v, n->touch);
            }
        }
        if (n->bend != n->bend_to || n->touch != touch_of(vs, x, i)) {
            vs->moving |= (uint8_t)(1u << i);
        }
    }
}

/* While a note is expressed: the notes' own bends and touches on their way, 1/16 of the distance a tick, as the
 * channel's bend. */
static VOICE_COLD __attribute__((noinline)) void express_tick(jim_voices *vs)
{
    jim_voices_expression *const x = expression_of(vs);
    uint32_t still = 0;
    forget(vs);
    for (unsigned i = 0; i < JIM_VOICES; i++) {
        jim_voice *v = &vs->voice[i];
        jim_note_expression *n = &x->note[i];
        if (!(vs->moving >> i & 1u)) {
            continue;
        }
        const int32_t d = n->bend_to - n->bend;
        if (d) {
            /* E352: the bend glide's share (the classic 1/16: d >> 4), one unit a tick within 16 of it */
            const int32_t step = vs->bend_glide == Q31_MAX ? d
                                 : d < 16 && d > -16      ? (d > 0 ? 1 : -1)
                                 : vs->bend_glide == JIM_VOICE_BEND_CLASSIC ? d >> 4
                                                                            : bend_step(d, vs->bend_glide);
            n->bend = (int16_t)(n->bend + step);
            v->offset += step * 256; /* jim_voice_tick sees the pitch moved and makes the increment */
        }
        const int32_t to = touch_of(vs, x, i), t = to - n->touch;
        if (t) {
            n->touch = (q15)(t > -16 && t < 16 ? to : n->touch + (t >> 4));
            retouch(vs, v, n->touch);
        }
        still |= n->bend != n->bend_to || n->touch != to ? 1u << i : 0u;
    }
    vs->moving = (uint8_t)still;
}

/* E349: stolen voices that have faded: their notes' envelopes start (a key already up: released at once). */
static VOICE_COLD __attribute__((noinline)) uint32_t start_stolen(jim_voices *vs)
{
    for (unsigned i = 0; i < JIM_VOICES; i++) {
        jim_voice *v = &vs->voice[i];
        if (v->stealing == 2u) {
            v->stealing = 0;
            v->amp = (jim_curve_at){ 0 };
            v->news |= JIM_VOICE_STARTED;
            gate_on(vs, v);
            if (!v->held) {
                gate_off(vs, v);
            }
        }
    }
    return news_mask(vs);
}

uint32_t jim_voices_tick(jim_voices *vs)
{
    jim_curve_play_tick(&vs->curve);
    const int32_t d = vs->bend_target - vs->bend;
    if (d > -16 && d < 16) {
        vs->bend = vs->bend_target;
    } else { /* E352: the bend glide's share; the default's 1/16 as it always was */
        vs->bend += vs->bend_glide == JIM_VOICE_BEND_CLASSIC ? d >> 4 : bend_step(d, vs->bend_glide);
    }
    if (vs->expressed) { /* E314 */
        express_tick(vs);
    }
    uint32_t faded = 0;
    for (unsigned i = 0; i < JIM_VOICES; i++) {
        faded |= vs->voice[i].stealing == 2u;
    }
    return faded ? start_stolen(vs) : 0u;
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
    case JIM_VOICE_NOTE_BEND_RANGE: return (v * 96u + Q15_MAX / 2) / Q15_MAX;
    case JIM_VOICE_PRESSURE: return choice((int32_t)v, JIM_VOICE_PRESSURES);
    case JIM_VOICE_BEND_GLIDE: /* E352 */
        if (v >= (uint32_t)JIM_VOICE_BEND_SYNC) {
            return JIM_VOICE_SHOWN_SYNCED | division_of(v);
        }
        return value == JIM_VOICE_INITIAL_BEND_GLIDE ? 11243u /* 1/16 a tick: 32 / 44100 / -ln(15/16) */
               : v ? jim_curve_knob_us(1000u, 718654u, (q15)(v * 2u))                /* 1 ms x 2000 */
                   : 0u;
    default: return 0;
    }
}
