/*
 * The shared voice: the envelope and play mode every melodic synth gets the same way (docs/further-reading/plans/m5-voice.md;
 * docs/further-reading/plans/expression.md; ADR 0020, section 3). The core keeps the synth channel's expression (a row of settings,
 * the envelope's curve and the tuning) and an instrument reads it from the expression service (jim/module.h;
 * jim_voices_follow); the engine owns a jim_voices in its state, hands it the notes, the expression, bend and stop,
 * ticks it every JIM_VOICE_TICK frames on its absolute grid, and renders voice i with voice[i].increment and the
 * level the tick returns. The library allocates voices, plays the curve, glide, unison, bend and the tuning; the
 * engine keeps its own sound (oscillators, filters, its own envelopes) and its own loops.
 *
 * The envelope is a curve (jim/dsp/curve.h): the expression module supplies it, the voices play it. The library
 * knows no stage by name.
 *
 * The settings (0..Q15_MAX each; a choice of n is at i * Q15_MAX / (n - 1), a value between two the nearer):
 *   0..3             the expression module's own four values (a page's knobs): kept, never played by
 *   4 play mode      a choice: poly, mono, legato, unison
 *   5 glide          0 off; otherwise a time of 5 ms .. 2 s, exponential in the value (see 10)
 *   6 unison         detune 0 .. 50 cents between the outer voices and the note; the stereo spread follows it
 *   7 bend range     0 .. 24 semitones, rounded to whole ones
 *   8 note priority  a choice, for mono, legato and unison: last, lowest, highest
 *   9 glide when     a choice: always, legato (only a note played while another is held glides)
 *  10 glide kind     a choice: time (an exponential approach, the glide setting its time constant: any distance
 *                    takes as long), rate (a straight line, the glide setting the time an octave takes)
 *  11 velocity       how far a note's velocity sets its level: Q15_MAX as it arrives, 0 every note at full level
 *  12 velocity time  centred (JIM_VOICE_CENTRE: none): above, a softer note plays the curve slower, up to 4 times at
 *                    velocity 0 with the setting at its top; below, faster. A note at full velocity plays the curve
 *                    as written.
 *  13 key level      centred: above, the level rises with the note, up to 6 dB an octave from middle C (note 60);
 *                    below, falls
 *  14 key time       centred: above, the curve is played faster the higher the note, up to twice an octave; below,
 *                    slower
 *  15 voices         a choice of 1..8: how many voices poly uses (unison: four of them at most)
 *  16 note bend      the range of a note's own bend (per-note expression, below): 0 .. 96 semitones, rounded to
 *                    whole ones
 *  17 pressure       a choice: off, level: what a note's pressure does to its level (`touch`, below)
 *  18 bend glide     E352: how long a bend takes to arrive (the channel's and a note's own), in two halves, as the
 *                    LFO's speed is free or synced: below JIM_VOICE_BEND_SYNC a time, 0 at once, otherwise a time
 *                    constant of 1 ms .. 2 s exponential in the value (the knob's travel twice the half's); from
 *                    JIM_VOICE_BEND_SYNC on synced to the tempo, a choice of JIM_VOICE_BEND_DIVISIONS over the rest of
 *                    the travel: a time constant of 1/32, 1/16, 1/8, 1/4, 1/2 note or a bar (jim_voices_tempo).
 *                    JIM_VOICE_INITIAL_BEND_GLIDE is JimOS's bend as it always was: 1/16 of the distance a tick
 *                    exactly (a time constant of 11.2 ms; the time curve there gives 11.4)
 * Their defaults (jim_voice_initial) play as JimOS did before these were settings: 8..10 the first choice, velocity
 * Q15_MAX, 12..14 the centre, eight voices; a note's bend 48 semitones (MPE's default) and pressure to the level,
 * neither of which does anything until a note is expressed; the bend glide 1/16 a tick.
 * Times come from generated tables (tools/gen_tables.py): 129 points over the knob (jim_curve_knob_interp).
 *
 * Play modes:
 *   poly    one voice a note, `voices` of them; a note takes a free voice, else the oldest released one, else the
 *           oldest held one; a note pressed again while its voice releases takes that voice back. With glide on, a
 *           new note glides from the last note played. A voice taken from a note still sounding (stolen) is the new
 *           note's at once (its note, pitch and expression), but its sound fades to silence over the next tick and
 *           the envelope starts at the tick after (E349: cut at once, the level stepped and the engine's phases reset
 *           under it, it popped): jim_voices_tick returns it with JIM_VOICE_STARTED | TRIGGERED, so an engine reads
 *           that mask as an event's.
 *   mono    voice 0, over a stack of JIM_VOICE_STACK held notes (the oldest dropped when full): the note that sounds
 *           is the last pressed, the lowest or the highest of them (note priority). Every change of the sounding note
 *           retriggers the envelope from where it is.
 *   legato  as mono, but a note played while another is held only changes the pitch.
 *   unison  as mono, on JIM_VOICE_UNISON voices at -1, -1/3, +1/3, +1 times the detune, panned the same way, each at
 *           half level (with fewer voices allowed: three at -1, 0, +1; two at -1, +1; one alone, as mono).
 * Glide: per tick, pitch moves (target - pitch) * k towards its target (kind time; at least
 * JIM_VOICE_GLIDE_MIN_STEP) or by a fixed step (kind rate), and lands on it within 1/256 semitone. Bend: the position
 * (JIM_EVENT_BEND) times the range, approached by a share of the distance a tick (`bend_glide`: setting 18; by
 * default 1/16, a time constant of about 11 ms, so a stepped bend doesn't zip), at least 1/65536 semitone a tick, and
 * landing on it within 16 of those; at once with the setting at 0.
 *
 * Velocity and key tracking are worked out once a note, when it starts: the voice's `velocity` (what the engine
 * multiplies its level by) and its curve's speed (jim/dsp/curve.h). With the settings at their defaults `velocity`
 * is the note's own (v * 258) and the speed is one.
 *
 * Tuning (jim_tuning): twelve offsets from equal temperament, one a pitch class (C first), and a reference offset
 * for them all, in tenths of a cent. All zero is twelve-tone equal temperament at A = 440 Hz. A note's pitch is its
 * equal-tempered one plus its class's offset plus the reference, to 1/256 semitone (0.39 cent), taken when the note
 * starts; untuned, a note costs one compare more than it did and a tick nothing. The bank keeps a pointer to the
 * tuning, not a copy (the expression state's, which outlives it).
 *
 * Per-note expression (E314; MPE, docs/further-reading/plans/expression.md): a note may carry an id (JIM_EVENT_NOTE_ON's, 1..255;
 * 0: none), so the same pitch can sound twice and each be ended and addressed alone. A voice keeps its
 * note's id, and three things of its own that jim_voices_express sets (JIM_EVENT_EXPRESSION):
 *   bend      a pitch bend for this note alone, times the note bend range (setting 16), added to the channel's
 *             bend, approached as that is (the bend glide, setting 18: by default 1/16 of the distance a tick)
 *   pressure  as it arrives, kept as MIDI's 0..127 (`pressure`); and `touch`, the level factor it asks for, smoothed
 *             the same way: with the pressure setting at `level`, a quarter of the level unpressed up to all of it
 *             at full pressure (12 dB); Q15_MAX (no change) with the setting off, and for a note that was never
 *             pressed. `touch` is already in the voice's `velocity` (the factor every engine multiplies its level
 *             by): an engine that hands the events over plays pressure with nothing more to do
 *   timbre    as it arrives (MIDI's controller 74), 0..127, 64 until it does: the engine's to use
 * All of it is kept in a jim_voices_expression the engine has in its own state, beside its jim_voices, and names
 * once at init (jim_voices_expressive): 112 bytes that an engine without it doesn't carry (an instrument's state has a
 * budget, docs/memory.md). Without it the voices play every note as a plain one: an id is taken as 0 and expression
 * does nothing. An engine that wants more than bend and level reads its block's note[i].pressure and .timbre at its
 * control tick, after jim_voices_tick (brightness, say). A value that comes with the note's start lands at once (the player's
 * hand was already there: JIM_VOICE_EXPRESS_START); every other is approached. Expression names a note by its id,
 * or with id 0 by its number, or JIM_NOTE_ANY for every note sounding. In mono, legato and unison the note that
 * sounds has all the voices: its expression goes to every one of them; a held note that doesn't sound has none.
 * A new note on a voice starts unexpressed. With no expression arriving nothing here costs a voice anything: the
 * bank's tick tests one byte.
 *
 * Everything is integer, bit-exact on every target; output depends only on the events and their frames.
 */
#ifndef JIM_DSP_VOICE_H
#define JIM_DSP_VOICE_H

#include <stdint.h>

#include "jim/dsp/curve.h"
#include "jim/dsp/fixed.h"

#define JIM_VOICES 8u           /* the owner, 2026-12-02 (ADR 0009): eight voices */
#define JIM_VOICE_TICK 32u      /* frames a control tick: the tables' unit (JIM_CURVE_TICK) */
#define JIM_VOICE_UNISON 4u     /* voices stacked in unison */
#define JIM_VOICE_STACK 16u     /* held notes remembered by mono, legato and unison */
#define JIM_VOICE_GLIDE_MIN_STEP 16 /* pitch units a tick: glide never stalls short of its target */

/* Pitch inside the library: semitones in Q16 (note << 16). */
#define JIM_VOICE_PITCH_SHIFT 16

typedef enum jim_voice_setting {
    JIM_VOICE_OWN_0, /* 0..3: the expression module's own values */
    JIM_VOICE_OWN_1,
    JIM_VOICE_OWN_2,
    JIM_VOICE_OWN_3,
    JIM_VOICE_MODE,
    JIM_VOICE_GLIDE,
    JIM_VOICE_DETUNE,
    JIM_VOICE_BEND_RANGE,
    JIM_VOICE_PRIORITY,
    JIM_VOICE_GLIDE_WHEN,
    JIM_VOICE_GLIDE_KIND,
    JIM_VOICE_VELOCITY,
    JIM_VOICE_VELOCITY_TIME,
    JIM_VOICE_KEY_LEVEL,
    JIM_VOICE_KEY_TIME,
    JIM_VOICE_COUNT,
    JIM_VOICE_NOTE_BEND_RANGE, /* E314: per-note expression */
    JIM_VOICE_PRESSURE,
    JIM_VOICE_BEND_GLIDE, /* E352 */
    JIM_VOICE_SETTINGS
} jim_voice_setting;
#define JIM_VOICE_OWN 4u /* the first settings, the expression module's own */

typedef enum jim_voice_mode {
    JIM_VOICE_POLY,
    JIM_VOICE_MONO,
    JIM_VOICE_LEGATO,
    JIM_VOICE_UNISON_MODE,
    JIM_VOICE_MODES
} jim_voice_mode;

/* What a note's pressure does (setting 17). */
typedef enum jim_voice_pressure {
    JIM_VOICE_PRESSURE_OFF,
    JIM_VOICE_PRESSURE_LEVEL,
    JIM_VOICE_PRESSURES
} jim_voice_pressure;

/* A note's own expression, by kind (JIM_EVENT_EXPRESSION's `param`: jim/module.h's JIM_EXPRESS_*, the same numbers). */
typedef enum jim_voice_expression {
    JIM_VOICE_EXPRESS_BEND,     /* -Q15_MAX..Q15_MAX of the note bend range */
    JIM_VOICE_EXPRESS_PRESSURE, /* 0..Q15_MAX */
    JIM_VOICE_EXPRESS_TIMBRE,   /* 0..Q15_MAX */
    JIM_VOICE_EXPRESSIONS,
    JIM_VOICE_EXPRESS_START = 0x80 /* added to one: it came with the note's start, and lands at once */
} jim_voice_expression;
#define JIM_NOTE_ANY 0xFFu     /* expression for every note sounding (with id 0): jim/module.h's JIM_NOTE_ALL */
#define JIM_VOICE_TOUCH_FLOOR 8192 /* `touch` at no pressure, the pressure setting at level: a quarter */

typedef enum jim_voice_priority {
    JIM_VOICE_LAST,
    JIM_VOICE_LOWEST,
    JIM_VOICE_HIGHEST,
    JIM_VOICE_PRIORITIES
} jim_voice_priority;

/* The bank's starting values, on the host's 0..100 grid (so its first send changes nothing): the classic curve's
 * four knobs (jim/dsp/curve.h), poly, glide off, unison 30 (15 cents), bend 8 (2 semitones); last-note priority,
 * glide always and by time, velocity on, no tracking, eight voices. As constants too, for initialisers. */
#define JIM_VOICE_BAR(n) ((q15)(((n) * 32767 + 50) / 100)) /* the host's 0..100 grid, as it sends it */
#define JIM_VOICE_CENTRE ((q15)16383)                      /* a centred setting's "none": 50 on the grid of 0..100 */
#define JIM_VOICE_INITIAL_MODE 0
#define JIM_VOICE_INITIAL_GLIDE 0
#define JIM_VOICE_INITIAL_DETUNE JIM_VOICE_BAR(30)
#define JIM_VOICE_INITIAL_BEND_RANGE JIM_VOICE_BAR(8)
/* The bend glide (setting 18, E352): the free half below JIM_VOICE_BEND_SYNC, on a page's grid of 101 over it
 * (JIM_VOICE_BEND_FREE(n)); the synced half from it, one of the divisions at JIM_VOICE_BEND_SYNCED(i). */
#define JIM_VOICE_BEND_SYNC ((q15)16384)
#define JIM_VOICE_BEND_FREE(n) ((q15)((n) * 16383 / 100))
#define JIM_VOICE_BEND_DIVISIONS 6u /* 1/32, 1/16, 1/8, 1/4, 1/2, a bar */
#define JIM_VOICE_BEND_SYNCED(i) ((q15)(JIM_VOICE_BEND_SYNC + (i) * 16383 / (JIM_VOICE_BEND_DIVISIONS - 1u)))
#define JIM_VOICE_INITIAL_BEND_GLIDE JIM_VOICE_BEND_FREE(32) /* 5242: 1/16 a tick, as JimOS always bent */
#define JIM_VOICE_BEND_CLASSIC ((q31)1 << 27)                /* that share: 1/16 */
extern const q15 jim_voice_initial[JIM_VOICE_SETTINGS];

/* A channel's tuning: tenths of a cent, each -JIM_TUNING_MAX..JIM_TUNING_MAX. */
typedef struct jim_tuning {
    int16_t offset[12]; /* added to every C, C sharp, ... B */
    int16_t reference;  /* added to every note: 0 is A = 440 Hz (432 Hz: -318; 442 Hz: 79; 415 Hz: -1013) */
    int16_t zero;       /* 0 */
} jim_tuning;
#define JIM_TUNING_MAX 12000
/* Whether `t` is one the voices can play: each value in range, `zero` 0. */
int jim_tuning_ok(const jim_tuning *t);

/* What jim_voice_take reports about a voice since it was last asked. */
#define JIM_VOICE_STARTED 0x1u   /* a new note on a silent or stolen voice: reset the per-note state (phases) */
#define JIM_VOICE_TRIGGERED 0x2u /* the gate opened (a start, or mono's retrigger): restart the engine's envelopes */
#define JIM_VOICE_RELEASED 0x4u  /* the gate closed */

typedef struct jim_voice {
    jim_curve_at amp;    /* where it is on the curve, and its level */
    int32_t pitch;       /* now, Q16 semitones (gliding towards target) */
    int32_t target;      /* the note's, Q16 semitones (its tuning in it) */
    int32_t offset;      /* unison detune, Q16 semitones */
    int32_t at;          /* the 1/256-semitone pitch `increment` was made for; -1: none yet */
    uint32_t increment;  /* phase increment a sample for the voice's pitch now (bend and detune in it) */
    uint32_t age;        /* note-on order */
    q15 velocity;        /* 0..Q15_MAX: what the engine multiplies its level by (velocity and key tracking in it) */
    q15 pan;             /* unison's position, -Q15_MAX (left) .. Q15_MAX; 0 for the other modes */
    uint8_t note;
    uint8_t held;        /* the key is down (or, in mono, the voice's note is the one that sounds) */
    uint8_t active;      /* sounding: the envelope hasn't ended */
    uint8_t unison;      /* its place in unison, from 1; 0 otherwise */
    uint8_t news;        /* JIM_VOICE_STARTED | TRIGGERED | RELEASED, cleared by jim_voice_take */
    uint8_t moved;       /* increment changed at the last tick or event */
    uint8_t struck;      /* the note's velocity as it arrived, 0..127 */
    uint8_t id;          /* E314: the note's id (0: none) */
    /* E349: taken from a note still sounding (stolen): 1 while its level ramps to 0 (one tick), 2 faded; then
     * jim_voices_tick starts its envelope and reports JIM_VOICE_STARTED. The note, its pitch and its expression are
     * the new note's from the note on. */
    uint8_t stealing;
} jim_voice;

/* E314: the notes' own expression, for an engine that plays it (jim_voices_expressive): voice i's is note[i].
 * Unexpressed: bend 0, pressure 0, timbre 64, touch Q15_MAX. */
typedef struct jim_note_expression {
    int16_t bend;        /* its own bend now, 1/256 semitone (it is in the voice's `offset` too) */
    int16_t bend_to;     /* where that is going */
    q15 touch;           /* the level factor its pressure asks for, now (it is in the voice's `velocity` too) */
    uint8_t pressure;    /* 0..127, as it arrived */
    uint8_t timbre;      /* 0..127, as it arrived */
} jim_note_expression;
typedef struct jim_voices_expression {
    jim_note_expression note[JIM_VOICES];
    uint32_t age[JIM_VOICES];          /* the note (the voice's `age`) each one's expression belongs to */
    uint8_t stack_id[JIM_VOICE_STACK]; /* each held note's id (mono, legato, unison) */
} jim_voices_expression;

typedef struct jim_voices {
    jim_voice voice[JIM_VOICES];
    /* The expression, decoded. */
    jim_curve_play curve;
    q31 glide;           /* 0: off; kind time: the share of the distance a tick; kind rate: Q16 semitones a tick */
    const jim_tuning *tuning; /* read when a note starts, if `tuned` */
    /* Play state. */
    int32_t bend;        /* Q16 semitones now */
    int32_t bend_target;
    q31 bend_glide;      /* E352: the share of a bend's distance a tick (JIM_VOICE_BEND_CLASSIC by default; Q31_MAX: at
                          * once) */
    int32_t last_pitch;  /* the last note played, Q16; -1 before any */
    uint32_t next_age;
    q15 setting[JIM_VOICE_SETTINGS - JIM_VOICE_OWN]; /* from JIM_VOICE_MODE on (JIM_VOICE_SET) */
    uint16_t shapes;     /* the curve's and tuning's serial last followed; 0: none */
    uint8_t mode;        /* jim_voice_mode */
    uint8_t priority;    /* jim_voice_priority */
    uint8_t glide_legato, glide_rate;
    uint8_t count;       /* voices poly uses, 1..JIM_VOICES */
    uint8_t bend_range;  /* semitones at full bend, 0..24 (E352: a byte, to keep the bank's size) */
    uint8_t tuned;       /* `tuning` isn't equal temperament */
    uint8_t shaped;      /* velocity or key tracking isn't at its default */
    uint8_t depth;
    uint8_t moving;      /* E314: bit i: voice i's bend or touch is still on its way (jim_voices_tick) */
    uint8_t expressed;   /* bit i: voice i's note has expression of its own (or the note before it had, until the
                          * next tick) */
    uint8_t pressed;     /* bit i: a pressure arrived for voice i's note (a note never pressed keeps its level) */
    uint8_t id;          /* the id of the note being started or ended (jim_voices_note_on_id, _off_id); 0 otherwise */
    uint8_t stack[JIM_VOICE_STACK];
    int16_t expression;  /* E314: where the engine's jim_voices_expression is, in bytes from this structure (an
                          * offset, so the state can be moved); 0: none */
} jim_voices;
#define JIM_VOICE_SET(vs, s) ((vs)->setting[(s) - JIM_VOICE_OWN]) /* a setting from JIM_VOICE_MODE on, as last set */

/* Every setting at jim_voice_initial, the classic curve at its initial knobs, equal temperament, nothing playing. */
void jim_voices_init(jim_voices *vs);

/* The return values below are a mask (bit i: voice i) of the voices with news to take. */

/* The expression as the expression service's state has it, in calls one after the other (jim/module.h's
 * JIM_EXPRESSION_FOLLOW(vs, state) makes them, with E352's jim_voices_tempo_follow after), so that none is deep: an
 * instrument follows from process(), whose stack is counted). jim_voices_follow: `count` settings, each one that differs from the bank's set (jim_voices_set);
 * returns the voices changed, as jim_voices_set does. jim_voices_shapes: when `shapes` (the state's serial for them)
 * isn't the one last followed, the curve and the tuning (jim_voices_set_curve, jim_voices_set_tuning; either may be
 * null: kept as it is). */
uint32_t jim_voices_follow(jim_voices *vs, const q15 *settings, unsigned count);
static inline void jim_voices_shapes(jim_voices *vs, const jim_curve *curve, const jim_tuning *tuning,
                                     uint32_t shapes);
/* One of the bank's settings. Changing the play mode releases every voice first; fewer voices releases those over
 * the count. */
uint32_t jim_voices_set(jim_voices *vs, unsigned setting, q15 value);
/* The envelope's curve (one jim_curve_ok passed): the voices sounding go on from the same place on the new one. */
void jim_voices_set_curve(jim_voices *vs, const jim_curve *curve);
/* The tuning (one jim_tuning_ok passed; null: equal temperament), for the notes that start from now on. The bank
 * keeps the pointer: `tuning` must stay where it is, and be set again here whenever what it holds changes. */
void jim_voices_set_tuning(jim_voices *vs, const jim_tuning *tuning);
/* Inline, so that its two calls come one after the other from the caller's own frame. */
static inline void jim_voices_shapes(jim_voices *vs, const jim_curve *curve, const jim_tuning *tuning,
                                     uint32_t shapes)
{
    if ((uint16_t)shapes != vs->shapes) {
        vs->shapes = (uint16_t)shapes;
        if (curve) {
            jim_voices_set_curve(vs, curve);
        }
        if (tuning) {
            jim_voices_set_tuning(vs, tuning);
        }
    }
}
uint32_t jim_voices_note_on(jim_voices *vs, uint8_t note, uint8_t velocity);
uint32_t jim_voices_note_off(jim_voices *vs, uint8_t note);
/* E314: the engine plays per-note expression: `expression` is in the same state as `vs`, within 32 KB of it. Once,
 * after jim_voices_init. */
void jim_voices_expressive(jim_voices *vs, jim_voices_expression *expression);
/* The same for a note with an id (jim/module.h's JIM_NOTE_ID of the event; 0: as the two above). Two notes of
 * one number with different ids are two notes: each has its voice, and a note off ends its own. */
uint32_t jim_voices_note_on_id(jim_voices *vs, uint8_t note, uint8_t velocity, uint8_t id);
uint32_t jim_voices_note_off_id(jim_voices *vs, uint8_t note, uint8_t id);
/* JIM_EVENT_EXPRESSION: a note's own bend, pressure or timbre (`what`: a jim_voice_expression, with or without
 * JIM_VOICE_EXPRESS_START: the event's `param`), for the voices sounding the note with this id (the event's
 * `velocity`); with id 0, the note of this number, or every note (JIM_NOTE_ANY). */
void jim_voices_express(jim_voices *vs, uint8_t id, uint8_t note, unsigned what, q15 value);
/* E352: a synced bend glide (setting 18) at this tempo: the clock's frames a tick (Q16; 0: none, taken as 120 BPM)
 * and beats a bar (0: taken as 4). Nothing with the bend glide free. The bank keeps no tempo (an instrument's state
 * has a budget): a synced setting set alone (jim_voices_set, jim_voices_follow) is at 120 BPM until this follows it.
 * jim_voices_tempo_follow, after jim_voices_follow (JIM_EXPRESSION_FOLLOW makes both, with the expression service's
 * tempo): inline, one compare with the bend glide free; returns `news`, jim_voices_follow's. */
void jim_voices_tempo(jim_voices *vs, uint32_t frames_per_tick_q16, unsigned beats_per_bar);
static inline uint32_t jim_voices_tempo_follow(jim_voices *vs, uint32_t news, uint32_t frames_per_tick_q16,
                                               unsigned beats_per_bar)
{
    if (JIM_VOICE_SET(vs, JIM_VOICE_BEND_GLIDE) >= JIM_VOICE_BEND_SYNC) {
        jim_voices_tempo(vs, frames_per_tick_q16, beats_per_bar);
    }
    return news;
}
/* JIM_EVENT_BEND: -Q15_MAX..Q15_MAX of the bend range. */
void jim_voices_bend(jim_voices *vs, q15 position);
/* JIM_EVENT_STOP: every voice released, the held notes forgotten. */
uint32_t jim_voices_stop(jim_voices *vs);

/* A voice's news since it was last asked (JIM_VOICE_*), cleared. */
static inline uint32_t jim_voice_take(jim_voices *vs, unsigned i)
{
    uint32_t news = vs->voice[i].news;
    vs->voice[i].news = 0;
    return news;
}

/* Once a tick, before the voices' ticks: bend, and the notes' own expression on its way. */
/* Once a control tick, before the voices' own (jim_voice_tick). Returns the voices with news (as a note's event
 * does): a note on a stolen voice starts here (E349), so the engine reads their news as at an event. */
uint32_t jim_voices_tick(jim_voices *vs);
/* Glide one tick, and a new increment if the pitch moved: jim_voice_tick's slow part. */
void jim_voice_retune(jim_voices *vs, jim_voice *v);

/* Once a tick for each active voice: its envelope, glide and pitch. Returns its level (0..Q31_MAX, half in
 * unison); sets `moved` if its increment changed (the engine clears it). A voice whose release has ended is no
 * longer active. Inline: a steady voice costs the curve's tick and two compares. */
static inline q31 jim_voice_tick(jim_voices *vs, unsigned i)
{
    jim_voice *v = &vs->voice[i];
    if (__builtin_expect(v->stealing != 0, 0)) { /* E349: ramped to silence over this tick, the next note after it */
        v->stealing = 2;
        return 0;
    }
    const q31 level = jim_curve_tick(&v->amp, &vs->curve);
    if (v->target != v->pitch || ((v->pitch + v->offset + vs->bend) >> (JIM_VOICE_PITCH_SHIFT - 8)) != v->at) {
        jim_voice_retune(vs, v);
    }
    if (jim_curve_silent(&v->amp)) {
        v->active = 0;
        return 0;
    }
    return v->unison ? level >> 1 : level;
}

/* Off the audio path, for an expression page (modules/playstyle): what a value means. Glide in microseconds (0: off),
 * detune in 1/10 cent, bend range in semitones, the choices as their index (the mode as jim_voice_mode), velocity in
 * 1/1000, the centred ones in 1/1000 of their travel plus 1000 (0..2000; 1000: none), voices as their number, a
 * note's bend range in semitones, pressure as its choice, the bend glide in microseconds (0: at once) or, synced,
 * JIM_VOICE_SHOWN_SYNCED plus its division (0: 1/32 .. 5: a bar). */
#define JIM_VOICE_SHOWN_SYNCED 0x80000000u
uint32_t jim_voice_shown(unsigned setting, q15 value);

#endif
