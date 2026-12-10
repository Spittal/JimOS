/*
 * The shared voice: the amp envelope and play mode every melodic synth gets the same way (docs/plans/m5-voice.md;
 * ADR 0020, section 3). The core keeps the eight settings (the synth channel's play style, T2) and an instrument
 * reads them from the play-style service (jim/module.h; jim_voices_follow); the engine owns a jim_voices in its state,
 * hands it the notes, the settings, bend and stop, ticks it
 * every JIM_VOICE_TICK frames on its absolute grid, and renders voice i with voice[i].increment and the level the
 * tick returns. The library allocates voices, runs the ADSR, glide, unison and bend; the engine keeps its own sound
 * (oscillators, filters, its own envelopes) and its own loops.
 *
 * The settings, as the host shows them (blue, green, white, orange; then the same with shift):
 *   0 attack      1 ms .. 10 s, exponential in the knob; a linear rise
 *   1 decay       5 ms .. 10 s to -60 dB below full scale, exponential towards sustain
 *   2 sustain     0 .. 1, linear amplitude
 *   3 release     5 ms .. 10 s to -60 dB; the voice ends at -80 dB (JIM_ADSR_FLOOR)
 *   4 play mode   a choice: poly, mono, legato, unison (i * Q15_MAX / 3)
 *   5 glide       0 off; otherwise a time constant of 5 ms .. 2 s, exponential in the knob
 *   6 unison      detune 0 .. 50 cents between the outer voices and the note; the stereo spread follows it
 *   7 bend range  0 .. 24 semitones, rounded to whole ones
 * Times come from generated tables (tools/gen_tables.py): 129 points over the knob, the value at
 * knob = i * 256 + f being t[i] + floor((t[i + 1] - t[i]) * f / 256) (jim_voice_interp, exact in 32 bits).
 *
 * Play modes:
 *   poly    one voice a note, JIM_VOICES of them; a note takes a free voice, else the oldest released one, else the
 *           oldest held one; a note pressed again while its voice releases takes that voice back. With glide on, a
 *           new note glides from the last note played.
 *   mono    voice 0, last-note priority over a stack of JIM_VOICE_STACK held notes (the oldest dropped when full).
 *           Every new note, and every return to a note still held, retriggers the envelope from where it is.
 *   legato  as mono, but a note played while another is held only changes the pitch.
 *   unison  as mono, on JIM_VOICE_UNISON voices at -1, -1/3, +1/3, +1 times the detune, panned the same way, each at
 *           half level.
 * Glide: per tick, pitch moves (target - pitch) * k towards its target, at least JIM_VOICE_GLIDE_MIN_STEP, and lands
 * on it within 1/256 semitone. Bend: the position (JIM_EVENT_BEND) times the range, approached by 1/16 of the
 * distance a tick (a time constant of about 11 ms) so a stepped bend doesn't zip.
 *
 * Everything is integer, bit-exact on every target; output depends only on the events and their frames.
 */
#ifndef JIM_DSP_VOICE_H
#define JIM_DSP_VOICE_H

#include <stdint.h>

#include "jim/dsp/env.h"
#include "jim/dsp/fixed.h"

#define JIM_VOICES 8u           /* the owner, 2026-12-02 (ADR 0009): eight voices */
#define JIM_VOICE_TICK 32u      /* frames a control tick: the tables' unit */
#define JIM_VOICE_UNISON 4u     /* voices stacked in unison */
#define JIM_VOICE_STACK 16u     /* held notes remembered by mono, legato and unison */
#define JIM_VOICE_GLIDE_MIN_STEP 16 /* pitch units a tick: glide never stalls short of its target */

/* Pitch inside the library: semitones in Q16 (note << 16). */
#define JIM_VOICE_PITCH_SHIFT 16

typedef enum jim_voice_setting {
    JIM_VOICE_ATTACK,
    JIM_VOICE_DECAY,
    JIM_VOICE_SUSTAIN,
    JIM_VOICE_RELEASE,
    JIM_VOICE_MODE,
    JIM_VOICE_GLIDE,
    JIM_VOICE_DETUNE,
    JIM_VOICE_BEND_RANGE,
    JIM_VOICE_SETTINGS
} jim_voice_setting;

typedef enum jim_voice_mode {
    JIM_VOICE_POLY,
    JIM_VOICE_MONO,
    JIM_VOICE_LEGATO,
    JIM_VOICE_UNISON_MODE,
    JIM_VOICE_MODES
} jim_voice_mode;

/* The bank's starting values, on the host's 0..100 grid (so its first send changes nothing): attack 17 (4.8 ms),
 * decay 81 (2.4 s), sustain 70, release 77 (1.7 s), poly, glide off, unison 30 (15 cents), bend 8 (2 semitones).
 * As constants too, for initialisers (the T2 page's controls). */
#define JIM_VOICE_BAR(n) ((q15)(((n) * 32767 + 50) / 100)) /* the host's 0..100 grid, as it sends it */
#define JIM_VOICE_INITIAL_ATTACK JIM_VOICE_BAR(17)
#define JIM_VOICE_INITIAL_DECAY JIM_VOICE_BAR(81)
#define JIM_VOICE_INITIAL_SUSTAIN JIM_VOICE_BAR(70)
#define JIM_VOICE_INITIAL_RELEASE JIM_VOICE_BAR(77)
#define JIM_VOICE_INITIAL_MODE 0
#define JIM_VOICE_INITIAL_GLIDE 0
#define JIM_VOICE_INITIAL_DETUNE JIM_VOICE_BAR(30)
#define JIM_VOICE_INITIAL_BEND_RANGE JIM_VOICE_BAR(8)
extern const q15 jim_voice_initial[JIM_VOICE_SETTINGS];

/* What jim_voice_take reports about a voice since it was last asked. */
#define JIM_VOICE_STARTED 0x1u   /* a new note on a silent or stolen voice: reset the per-note state (phases) */
#define JIM_VOICE_TRIGGERED 0x2u /* the gate opened (a start, or mono's retrigger): restart the engine's envelopes */
#define JIM_VOICE_RELEASED 0x4u  /* the gate closed */

typedef struct jim_voice {
    jim_adsr amp;
    int32_t pitch;       /* now, Q16 semitones (gliding towards target) */
    int32_t target;      /* the note's, Q16 semitones */
    int32_t offset;      /* unison detune, Q16 semitones */
    int32_t at;          /* the 1/256-semitone pitch `increment` was made for; -1: none yet */
    uint32_t increment;  /* phase increment a sample for the voice's pitch now (bend and detune in it) */
    uint32_t age;        /* note-on order */
    q15 velocity;        /* 0..Q15_MAX */
    q15 pan;             /* unison's position, -Q15_MAX (left) .. Q15_MAX; 0 for the other modes */
    uint8_t note;
    uint8_t held;        /* the key is down (or, in mono, the voice's note is the stack's top) */
    uint8_t active;      /* sounding: the envelope hasn't ended */
    uint8_t unison;      /* 1..JIM_VOICE_UNISON in unison mode, 0 otherwise */
    uint8_t news;        /* JIM_VOICE_STARTED | TRIGGERED | RELEASED, cleared by jim_voice_take */
    uint8_t moved;       /* increment changed at the last tick or event */
} jim_voice;

typedef struct jim_voices {
    jim_voice voice[JIM_VOICES];
    /* The settings, decoded. */
    jim_adsr_shape shape;
    q31 glide;           /* 0: off */
    int32_t detune;      /* Q16 semitones at the outer unison voices */
    int32_t bend_range;  /* Q16 semitones at full bend */
    uint8_t mode;        /* jim_voice_mode */
    q15 setting[JIM_VOICE_SETTINGS];
    /* Play state. */
    int32_t bend;        /* Q16 semitones now */
    int32_t bend_target;
    int32_t last_pitch;  /* the last note played, Q16; -1 before any */
    uint32_t next_age;
    uint8_t stack[JIM_VOICE_STACK];
    uint8_t depth;
} jim_voices;

/* The knob value v (0..Q15_MAX; below 0 counts as 0) on a 129-point table whose neighbours differ by less than 2^31:
 * exact, 32-bit. */
int32_t jim_voice_interp(const int32_t *table, q15 v);

/* Every setting at jim_voice_initial, nothing playing. */
void jim_voices_init(jim_voices *vs);

/* The return values below are a mask (bit i: voice i) of the voices with news to take. */

/* The bank's settings as the play-style service's state has them (`settings`, JIM_VOICE_SETTINGS of them): each one
 * that differs from the bank's is set (jim_voices_set). Returns the voices changed, as jim_voices_set does. */
uint32_t jim_voices_follow(jim_voices *vs, const q15 *settings);
/* One of the bank's settings. Changing the play mode releases every voice first. */
uint32_t jim_voices_set(jim_voices *vs, unsigned setting, q15 value);
uint32_t jim_voices_note_on(jim_voices *vs, uint8_t note, uint8_t velocity);
uint32_t jim_voices_note_off(jim_voices *vs, uint8_t note);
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

/* Once a tick, before the voices' ticks: bend. */
void jim_voices_tick(jim_voices *vs);
/* Glide one tick, and a new increment if the pitch moved: jim_voice_tick's slow part. */
void jim_voice_retune(jim_voices *vs, jim_voice *v);

/* Once a tick for each active voice: its envelope, glide and pitch. Returns its level (0..Q31_MAX, half in
 * unison); sets `moved` if its increment changed (the engine clears it). A voice whose release has ended is no
 * longer active. Inline: a steady voice costs the envelope's tick and two compares. */
static inline q31 jim_voice_tick(jim_voices *vs, unsigned i)
{
    jim_voice *v = &vs->voice[i];
    const q31 level = jim_adsr_tick(&v->amp, &vs->shape);
    if (v->target != v->pitch || ((v->pitch + v->offset + vs->bend) >> (JIM_VOICE_PITCH_SHIFT - 8)) != v->at) {
        jim_voice_retune(vs, v);
    }
    if (v->amp.stage == JIM_ADSR_IDLE) {
        v->active = 0;
        return 0;
    }
    return v->unison ? level >> 1 : level;
}

/* Off the audio path, for a play-style page (modules/playstyle): what a value means. Times in microseconds
 * (glide 0: off), sustain in 1/1000, detune in 1/10 cent, bend range in semitones, the mode as jim_voice_mode. */
uint32_t jim_voice_shown(unsigned setting, q15 value);

#endif
