/*
 * Twin (E344): two pattern sequencers, a and b, played together from the keyboard, a note effect.
 *
 * The keys: the keyboard's left half (F3-E4 at octave 0) picks one of sequencer a's 12 patterns, its right half (F4-E5)
 * one of b's, a pattern a key. Both play at once on the transport's clock, a step on each step of the shared grid.
 *   - Latch off: a pattern plays while its key is held. Holding another key of the same half plays that one instead;
 *     letting it go returns to the one still held, or to silence.
 *   - Latch on: a key starts its pattern and it plays on; the same key again stops it; another key of the half
 *     replaces it. White's click stops every latched pattern.
 *   - A pattern chosen while its half is silent starts from its first step on the next step of the grid. One chosen
 *     while another of its half plays takes over in place: each pattern's place is the steps since the half started,
 *     counted round its own length (so a held key's pattern is a fill that keeps time, and letting it go returns to
 *     the first pattern where it would have been).
 *
 * Editing: the pattern picked last (a key without shift) is the one edited, its first step the cursor.
 *   - Shift + a key writes that note to the cursor's step and moves on (step recording); a pattern grows as it is
 *     written past its end, up to 16 steps. Shift + > writes a rest; shift + < removes the last step.
 *   - < and > move the cursor. With shift the encoders edit: blue the pattern's length, green the step's velocity,
 *     white its note, orange its length (a quarter of a step to a full step, or a tie: the note before goes on);
 *     shift + white's click makes the step a rest, or a note again.
 *
 * Each sequencer plays one note at a time; a step's note ends after its length or when the next step plays. The
 * transposition moves both. Steps fall on the clock's ticks (jim/dsp/tick.h, 96 a beat), counted from the bar's start
 * in pairs, the second of each pair later with swing (50% none, 75% the most), and the song's groove holds them back
 * as it says (ADR 0014): the same notes at the same frames whatever the host's block size.
 *
 * The keys are told apart by note number: the module isn't told the keyboard's octave, so the halves are the
 * keyboard's at octave 0 (and at +2 and -2); at an odd octave they swap. On the drum channel (notes 36-59) they don't
 * fall on the keyboard's halves: twin is meant for the synth channel (E344).
 *
 * The audio path does no division: the settings' arithmetic is done when they change (handle_event).
 */
#include "jim/engines/twin.h"

#include <stddef.h>

#include "jim/dsp/groove.h"
#include "jim/dsp/tick.h"
#include "jim/gfx.h"
#include "jim/ui.h"

#define NO_NOTE 0xFFu
#define HALVES 2u
#define REC_MAX 4u     /* keys held while recording, each heard while held */
#define PENDING_MAX 8u /* notes given at the next chunk's first frame: auditions, a stop's ends */
#define STEP_CHOICES 8u
#define TRANSPOSE_CHOICES 25u
#define LEGATO 0xFFFFu /* a note's ticks left: until the next step plays */
#define GATE_RECORDED 3u /* a step written from a key: three quarters of a step */
#define VELOCITY_MIN 3u
#define VELOCITY_STEP 4  /* a velocity detent */
/* Velocities are kept as v | 3 (32 levels), so the saved two bytes a step hold them exactly. */
#define VELOCITY(v) ((uint8_t)(((v) ? (v) : 127u) | 3u))

static const uint8_t step_ticks[STEP_CHOICES] = { 96, 64, 48, 32, 24, 16, 12, 8 };
static const char *const step_names[STEP_CHOICES + 1] = { "1/4", "1/4T", "1/8", "1/8T", "1/16", "1/16T", "1/32",
                                                          "1/32T", 0 };
static const char *const latch_names[] = { "off", "on", 0 };
static const char *const transpose_names[TRANSPOSE_CHOICES + 1] = {
    "-12", "-11", "-10", "-9", "-8", "-7", "-6", "-5", "-4", "-3", "-2", "-1", "0",
    "+1",  "+2",  "+3",  "+4", "+5", "+6", "+7", "+8", "+9", "+10", "+11", "+12", 0,
};
static const char *const gate_names[] = { "", "1/4", "1/2", "3/4", "full", "tie" };

typedef struct twin_step {
    uint8_t note;     /* MIDI note */
    uint8_t velocity; /* 3..127, | JIM_TWIN_REST for a rest */
    uint8_t gate;     /* 1..JIM_TWIN_GATE_FULL quarters of a step, or JIM_TWIN_GATE_TIE */
} twin_step;

typedef struct twin_half {
    uint8_t held[JIM_TWIN_PATTERNS]; /* the patterns whose keys are held, the last pressed last */
    uint8_t held_ids[JIM_TWIN_PATTERNS]; /* each held key's note id (JIM_NOTE_ID): the notes its pattern plays carry it */
    uint8_t held_count;
    int8_t latched;  /* the pattern latch keeps playing, or -1 */
    uint8_t latched_id; /* the id of the key that latched it */
    int8_t playing;  /* the pattern it plays, or -1 */
    uint8_t phase[JIM_TWIN_STEPS]; /* steps since it started, counted round each length (1-16): the next step of a
                                    * pattern of length L is phase[L - 1] */
    uint8_t played;  /* the step played last (for the screen) */
    uint8_t sounding; /* its note sounding, or NO_NOTE */
    uint8_t sounding_id; /* that note's id */
    uint16_t gate_left; /* that note's ticks left, or LEGATO */
} twin_half;

typedef struct twin_state {
    /* the patterns */
    uint8_t length[HALVES][JIM_TWIN_PATTERNS];
    twin_step step[HALVES][JIM_TWIN_PATTERNS][JIM_TWIN_STEPS];
    /* the settings */
    uint8_t step_choice;
    uint8_t swing_pct; /* 50..75 */
    int8_t transpose;  /* -12..12 */
    uint8_t latch;
    uint16_t pair;     /* ticks in two steps */
    uint16_t swung;    /* the second step's tick in the pair */
    /* editing */
    uint8_t edit_half, edit_pattern, cursor;
    uint8_t rec_keys[REC_MAX]; /* keys held while recording, NO_NOTE where none */
    uint8_t rec_ids[REC_MAX];  /* each one's id as it came (JIM_NOTE_ID) */
    /* playing */
    twin_half half[HALVES];
    jim_event pending[PENDING_MAX];
    uint8_t pending_count;
    jim_tick_reader reader;
    const jim_clock *clock;
    const jim_groove *groove;  /* the song's (the transport service's, ADR 0014); null without a host */
    jim_groove_queue queued;   /* grid steps the groove holds back */
    jim_groove_hit hit;        /* the groove of the step playing: its velocity */
} twin_state;

/* ---- the patterns it starts with: a's low and rhythmic, b's melodic, all in C minor (white transposes) ---- */

/* A step in the table: a note, its velocity and its length in quarters; a rest; a tie. */
#define N(n, v, g) { (n), (v), (g) }
#define R { 0, JIM_TWIN_REST | 99u, 2 }
#define T { 0, 99u, JIM_TWIN_GATE_TIE }
enum { C1 = 24, G1 = 31, Ab1 = 32, Bb1 = 34, C2 = 36, Eb2 = 39, F2 = 41, G2 = 43, Bb2 = 46, C3 = 48,
       C4 = 60, D4 = 62, Eb4 = 63, F4 = 65, G4 = 67, Bb4 = 70, C5 = 72, Eb5 = 75, G5 = 79, C6 = 84 };
#define HI 127u /* an accent */
#define MID 99u
#define LO 71u

typedef struct twin_pattern {
    uint8_t length;
    twin_step step[JIM_TWIN_STEPS];
} twin_pattern;

static const twin_pattern defaults[HALVES][JIM_TWIN_PATTERNS] = {
    { /* a: bass and rhythm */
      { 16, { N(C2, HI, 2), R, R, R, N(C2, HI, 2), R, R, R, N(C2, HI, 2), R, R, R, N(C2, HI, 2), R, R, R } },
      { 16, { N(C2, HI, 2), R, N(C3, MID, 2), R, N(C2, HI, 2), R, N(C3, MID, 2), R, N(C2, HI, 2), R, N(C3, MID, 2), R,
              N(C2, HI, 2), R, N(C3, MID, 2), R } },
      { 16, { R, R, N(C2, HI, 2), R, R, R, N(C2, HI, 2), R, R, R, N(C2, HI, 2), R, R, R, N(C2, HI, 2), R } },
      { 16, { N(C2, HI, 2), N(C2, LO, 2), N(C3, MID, 2), N(C2, LO, 2), N(C2, HI, 2), N(C2, LO, 2), N(C3, MID, 2),
              N(C2, LO, 2), N(C2, HI, 2), N(C2, LO, 2), N(C3, MID, 2), N(C2, LO, 2), N(C2, HI, 2), N(C2, LO, 2),
              N(Eb2, MID, 2), N(G2, LO, 2) } },
      { 16, { N(C2, HI, 3), R, R, N(G2, MID, 3), R, R, N(C2, MID, 3), R, N(Bb1, HI, 3), R, R, N(F2, MID, 3), R, R,
              N(Bb1, MID, 3), R } },
      { 16, { N(C2, HI, 2), R, R, N(C2, MID, 1), R, R, N(Eb2, HI, 2), R, N(F2, MID, 2), R, N(C2, LO, 1), R,
              N(Bb1, HI, 2), R, N(G1, MID, 2), R } },
      { 8, { N(C2, HI, 4), N(Eb2, MID, 4), N(F2, MID, 4), N(G2, MID, 4), N(Bb2, HI, 4), N(G2, MID, 4), N(F2, MID, 4),
             N(Eb2, MID, 4) } },
      { 8, { N(C2, HI, 2), R, R, N(C2, MID, 2), R, R, N(C2, HI, 2), R } },
      { 16, { N(C2, MID, 4), T, T, T, N(Ab1, MID, 4), T, T, T, N(Bb1, MID, 4), T, T, T, N(G1, MID, 4), T, T, T } },
      { 16, { N(C2, HI, 1), N(C2, LO, 2), N(C3, HI, 2), R, N(Eb2, MID, 4), N(C2, LO, 1), R, N(Bb1, HI, 2),
              N(C2, MID, 2), R, N(G2, HI, 1), N(C2, LO, 2), N(F2, MID, 4), R, N(Eb2, HI, 2), N(C3, MID, 1) } },
      { 3, { N(C2, HI, 2), N(Eb2, MID, 2), N(G2, MID, 2) } },
      { 5, { N(C2, HI, 2), R, N(C3, MID, 2), R, N(G2, MID, 2) } },
    },
    { /* b: melodies and their variations */
      { 8, { N(C4, HI, 2), N(Eb4, MID, 2), N(G4, MID, 2), N(Bb4, MID, 2), N(C5, HI, 2), N(Bb4, MID, 2), N(G4, MID, 2),
             N(Eb4, MID, 2) } },
      { 4, { N(C5, HI, 2), N(G4, MID, 2), N(Eb4, MID, 2), N(C4, MID, 2) } },
      { 16, { N(G4, HI, 3), R, N(Eb4, MID, 3), N(F4, MID, 3), N(G4, HI, 3), R, N(Bb4, MID, 3), N(G4, MID, 3),
              N(F4, HI, 3), R, N(Eb4, MID, 3), N(C4, MID, 3), N(Eb4, HI, 3), R, N(F4, MID, 4), T } },
      { 16, { R, R, N(G4, HI, 1), R, R, R, N(G4, MID, 1), R, R, R, N(G4, HI, 1), R, R, N(G4, MID, 1), R, R } },
      { 8, { N(C5, HI, 2), N(Bb4, LO, 2), N(C5, MID, 2), N(Bb4, LO, 2), N(C5, HI, 2), N(G4, LO, 2), N(C5, MID, 2),
             N(Bb4, LO, 2) } },
      { 16, { N(Eb4, HI, 3), R, N(F4, MID, 3), R, N(G4, MID, 3), R, N(Bb4, MID, 3), R, N(C5, HI, 3), R,
              N(Bb4, MID, 3), R, N(G4, MID, 3), R, N(F4, MID, 3), R } },
      { 16, { N(C6, HI, 1), R, R, N(G5, MID, 1), R, R, N(Eb5, MID, 1), R, R, N(C5, HI, 1), R, R, N(Bb4, MID, 1), R,
              N(G4, LO, 1), R } },
      { 16, { N(G4, MID, 4), T, T, T, N(F4, MID, 4), T, T, T, N(Eb4, MID, 4), T, T, T, N(D4, MID, 4), T, T, T } },
      { 16, { R, R, R, R, R, R, R, R, N(C5, HI, 2), N(Bb4, MID, 2), N(G4, MID, 2), N(F4, MID, 2), N(G4, HI, 4), T, R,
              R } },
      { 8, { N(C4, HI, 2), N(G4, MID, 2), N(Eb5, HI, 1), N(C5, MID, 2), N(F4, LO, 2), N(Bb4, MID, 2), N(G4, HI, 1),
             N(Eb4, LO, 2) } },
      { 7, { N(C5, HI, 2), N(G4, MID, 2), N(Eb4, MID, 2), N(G4, MID, 2), N(C5, HI, 2), N(Eb5, MID, 2),
             N(G5, MID, 2) } },
      { 4, { N(C5, HI, 1), R, N(C6, MID, 1), R } },
    },
};

/* ---- the settings ---- */

static uint32_t choice(q15 value, uint32_t n)
{
    /* The host sends floor(i * Q15_MAX / (n - 1)) for the i-th of n: times n - 1 that is i * 2^15 less under 2^15, so
     * rounding by 2^15 gives i back (n < 128), with a multiply and a shift, no division. */
    const uint32_t v = value < 0 ? 0u : (uint32_t)value;
    const uint32_t i = (v * (n - 1u) + 16384u) >> 15;
    return i < n ? i : n - 1u;
}

static void timing(twin_state *s)
{
    s->pair = (uint16_t)(2u * step_ticks[s->step_choice]);
    s->swung = (uint16_t)((s->pair * s->swing_pct * 41944u) >> 22); /* / 100, exact below 14,400 * 2 */
}

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    twin_state *s = state;
    for (uint32_t h = 0; h < HALVES; h++) {
        for (uint32_t p = 0; p < JIM_TWIN_PATTERNS; p++) {
            const twin_pattern *d = &defaults[h][p];
            uint8_t last = d->step[0].note;
            s->length[h][p] = d->length;
            for (uint32_t i = 0; i < JIM_TWIN_STEPS; i++) {
                twin_step st = i < d->length ? d->step[i] : (twin_step){ 0, JIM_TWIN_REST | MID, 2 };
                if ((st.velocity & JIM_TWIN_REST) || st.gate == JIM_TWIN_GATE_TIE) {
                    st.note = last; /* a rest keeps a note for when it becomes one again */
                }
                last = st.note;
                st.velocity = (uint8_t)((st.velocity & JIM_TWIN_REST) | VELOCITY(st.velocity & 0x7Fu));
                s->step[h][p][i] = st;
            }
        }
        s->half[h].latched = -1;
        s->half[h].playing = -1;
        s->half[h].sounding = NO_NOTE;
    }
    for (uint32_t i = 0; i < REC_MAX; i++) {
        s->rec_keys[i] = NO_NOTE;
    }
    s->step_choice = 4; /* 1/16 */
    s->swing_pct = 50;
    s->clock = config && config->transport ? &config->transport->state->clock : NULL;
    s->groove = config && config->transport ? &config->transport->state->groove : NULL;
    s->hit.scale = JIM_GROOVE_UNITY;
    timing(s);
}

/* ---- the keys ---- */

/* A note's key, 0-23, from the keyboard's first at octave 0 (whole octaves fold onto it). */
static uint32_t key_of(uint8_t note)
{
    int k = (int)note - (int)JIM_TWIN_FIRST_KEY;
    while (k < 0) {
        k += 24;
    }
    while (k >= 24) {
        k -= 24;
    }
    return (uint32_t)k;
}

static void pend(twin_state *s, uint8_t type, uint8_t note, uint8_t velocity, uint8_t id)
{
    if (s->pending_count < PENDING_MAX) {
        jim_event *e = &s->pending[s->pending_count++];
        e->frame = 0;
        e->type = type;
        e->note = note;
        e->velocity = velocity;
        e->param = 0;
        e->value = id;
    }
}

static void held_remove(twin_half *v, uint8_t pattern)
{
    for (uint8_t i = 0; i < v->held_count; i++) {
        if (v->held[i] == pattern) {
            for (uint8_t j = i; j + 1u < v->held_count; j++) {
                v->held[j] = v->held[j + 1u];
                v->held_ids[j] = v->held_ids[j + 1u];
            }
            v->held_count--;
            return;
        }
    }
}

static twin_step *edited(twin_state *s)
{
    return &s->step[s->edit_half][s->edit_pattern][s->cursor];
}

/* The cursor's last place: the step after the pattern's end (to write the next), within the 16. */
static uint8_t cursor_max(const twin_state *s)
{
    const uint8_t len = s->length[s->edit_half][s->edit_pattern];
    return len < JIM_TWIN_STEPS ? len : (uint8_t)(JIM_TWIN_STEPS - 1u);
}

/* The cursor's step written: the pattern grows to hold it, and the cursor moves on (after the 16th, to the first). */
static void written(twin_state *s)
{
    uint8_t *len = &s->length[s->edit_half][s->edit_pattern];
    if (s->cursor + 1u > *len) {
        *len = (uint8_t)(s->cursor + 1u);
    }
    s->cursor = s->cursor + 1u < JIM_TWIN_STEPS ? (uint8_t)(s->cursor + 1u) : 0u;
}

static void record(twin_state *s, const jim_event *e)
{
    uint32_t free = REC_MAX;
    for (uint32_t i = 0; i < REC_MAX; i++) {
        if (s->rec_keys[i] == e->note) {
            return; /* held already */
        }
        free = s->rec_keys[i] == NO_NOTE && free == REC_MAX ? i : free;
    }
    if (free == REC_MAX) {
        return; /* a fifth key at once: neither written nor heard */
    }
    twin_step *st = edited(s);
    st->note = e->note;
    st->velocity = VELOCITY(e->velocity);
    st->gate = GATE_RECORDED;
    written(s);
    s->rec_keys[free] = e->note;
    s->rec_ids[free] = JIM_NOTE_ID(e);
    pend(s, JIM_EVENT_NOTE_ON, e->note, st->velocity, s->rec_ids[free]);
}

static void note_on(twin_state *s, const jim_event *e)
{
    if (e->param & JIM_NOTE_SHIFT) {
        record(s, e);
        return;
    }
    const uint32_t k = key_of(e->note);
    const uint8_t h = k >= JIM_TWIN_PATTERNS, p = (uint8_t)(k - h * JIM_TWIN_PATTERNS);
    twin_half *v = &s->half[h];
    s->edit_half = h;
    s->edit_pattern = p;
    s->cursor = 0;
    if (s->latch) {
        v->latched = v->latched == (int8_t)p ? -1 : (int8_t)p;
        v->latched_id = JIM_NOTE_ID(e);
        return;
    }
    held_remove(v, p);
    v->held_ids[v->held_count] = JIM_NOTE_ID(e);
    v->held[v->held_count++] = p;
}

static void note_off(twin_state *s, const jim_event *e)
{
    for (uint32_t i = 0; i < REC_MAX; i++) {
        if (s->rec_keys[i] == e->note) { /* a recorded key let go: its audition ends */
            s->rec_keys[i] = NO_NOTE;
            pend(s, JIM_EVENT_NOTE_OFF, e->note, 0, s->rec_ids[i]);
            return;
        }
    }
    const uint32_t k = key_of(e->note);
    const uint8_t h = k >= JIM_TWIN_PATTERNS;
    held_remove(&s->half[h], (uint8_t)(k - h * JIM_TWIN_PATTERNS));
}

static void key(twin_state *s, const jim_event *e)
{
    if (!e->velocity) {
        return; /* key-ups do nothing */
    }
    const int shift = e->note != 0;
    uint8_t *len = &s->length[s->edit_half][s->edit_pattern];
    if (e->param == JIM_MKEY_RIGHT) {
        if (shift) { /* a rest at the cursor */
            edited(s)->velocity |= JIM_TWIN_REST;
            if (edited(s)->gate == JIM_TWIN_GATE_TIE) {
                edited(s)->gate = GATE_RECORDED;
            }
            written(s);
        } else if (s->cursor < cursor_max(s)) {
            s->cursor++;
        }
    } else if (e->param == JIM_MKEY_LEFT) {
        if (shift) { /* the last step removed */
            if (*len > 1u) {
                (*len)--;
            }
            s->cursor = s->cursor > cursor_max(s) ? cursor_max(s) : s->cursor;
        } else if (s->cursor) {
            s->cursor--;
        }
    }
}

static int clamp(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static void turn(twin_state *s, uint8_t p, int d)
{
    uint8_t *len = &s->length[s->edit_half][s->edit_pattern];
    twin_step *st = edited(s);
    const int on_step = s->cursor < *len;
    switch (p) {
    case JIM_TWIN_PARAM_LENGTH:
        *len = (uint8_t)clamp(*len + d, 1, (int)JIM_TWIN_STEPS);
        s->cursor = s->cursor > cursor_max(s) ? cursor_max(s) : s->cursor;
        break;
    case JIM_TWIN_PARAM_VELOCITY:
        if (on_step) {
            const int v = clamp((st->velocity & 0x7F) + d * VELOCITY_STEP, (int)VELOCITY_MIN, 127);
            st->velocity = (uint8_t)((st->velocity & JIM_TWIN_REST) | VELOCITY((uint8_t)v));
        }
        break;
    case JIM_TWIN_PARAM_NOTE:
        if (on_step) { /* a note again, if it was a rest or a tie */
            st->note = (uint8_t)clamp(st->note + d, 0, 127);
            st->velocity &= (uint8_t)~JIM_TWIN_REST;
            st->gate = st->gate == JIM_TWIN_GATE_TIE ? GATE_RECORDED : st->gate;
        }
        break;
    case JIM_TWIN_PARAM_GATE:
        if (on_step) {
            st->gate = (uint8_t)clamp(st->gate + d, 1, (int)JIM_TWIN_GATE_TIE);
        }
        break;
    default: break;
    }
}

static void set_param(twin_state *s, uint8_t p, q15 v)
{
    switch (p) {
    case JIM_TWIN_PARAM_STEP: s->step_choice = (uint8_t)choice(v, STEP_CHOICES); break;
    case JIM_TWIN_PARAM_SWING: s->swing_pct = (uint8_t)(50u + choice(v, 26u)); break;
    case JIM_TWIN_PARAM_TRANSPOSE: s->transpose = (int8_t)((int)choice(v, TRANSPOSE_CHOICES) - 12); break;
    case JIM_TWIN_PARAM_LATCH:
        s->latch = (uint8_t)choice(v, 2u);
        if (!s->latch) { /* latch off: what it kept playing stops */
            s->half[0].latched = s->half[1].latched = -1;
        }
        break;
    default: break;
    }
    timing(s);
}

static void stop_all(twin_state *s)
{
    jim_groove_clear(&s->queued);
    for (uint32_t h = 0; h < HALVES; h++) {
        twin_half *v = &s->half[h];
        if (v->sounding != NO_NOTE) {
            pend(s, JIM_EVENT_NOTE_OFF, v->sounding, 0, v->sounding_id);
        }
        v->sounding = NO_NOTE;
        v->held_count = 0;
        v->latched = v->playing = -1;
    }
    for (uint32_t i = 0; i < REC_MAX; i++) {
        if (s->rec_keys[i] != NO_NOTE) {
            pend(s, JIM_EVENT_NOTE_OFF, s->rec_keys[i], 0, s->rec_ids[i]);
            s->rec_keys[i] = NO_NOTE;
        }
    }
}

static void handle_event(void *state, const jim_event *e)
{
    twin_state *s = state;
    switch (e->type) {
    case JIM_EVENT_NOTE_ON: note_on(s, e); break;
    case JIM_EVENT_NOTE_OFF: note_off(s, e); break;
    case JIM_EVENT_KEY: key(s, e); break;
    case JIM_EVENT_PARAM: set_param(s, e->param, e->value); break;
    case JIM_EVENT_TURN: turn(s, e->param, e->value); break;
    case JIM_EVENT_TAP:
        if (e->param == JIM_TWIN_TAP_ALL_OFF) {
            s->half[0].latched = s->half[1].latched = -1;
        } else if (e->param == JIM_TWIN_TAP_REST && s->cursor < s->length[s->edit_half][s->edit_pattern]) {
            twin_step *st = edited(s);
            st->velocity ^= JIM_TWIN_REST;
            st->gate = st->gate == JIM_TWIN_GATE_TIE ? GATE_RECORDED : st->gate;
        }
        break;
    case JIM_EVENT_STOP: stop_all(s); break;
    default: break;
    }
}

/* ---- playing ---- */

static uint32_t emit(jim_event *out, uint32_t n, uint32_t max, uint32_t frame, uint8_t type, uint8_t note,
                     uint8_t velocity, uint8_t id)
{
    if (n < max) {
        out[n].frame = frame;
        out[n].type = type;
        out[n].note = note;
        out[n].velocity = velocity;
        out[n].param = 0;
        out[n].value = id;
        n++;
    }
    return n;
}

static uint32_t end_note(twin_half *v, jim_event *out, uint32_t n, uint32_t max, uint32_t frame)
{
    if (v->sounding != NO_NOTE) {
        n = emit(out, n, max, frame, JIM_EVENT_NOTE_OFF, v->sounding, 0, v->sounding_id);
        v->sounding = NO_NOTE;
    }
    return n;
}

/* The pattern a half is to play: the key held last, else the latched one, else none. */
static int wanted(const twin_half *v)
{
    return v->held_count ? v->held[v->held_count - 1u] : v->latched;
}

/* A step of the grid for half `h`: the pattern it is to play now, and its next step. */
static uint32_t half_step(twin_state *s, uint32_t h, jim_event *out, uint32_t n, uint32_t max, uint32_t frame)
{
    twin_half *v = &s->half[h];
    const int w = wanted(v);
    if (w != v->playing) {
        if (v->playing < 0) {
            for (uint32_t i = 0; i < JIM_TWIN_STEPS; i++) {
                v->phase[i] = 0; /* from silence: from its first step */
            }
        }
        v->playing = (int8_t)w; /* from another pattern: in its place */
    }
    if (w < 0) {
        return v->gate_left == LEGATO ? end_note(v, out, n, max, frame) : n; /* a shorter note ends by itself */
    }
    const uint8_t len = s->length[h][w];
    const twin_step st = s->step[h][w][v->phase[len - 1u]];
    v->played = v->phase[len - 1u];
    for (uint32_t i = 0; i < JIM_TWIN_STEPS; i++) { /* every length's count moves on, so each pattern keeps its place */
        v->phase[i] = v->phase[i] < i ? (uint8_t)(v->phase[i] + 1u) : 0u;
    }
    if (st.gate == JIM_TWIN_GATE_TIE) {
        v->gate_left = v->sounding != NO_NOTE ? (uint16_t)LEGATO : v->gate_left; /* the note before goes on */
        return n;
    }
    n = end_note(v, out, n, max, frame);
    if (st.velocity & JIM_TWIN_REST) {
        return n;
    }
    const uint8_t note = (uint8_t)clamp(st.note + s->transpose, 0, 127);
    twin_half *other = &s->half[h ^ 1u];
    if (other->sounding == note) { /* the other half's note of the same number: it ends first, so each end matches */
        n = end_note(other, out, n, max, frame);
    }
    const uint8_t id = v->held_count ? v->held_ids[v->held_count - 1u] : v->latched_id;
    n = emit(out, n, max, frame, JIM_EVENT_NOTE_ON, note, jim_groove_velocity(st.velocity, s->hit), id);
    v->sounding = note;
    v->sounding_id = id;
    v->gate_left = st.gate >= JIM_TWIN_GATE_FULL ? (uint16_t)LEGATO
                                                 : (uint16_t)((step_ticks[s->step_choice] * st.gate) >> 2);
    return n;
}

static uint32_t notes(void *state, uint32_t frames, jim_event *out, uint32_t max)
{
    twin_state *s = state;
    uint32_t n = 0;
    for (uint8_t i = 0; i < s->pending_count; i++) {
        if (n < max) {
            out[n++] = s->pending[i];
        }
    }
    s->pending_count = 0;
    uint32_t ticks[8], at[8];
    const jim_clock *c = s->clock;
    const uint32_t k = c ? jim_tick_read(&s->reader, c->tick, c->tick_fraction, c->frames_per_tick_q16, frames, ticks,
                                         at, 8)
                         : jim_tick_read_own(&s->reader, frames, ticks, at, 8);
    for (uint32_t t = 0; t < k; t++) {
        for (uint32_t h = 0; h < HALVES; h++) { /* notes whose length has run out */
            twin_half *v = &s->half[h];
            if (v->sounding != NO_NOTE && v->gate_left != LEGATO && !--v->gate_left) {
                n = end_note(v, out, n, max, at[t]);
            }
        }
        uint32_t pair_tick;
        jim_tick_grid_place(ticks[t], s->pair, s->swung, &pair_tick);
        const int due = pair_tick == 0 || pair_tick == s->swung;
        /* a grid step due now plays when the song's groove says (ADR 0014): at once with none */
        if (due && !jim_groove_push(&s->queued, s->groove, ticks[t], c ? c->beats_per_bar : 4u, &s->hit)) {
            for (uint32_t h = 0; h < HALVES; h++) {
                n = half_step(s, h, out, n, max, at[t]);
            }
        }
        while (jim_groove_take(&s->queued, ticks[t], &s->hit)) {
            for (uint32_t h = 0; h < HALVES; h++) {
                n = half_step(s, h, out, n, max, at[t]);
            }
        }
    }
    return n;
}

/* ---- presets (ADR 0009): the patterns; the settings are the host's values ----
 * Version 1: for each of a's 12 patterns then b's, its length, then each step in two bytes: its note with the rest bit
 * (0x80) above it, then its length (1-5) in the top three bits over its velocity / 4 (velocities are kept as v | 3).
 * 24 + 2 x 384 = 792 bytes at most. */
static JIM_COLD uint32_t save(const void *state, void *out, uint32_t max)
{
    const twin_state *s = state;
    uint8_t *o = out;
    uint32_t bytes = 0;
    for (uint32_t h = 0; h < HALVES; h++) {
        for (uint32_t p = 0; p < JIM_TWIN_PATTERNS; p++) {
            const uint32_t len = s->length[h][p];
            if (bytes + 1u + 2u * len > max) {
                return 0;
            }
            o[bytes++] = (uint8_t)len;
            for (uint32_t i = 0; i < len; i++) {
                const twin_step *st = &s->step[h][p][i];
                o[bytes++] = (uint8_t)((st->note & 0x7Fu) | (st->velocity & JIM_TWIN_REST));
                o[bytes++] = (uint8_t)(st->gate << 5 | (st->velocity & 0x7Fu) >> 2);
            }
        }
    }
    return bytes;
}

static JIM_COLD int load(void *state, const void *in, uint32_t bytes, uint16_t version)
{
    twin_state *s = state;
    const uint8_t *b = in;
    if (version != 1u) {
        return -1;
    }
    uint32_t at = 0;
    for (uint32_t p = 0; p < HALVES * JIM_TWIN_PATTERNS; p++) { /* check it all before anything changes */
        if (at >= bytes || b[at] < 1u || b[at] > JIM_TWIN_STEPS || at + 1u + 2u * b[at] > bytes) {
            return -1;
        }
        for (uint32_t i = 0; i < b[at]; i++) {
            const uint32_t gate = b[at + 2u + 2u * i] >> 5;
            if (gate < 1u || gate > JIM_TWIN_GATE_TIE) {
                return -1;
            }
        }
        at += 1u + 2u * b[at];
    }
    if (at != bytes) {
        return -1;
    }
    at = 0;
    for (uint32_t h = 0; h < HALVES; h++) {
        for (uint32_t p = 0; p < JIM_TWIN_PATTERNS; p++) {
            s->length[h][p] = b[at++];
            for (uint32_t i = 0; i < s->length[h][p]; i++) {
                twin_step *st = &s->step[h][p][i];
                st->note = b[at] & 0x7Fu;
                st->velocity = (uint8_t)((b[at] & JIM_TWIN_REST) | (uint32_t)(b[at + 1u] & 31u) << 2 | 3u);
                st->gate = b[at + 1u] >> 5;
                at += 2u;
            }
        }
    }
    s->cursor = s->cursor > cursor_max(s) ? cursor_max(s) : s->cursor;
    return 0;
}

/* ---- the page ---- */

static JIM_COLD int animating(const void *state)
{
    const twin_state *s = state;
    return s->half[0].playing >= 0 || s->half[1].playing >= 0 || s->half[0].sounding != NO_NOTE ||
           s->half[1].sounding != NO_NOTE;
}

static JIM_COLD void note_name(char *out, int max, uint8_t note)
{
    static const char *const names[12] = { "c", "c#", "d", "d#", "e", "f", "f#", "g", "g#", "a", "a#", "b" };
    char octave[4];
    jim_str_copy(out, max, names[note % 12u]);
    jim_decimal(octave, (int32_t)(note / 12u) - 1);
    jim_str_append(out, max, octave);
}

/* A pattern's name: "a1" to "b12". */
static JIM_COLD void pattern_name(char *out, int max, uint32_t h, uint32_t p)
{
    char n[4];
    jim_str_copy(out, max, h ? "b" : "a");
    jim_decimal(n, (int32_t)p + 1);
    jim_str_append(out, max, n);
}

static JIM_COLD int place_of(uint32_t i, uint32_t n)
{
    return n > 1u ? (int)(i * 1000u / (n - 1u)) : 0;
}

/* A block's words and gauge (issue #30, "Blocks"): "1/16", "50%", "+3", "off"; with shift the edited
 * pattern's and step's: "16", "99", "c4", "3/4" ("-" past the pattern's end, "rest"). */
static JIM_COLD int show(const void *state, uint32_t param, char *text, uint32_t max)
{
    const twin_state *s = state;
    const twin_step *st = &s->step[s->edit_half][s->edit_pattern][s->cursor];
    const uint32_t len = s->length[s->edit_half][s->edit_pattern];
    const int on_step = s->cursor < len;
    char n[8];
    switch (param) {
    case JIM_TWIN_PARAM_STEP:
        jim_str_copy(text, (int)max, step_names[s->step_choice]);
        return place_of(s->step_choice, STEP_CHOICES);
    case JIM_TWIN_PARAM_SWING:
        jim_decimal(text, s->swing_pct);
        jim_str_append(text, (int)max, "%");
        return ((int)s->swing_pct - 50) * 1000 / 25;
    case JIM_TWIN_PARAM_TRANSPOSE:
        jim_str_copy(text, (int)max, transpose_names[s->transpose + 12]);
        return place_of((uint32_t)(s->transpose + 12), TRANSPOSE_CHOICES);
    case JIM_TWIN_PARAM_LATCH:
        jim_str_copy(text, (int)max, latch_names[s->latch]);
        return place_of(s->latch, 2u);
    case JIM_TWIN_PARAM_LENGTH:
        jim_decimal(text, (int32_t)len);
        return place_of(len - 1u, JIM_TWIN_STEPS);
    case JIM_TWIN_PARAM_VELOCITY:
        if (!on_step || st->gate == JIM_TWIN_GATE_TIE || (st->velocity & JIM_TWIN_REST)) {
            jim_str_copy(text, (int)max, "-");
            return -1;
        }
        jim_decimal(text, st->velocity & 0x7F);
        return (int)(st->velocity & 0x7Fu) * 1000 / 127;
    case JIM_TWIN_PARAM_NOTE:
        if (!on_step || st->gate == JIM_TWIN_GATE_TIE) {
            jim_str_copy(text, (int)max, on_step ? "tie" : "-");
            return -1;
        }
        if (st->velocity & JIM_TWIN_REST) {
            jim_str_copy(text, (int)max, "rest");
            return -1;
        }
        note_name(n, sizeof n, st->note);
        jim_str_copy(text, (int)max, n);
        return (int)st->note * 1000 / 127;
    case JIM_TWIN_PARAM_GATE:
        if (!on_step) {
            jim_str_copy(text, (int)max, "-");
            return -1;
        }
        jim_str_copy(text, (int)max, gate_names[st->gate]);
        return place_of(st->gate - 1u, JIM_TWIN_GATE_TIE);
    default:
        return -2;
    }
}

/* The picture over the blocks. Along the top, each sequencer's 12 patterns as the keys of its half, a on the left and
 * b on the right: the one playing lit, a latched one dim, the one edited underlined. Below, the edited pattern's 16
 * steps: a bar at each note's pitch, as long as the note and as bright as its velocity (a tie joins the bar before),
 * the step playing in the accent colour, the cursor under its step; past the pattern's end only a line. Records
 * "twin.a" and "twin.b" (the pattern each plays, "-" for none), "twin.edit", "twin.cursor", "twin.steps" and the
 * settings ("twin.step": "1/16", "twin.latch": "off"). */
static JIM_COLD void visual(const void *state, const struct jim_canvas *canvas, int x0, int y0, int x1, int y1)
{
    const twin_state *s = state;
    const jim_canvas *c = canvas;
    const int w = x1 - x0;
    char text[24];

    /* the patterns: each half's twelve keys as a keyboard's, F to E, a's left, b's right */
    static const int8_t white_of[JIM_TWIN_PATTERNS] = { 0, -1, 1, -2, 2, -3, 3, 4, -5, 5, -6, 6 }; /* < 0: black,
                                                                                                  * after white -k-1 */
    const int label_w = JIM_GLYPH_ADVANCE + 4, gap = 12;
    const int ww = ((w - gap) / 2 - label_w) / 7, bw = ww * 3 / 5;
    const int ky = y0 + 2, kh = 14, bh = 8;
    for (uint32_t h = 0; h < HALVES; h++) {
        const twin_half *v = &s->half[h];
        const int hx = x0 + (int)h * (w + gap) / 2;
        jim_text(c, hx, ky + kh - JIM_GLYPH_H, 1, h ? "b" : "a", JIM_UI_DIM);
        for (int black = 0; black < 2; black++) { /* the white keys, then the black over them */
            for (uint32_t p = 0; p < JIM_TWIN_PATTERNS; p++) {
                const int wi = white_of[p];
                if ((wi < 0) != black) {
                    continue;
                }
                const int kx = black ? hx + label_w + (-wi) * ww - bw / 2 : hx + label_w + wi * ww;
                const int kx1 = kx + (black ? bw : ww - 1), ky1 = ky + (black ? bh : kh);
                const jim_rgb565 lit = v->playing == (int)p ? JIM_UI_TEXT : v->latched == (int)p ? JIM_UI_DIM : 0;
                if (black) {
                    jim_fill(c, kx - 1, ky, kx1 + 1, ky1 + 1, JIM_BLACK); /* a gap round it */
                    jim_fill(c, kx, ky, kx1, ky1, lit ? lit : JIM_UI_LINE);
                } else if (lit) {
                    jim_fill(c, kx, ky, kx1, ky1, lit);
                } else {
                    jim_frame(c, kx, ky, kx1, ky1, JIM_UI_LINE);
                }
                if (s->edit_half == h && s->edit_pattern == p) { /* the pattern edited: a line under its key */
                    jim_fill(c, kx, ky + kh + 2, kx1, ky + kh + 4, JIM_UI_TEXT);
                }
            }
        }
        if (v->playing >= 0) {
            pattern_name(text, sizeof text, h, (uint32_t)v->playing);
        } else {
            jim_str_copy(text, sizeof text, "-");
        }
        jim_ui_note(h ? "twin.b" : "twin.a", text, hx, ky, w / 2, kh);
    }

    /* the edited pattern's steps */
    const uint32_t eh = s->edit_half, ep = s->edit_pattern, len = s->length[eh][ep];
    const twin_half *ev = &s->half[eh];
    const int top = ky + kh + 8, strip_h = y1 - top - JIM_GLYPH_H - 9;
    const int scell = w / (int)JIM_TWIN_STEPS;
    int lo = 127, hi = 0;
    for (uint32_t i = 0; i < len; i++) {
        const twin_step *st = &s->step[eh][ep][i];
        if (!(st->velocity & JIM_TWIN_REST) && st->gate != JIM_TWIN_GATE_TIE) {
            lo = st->note < lo ? st->note : lo;
            hi = st->note > hi ? st->note : hi;
        }
    }
    if (hi < lo) {
        lo = hi = 60;
    }
    const int span = hi - lo < 12 ? 12 : hi - lo;
    lo = hi - lo < 12 ? lo - (12 - (hi - lo)) / 2 : lo;
    int last_y = -1;
    for (uint32_t i = 0; i < JIM_TWIN_STEPS; i++) {
        const int cx = x0 + (int)i * scell;
        jim_fill(c, cx + 1, top + strip_h, cx + scell - 1, top + strip_h + 1, i < len ? JIM_UI_DIM : JIM_UI_LINE);
        if (i >= len) {
            continue;
        }
        const twin_step *st = &s->step[eh][ep][i];
        const int now = ev->playing == (int)ep && ev->played == i;
        if (st->gate == JIM_TWIN_GATE_TIE) { /* the bar before, carried on */
            if (last_y >= 0) {
                jim_fill(c, cx - 1, last_y, cx + scell - 1, last_y + 3, now ? JIM_UI_ACCENT : JIM_UI_DIM);
            }
            continue;
        }
        if (st->velocity & JIM_TWIN_REST) {
            last_y = -1;
            continue;
        }
        const int y = top + strip_h - 4 - (st->note - lo) * (strip_h - 6) / span;
        const int g = 0x50 + (int)(st->velocity & 0x7Fu) * 0xAF / 127;
        const int len_w = st->gate >= JIM_TWIN_GATE_FULL ? scell : (scell - 2) * st->gate / 4 + 1;
        jim_fill(c, cx + 1, y, cx + 1 + len_w - (st->gate >= JIM_TWIN_GATE_FULL ? 1 : 0), y + 3,
                 now ? JIM_UI_ACCENT : JIM_RGB(g, g, g));
        last_y = y;
    }
    /* the cursor: under its step */
    const int ux = x0 + (int)s->cursor * scell;
    jim_fill(c, ux + 1, top + strip_h + 2, ux + scell - 1, top + strip_h + 4, JIM_UI_TEXT);
    jim_decimal(text, (int32_t)s->cursor + 1);
    jim_ui_note("twin.cursor", text, ux, top + strip_h + 2, scell, 2);
    jim_decimal(text, (int32_t)len);
    jim_ui_note("twin.steps", text, x0, top, w, strip_h);

    /* what it is editing, and what plays */
    const int ty = y1 - JIM_GLYPH_H - 1;
    pattern_name(text, sizeof text, eh, ep);
    jim_ui_note("twin.edit", text, x0, ty, w / 2, JIM_GLYPH_H);
    char line[40];
    jim_str_copy(line, sizeof line, "edit ");
    jim_str_append(line, sizeof line, text);
    jim_str_append(line, sizeof line, ", step ");
    jim_decimal(text, (int32_t)s->cursor + 1);
    jim_str_append(line, sizeof line, text);
    jim_text(c, x0, ty, 1, line, JIM_UI_TEXT);
    if (s->rec_keys[0] != NO_NOTE || s->rec_keys[1] != NO_NOTE || s->rec_keys[2] != NO_NOTE ||
        s->rec_keys[3] != NO_NOTE) {
        jim_text(c, x1 - jim_text_width(1, "recording"), ty, 1, "recording", JIM_UI_ACCENT);
        jim_ui_note("twin.state", "recording", x1 - w / 2, ty, w / 2, JIM_GLYPH_H);
    }

    /* the settings, as the blocks show them (recorded for the sessions) */
    static const char *const names[JIM_PARAM_COUNT] = { "twin.step", "twin.swing", "twin.transpose", "twin.latch",
                                                        "twin.length", "twin.velocity", "twin.note", "twin.gate" };
    for (uint32_t p = 0; p < JIM_PARAM_COUNT; p++) {
        show(s, p, text, sizeof text);
        jim_ui_note(names[p], text, x0 + (int)(p % 4u) * w / 4, y1, w / 4, JIM_GLYPH_H);
    }
}

static const jim_key_help key_help[] = {
    { JIM_MKEY_LEFT, "step back", "remove last" },
    { JIM_MKEY_RIGHT, "step on", "rest" },
    { 0, NULL, NULL },
};

const jim_module jim_engine_twin = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_NOTE,
    .id = "org.jimos.twin",
    .name = "twin",
    .state_size = sizeof(twin_state),
    .state_align = _Alignof(twin_state),
    .keys = JIM_MKEY_BIT(JIM_MKEY_LEFT) | JIM_MKEY_BIT(JIM_MKEY_RIGHT),
    .endless = (1u << JIM_TWIN_PARAM_LENGTH) | (1u << JIM_TWIN_PARAM_VELOCITY) | (1u << JIM_TWIN_PARAM_NOTE) |
               (1u << JIM_TWIN_PARAM_GATE),
    .params = {
        { "step", 18724 },     /* 1/16: the 5th of 8 */
        { "swing", 0 },
        { "transpose", 16383 }, /* 0: the 13th of 25 */
        { "latch", 0 },
        { "length", 0 },
        { "velocity", 0 },
        { "note", 0 },
        { "gate", 0 },
    },
    .taps = { [JIM_TWIN_TAP_ALL_OFF] = "all off", [JIM_TWIN_TAP_REST] = "rest" },
    .choices = {
        [JIM_TWIN_PARAM_STEP] = step_names,
        [JIM_TWIN_PARAM_TRANSPOSE] = transpose_names,
        [JIM_TWIN_PARAM_LATCH] = latch_names,
    },
    .help = { "left keys: a's patterns", "right keys: b's patterns", "a key picks what is edited",
              "shift + keys: record steps" },
    .key_help = key_help,
    .state_version = 1,
    .init = init,
    .handle_event = handle_event,
    .animating = animating,
    .visual = visual,
    .show = show,
    .save = save,
    .load = load,
    .notes = notes,
};
