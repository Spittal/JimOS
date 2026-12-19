/*
 * Endless: the OP-1's quick step sequencer (the guide 7.3-7.4, p. 16-17; issue #43), a note effect.
 *
 * Recording: hold shift and play: each key stores a step, and keys pressed together store a chord on one step (up to
 * four notes; the owner, 2026-12-03): the step moves on when every key is let go. With a key still held, > makes the
 * step a step longer (a tie); shift + > stores a rest; shift + < deletes the last step. 128 steps.
 * Playing: a key (no shift) starts it, transposed by the key's distance from C4 (keys mode "start": not transposed, for
 * drums); releasing every key stops it unless hold is on. A new key while it plays changes the transposition at the
 * next step. < and > (no shift, no key recording) move it an octave.
 *
 * Time: steps fall on the clock's ticks (jim/dsp/tick.h; 96 a beat), so a step starts on its exact frame whatever
 * the host's block size. Steps are locked to the clock (the guide 7.4: "related to the bars in tape mode"; the owner,
 * 2026-12-07): a key starts the sequence on the clock's next grid step, not on the key, so it plays in time with the
 * tape, the metronome and the other sequencers. Steps go in pairs, from the bar's start, and swing moves the second of
 * each pair later: 50% none, 75% the most. A pattern of 16 decides which grid steps play the next step (a dot) and
 * which are silent, counted from the bar's start; rotate turns it. A step's notes sound together until the next step that
 * plays starts (a tie keeps them on).
 *
 * The audio path does no division: the settings' arithmetic is done when they change (handle_event).
 */
#include "jim/engines/endless.h"

#include <stddef.h>

#include "jim/dsp/groove.h"
#include "jim/dsp/tick.h"
#include "jim/gfx.h"
#include "jim/ui.h"

#define NO_NOTE 0xFFu
#define HELD_MAX 8u
#define CHORD_MAX 4u   /* notes a step holds: the voices of the OP-1's synths */
#define PENDING_MAX 8u /* a chord's audition, on and off; with a step's 2 x CHORD_MAX, within JIM_NOTES_MAX */
#define STEP_CHOICES 8u
#define PATTERNS 9u
#define DIRECTIONS 3u
#define VELOCITY 100u /* a note that came with none: as the unit's keys send (os.c's KEY_VELOCITY) */

enum { FORWARD, REVERSE, RANDOM };

static const uint8_t step_ticks[STEP_CHOICES] = { 96, 64, 48, 32, 24, 16, 12, 8 };
static const char *const step_names[STEP_CHOICES + 1] = { "1/4", "1/4T", "1/8", "1/8T", "1/16", "1/16T", "1/32",
                                                          "1/32T", 0 };
static const uint16_t pattern_masks[PATTERNS] = { 0xFFFFu, 0x5555u, 0x1111u, 0xBBBBu, 0xDDDDu,
                                                  0x7777u, 0x4949u, 0x2449u, 0x3333u };
static const char *const pattern_names[PATTERNS + 1] = { "none", "x.x.", "x...", "xx.x", "x.xx", "xxx.", "x..x..x.",
                                                         "clave", "xx..", 0 };
static const char *const hold_names[] = { "off", "on", 0 };
static const char *const keys_names[] = { "transpose", "start", 0 };
static const char *const direction_names[DIRECTIONS + 1] = { "forward", "reverse", "random", 0 };

typedef struct endless_state {
    /* the sequence */
    uint8_t note[JIM_ENDLESS_STEPS];  /* a MIDI note (a chord's first), JIM_ENDLESS_REST or JIM_ENDLESS_TIE */
    uint8_t chord[JIM_ENDLESS_STEPS][CHORD_MAX - 1u]; /* a chord's other notes, NO_NOTE where none */
    uint8_t velocity[JIM_ENDLESS_STEPS];
    uint8_t count;
    /* the settings (handle_event works out what the audio path needs) */
    uint8_t step;       /* index into step_ticks */
    uint8_t swing_pct;  /* 50..75 */
    uint8_t pattern;
    uint8_t hold;
    uint8_t keys_start; /* 1: a key only starts it */
    uint8_t direction;
    uint8_t rotate;     /* 0..15 */
    int8_t octave;      /* -2..2 */
    uint16_t pair;      /* ticks in two steps */
    uint16_t swung;     /* the second step's tick in the pair */
    /* the keys */
    uint8_t rec_keys[CHORD_MAX]; /* the keys held while recording (shift), each heard while held; NO_NOTE: none */
    uint8_t rec_ids[CHORD_MAX];  /* E327: each one's id as it came (JIM_NOTE_ID; 0: none), kept on what is heard */
    uint8_t rec_count;  /* how many: the step is done when it comes back to 0 */
    uint8_t rec_step;   /* the step they write to */
    uint8_t held[HELD_MAX];
    uint8_t held_ids[HELD_MAX]; /* issue #89: each held key's id (JIM_NOTE_ID; 0: none) */
    uint8_t held_count;
    uint8_t root;       /* the key transposing it */
    uint8_t root_id;    /* issue #89: its id, given to the notes the sequence plays, so its expression moves them */
    /* playing */
    uint8_t playing;
    uint8_t starting;   /* finds its place on the clock's grid at the next tick, plays at the next grid step */
    uint8_t pos;        /* the next step */
    uint8_t played;     /* the step playing (for the screen) */
    uint8_t sounding[CHORD_MAX]; /* the notes it plays now, NO_NOTE where none */
    uint8_t sounding_ids[CHORD_MAX]; /* issue #89: the id each was played with, to end it with */
    uint8_t grid;       /* grid steps since the bar's start, 0..15: the pattern's place */
    uint16_t pair_tick; /* ticks into the pair */
    int8_t crank;       /* steps turned by hand, not yet played */
    uint8_t crank_note_ticks; /* a cranked note's ticks left */
    uint32_t rng;
    /* events made outside notes() (keys, stop), given at the next chunk's frame 0 */
    jim_event pending[PENDING_MAX];
    uint8_t pending_count;
    jim_tick_reader reader;
    const jim_clock *clock;
    const jim_groove *groove;  /* the song's (the transport service's, ADR 0014); null without a host */
    jim_groove_queue queued;   /* grid steps the groove holds back */
    jim_groove_hit hit;        /* the groove of the step playing: its velocity */
} endless_state;

static uint32_t choice(q15 value, uint32_t n)
{
    /* The host sends floor(i * Q15_MAX / (n - 1)) for the i-th of n: times n - 1 that is i * 2^15 less under 2^15, so
     * rounding by 2^15 gives i back (n < 128), with a multiply and a shift, no division (the audio path calls this). */
    const uint32_t v = value < 0 ? 0u : (uint32_t)value;
    const uint32_t i = (v * (n - 1u) + 16384u) >> 15;
    return i < n ? i : n - 1u;
}

static void timing(endless_state *s)
{
    s->pair = (uint16_t)(2u * step_ticks[s->step]);
    s->swung = (uint16_t)((s->pair * s->swing_pct * 41944u) >> 22); /* / 100, exact below 14,400 * 2 */
}

/* A note to give at the next chunk; `id` the note's (E327: a key passed through keeps its own, so the instrument
 * hears its expression; issue #89: a note the sequence makes has the id of the key playing it). */
static void pend_id(endless_state *s, uint8_t type, uint8_t note, uint8_t velocity, uint8_t id)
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

static void silence(endless_state *s)
{
    for (uint32_t i = 0; i < CHORD_MAX; i++) {
        if (s->sounding[i] != NO_NOTE) {
            pend_id(s, JIM_EVENT_NOTE_OFF, s->sounding[i], 0, s->sounding_ids[i]);
            s->sounding[i] = NO_NOTE;
        }
    }
}

/* A step's notes: `out` gets its first and its chord's (up to CHORD_MAX); a rest or a tie: none. */
static uint32_t step_notes(const endless_state *s, uint32_t i, uint8_t *out)
{
    uint32_t n = 0;
    if (s->note[i] < JIM_ENDLESS_TIE) {
        out[n++] = s->note[i];
        for (uint32_t j = 0; j < CHORD_MAX - 1u; j++) {
            if (s->chord[i][j] < 0x80u) {
                out[n++] = s->chord[i][j];
            }
        }
    }
    return n;
}

static void put_step(endless_state *s, uint8_t note, uint8_t velocity)
{
    s->note[s->count] = note;
    for (uint32_t j = 0; j < CHORD_MAX - 1u; j++) {
        s->chord[s->count][j] = NO_NOTE;
    }
    s->velocity[s->count++] = velocity;
}

static void stop(endless_state *s)
{
    jim_groove_clear(&s->queued);
    s->playing = 0;
    s->starting = 0;
    silence(s);
}

static void start(endless_state *s)
{
    jim_groove_clear(&s->queued);
    s->playing = 1;
    s->starting = 1;
    s->pos = s->direction == REVERSE && s->count ? (uint8_t)(s->count - 1u) : 0u;
    s->grid = 0;
    s->pair_tick = 0;
}

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    endless_state *s = state;
    s->step = 4; /* 1/16: a tape bar is 16 steps (the guide, 7.4) */
    s->swing_pct = 50;
    for (uint32_t i = 0; i < CHORD_MAX; i++) {
        s->rec_keys[i] = s->sounding[i] = NO_NOTE;
    }
    s->root = JIM_ENDLESS_ROOT;
    s->rng = 0x2545F491u;
    s->clock = config && config->transport ? &config->transport->state->clock : NULL;
    s->groove = config && config->transport ? &config->transport->state->groove : NULL;
    s->hit.scale = JIM_GROOVE_UNITY;
    timing(s);
}

static void held_remove(endless_state *s, uint8_t note)
{
    for (uint8_t i = 0; i < s->held_count; i++) {
        if (s->held[i] == note) {
            for (uint8_t j = i; j + 1u < s->held_count; j++) {
                s->held[j] = s->held[j + 1u];
                s->held_ids[j] = s->held_ids[j + 1u];
            }
            s->held_count--;
            return;
        }
    }
}

static void note_on(endless_state *s, const jim_event *e)
{
    if (e->param & JIM_NOTE_SHIFT) { /* record: a step, or a note of the chord on it while keys are held */
        const uint8_t velocity = e->velocity ? e->velocity : VELOCITY;
        uint32_t free = CHORD_MAX;
        for (uint32_t i = 0; i < CHORD_MAX; i++) {
            if (s->rec_keys[i] == e->note) {
                return; /* held already */
            }
            free = s->rec_keys[i] == NO_NOTE && free == CHORD_MAX ? i : free;
        }
        if (free == CHORD_MAX) {
            return; /* a chord holds four: the fifth key is neither stored nor heard */
        }
        if (s->rec_count && s->rec_step < s->count && s->note[s->rec_step] < JIM_ENDLESS_TIE) {
            for (uint32_t j = 0; j < CHORD_MAX - 1u && s->note[s->rec_step] != e->note; j++) { /* the same step */
                if (s->chord[s->rec_step][j] == e->note) {
                    break; /* let go and pressed again while the others are held: there already */
                }
                if (s->chord[s->rec_step][j] == NO_NOTE) {
                    s->chord[s->rec_step][j] = e->note;
                    break;
                }
            }
        } else if (s->count < JIM_ENDLESS_STEPS) {
            s->rec_step = s->count;
            put_step(s, e->note, velocity);
        } else {
            s->rec_step = JIM_ENDLESS_STEPS; /* full: heard, not stored */
        }
        s->rec_keys[free] = e->note;
        s->rec_ids[free] = JIM_NOTE_ID(e);
        s->rec_count++;
        pend_id(s, JIM_EVENT_NOTE_ON, e->note, velocity, s->rec_ids[free]);
        return;
    }
    held_remove(s, e->note);
    if (s->held_count == HELD_MAX) {
        held_remove(s, s->held[0]);
    }
    s->held_ids[s->held_count] = JIM_NOTE_ID(e);
    s->held[s->held_count++] = e->note;
    s->root = e->note;
    s->root_id = JIM_NOTE_ID(e);
    if (!s->playing) {
        start(s);
    }
}

static void note_off(endless_state *s, const jim_event *e)
{
    for (uint32_t i = 0; i < CHORD_MAX; i++) {
        if (s->rec_keys[i] == e->note) { /* a recorded key let go: the step is done when they all are */
            s->rec_keys[i] = NO_NOTE;
            s->rec_count--;
            pend_id(s, JIM_EVENT_NOTE_OFF, e->note, 0, s->rec_ids[i]);
            return;
        }
    }
    held_remove(s, e->note);
    if (s->held_count) {
        s->root = s->held[s->held_count - 1u];
        s->root_id = s->held_ids[s->held_count - 1u];
    } else if (!s->hold) {
        stop(s);
    }
}

static void key(endless_state *s, const jim_event *e)
{
    if (!e->velocity) {
        return; /* key-ups do nothing */
    }
    const int shift = e->note != 0;
    if (e->param == JIM_MKEY_RIGHT) {
        if (s->rec_count && s->count && s->count < JIM_ENDLESS_STEPS) {
            put_step(s, JIM_ENDLESS_TIE, 0); /* a long note: the held keys' step lasts one more */
        } else if (shift && s->count < JIM_ENDLESS_STEPS) {
            put_step(s, JIM_ENDLESS_REST, 0);
        } else if (!shift && s->octave < 2) {
            s->octave++;
        }
    } else if (e->param == JIM_MKEY_LEFT) {
        if (shift && s->count) {
            s->count--;
            if (s->pos >= s->count) {
                s->pos = 0;
            }
        } else if (!shift && s->octave > -2) {
            s->octave--;
        }
    }
}

static void set_param(endless_state *s, uint8_t p, q15 v)
{
    switch (p) {
    case JIM_ENDLESS_PARAM_STEP: s->step = (uint8_t)choice(v, STEP_CHOICES); break;
    case JIM_ENDLESS_PARAM_SWING: s->swing_pct = (uint8_t)(50u + choice(v, 26u)); break;
    case JIM_ENDLESS_PARAM_PATTERN: s->pattern = (uint8_t)choice(v, PATTERNS); break;
    case JIM_ENDLESS_PARAM_HOLD:
        s->hold = (uint8_t)choice(v, 2u);
        if (!s->hold && !s->held_count && s->playing) {
            stop(s);
        }
        break;
    case JIM_ENDLESS_PARAM_KEYS: s->keys_start = (uint8_t)choice(v, 2u); break;
    case JIM_ENDLESS_PARAM_DIRECTION: s->direction = (uint8_t)choice(v, DIRECTIONS); break;
    default: break;
    }
    timing(s);
    if (s->pair_tick >= s->pair) {
        s->pair_tick = 0;
    }
    s->starting |= s->playing; /* a new step or swing: its place on the clock's grid again at the next tick */
}

static void handle_event(void *state, const jim_event *e)
{
    endless_state *s = state;
    switch (e->type) {
    case JIM_EVENT_NOTE_ON: note_on(s, e); break;
    case JIM_EVENT_NOTE_OFF: note_off(s, e); break;
    case JIM_EVENT_KEY: key(s, e); break;
    case JIM_EVENT_PARAM: set_param(s, e->param, e->value); break;
    case JIM_EVENT_TURN:
        if (e->param == JIM_ENDLESS_PARAM_CRANK) {
            const int c = s->crank + e->value;
            s->crank = (int8_t)(c > 16 ? 16 : c < -16 ? -16 : c);
        } else if (e->param == JIM_ENDLESS_PARAM_ROTATE) {
            s->rotate = (uint8_t)((s->rotate + (uint32_t)(e->value & 15)) & 15u);
        }
        break;
    case JIM_EVENT_STOP:
        s->held_count = 0;
        s->crank = 0;
        s->crank_note_ticks = 0;
        stop(s);
        for (uint32_t i = 0; i < CHORD_MAX; i++) {
            if (s->rec_keys[i] != NO_NOTE) {
                pend_id(s, JIM_EVENT_NOTE_OFF, s->rec_keys[i], 0, s->rec_ids[i]);
                s->rec_keys[i] = NO_NOTE;
            }
        }
        s->rec_count = 0;
        break;
    default: break;
    }
}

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

static uint8_t transposed(const endless_state *s, uint8_t note)
{
    int n = note + 12 * s->octave;
    if (!s->keys_start) {
        n += (int)s->root - (int)JIM_ENDLESS_ROOT;
    }
    return (uint8_t)(n < 0 ? 0 : n > 127 ? 127 : n);
}

/* Every note sounding ends at `frame`. */
static uint32_t release_all(endless_state *s, jim_event *out, uint32_t n, uint32_t max, uint32_t frame)
{
    for (uint32_t j = 0; j < CHORD_MAX; j++) {
        if (s->sounding[j] != NO_NOTE) {
            n = emit(out, n, max, frame, JIM_EVENT_NOTE_OFF, s->sounding[j], 0, s->sounding_ids[j]);
            s->sounding[j] = NO_NOTE;
        }
    }
    return n;
}

/* The next step's index, moving `pos` on; `back` (the crank turned back): the step before the one played last. */
static uint8_t next_index(endless_state *s, int back)
{
    if (back) {
        const uint8_t i = s->played && s->played <= s->count ? (uint8_t)(s->played - 1u) : (uint8_t)(s->count - 1u);
        s->pos = i + 1u < s->count ? (uint8_t)(i + 1u) : 0u;
        return i;
    }
    const uint8_t i = s->pos < s->count ? s->pos : 0u;
    if (s->direction == RANDOM) {
        s->rng = s->rng * 1664525u + 1013904223u;
        s->pos = (uint8_t)(((s->rng >> 16) * s->count) >> 16);
    } else if (s->direction == REVERSE) {
        s->pos = i ? (uint8_t)(i - 1u) : (uint8_t)(s->count - 1u);
    } else {
        s->pos = i + 1u < s->count ? (uint8_t)(i + 1u) : 0u;
    }
    return i;
}

/* A step that plays: the note before it ends, its own begins (a tie: the note goes on; a rest: silence). */
static uint32_t play_step(endless_state *s, jim_event *out, uint32_t n, uint32_t max, uint32_t frame, int back)
{
    if (!s->count) {
        return n;
    }
    const uint8_t i = next_index(s, back);
    s->played = i;
    if (s->note[i] == JIM_ENDLESS_TIE) {
        return n;
    }
    n = release_all(s, out, n, max, frame);
    uint8_t notes[CHORD_MAX];
    const uint32_t k = step_notes(s, i, notes);
    for (uint32_t j = 0; j < k; j++) {
        s->sounding[j] = transposed(s, notes[j]);
        s->sounding_ids[j] = s->root_id; /* issue #89: the key playing it, its expression with it */
        n = emit(out, n, max, frame, JIM_EVENT_NOTE_ON, s->sounding[j],
                 jim_groove_velocity(s->velocity[i] ? s->velocity[i] : VELOCITY, s->hit), s->sounding_ids[j]);
    }
    return n;
}

/* A grid step: the pattern says whether the next note plays or the grid step is silent. */
static uint32_t grid_step(endless_state *s, jim_event *out, uint32_t n, uint32_t max, uint32_t frame)
{
    const uint32_t bit = (uint32_t)(s->grid + 16u - s->rotate) & 15u;
    s->grid = (uint8_t)((s->grid + 1u) & 15u);
    if ((pattern_masks[s->pattern] >> bit) & 1u) {
        return play_step(s, out, n, max, frame, 0);
    }
    return release_all(s, out, n, max, frame);
}

static uint32_t notes(void *state, uint32_t frames, jim_event *out, uint32_t max)
{
    endless_state *s = state;
    uint32_t n = 0;
    for (uint8_t i = 0; i < s->pending_count; i++) {
        if (n < max) {
            out[n++] = s->pending[i];
        }
    }
    s->pending_count = 0;
    if (s->crank) { /* by hand: one step a chunk, sounding a step's length unless the keys play it */
        const int back = s->crank < 0;
        s->crank = (int8_t)(back ? s->crank + 1 : s->crank - 1);
        s->hit = (jim_groove_hit){ 0, JIM_GROOVE_UNITY, 0 }; /* by hand: as played */
        n = play_step(s, out, n, max, 0, back);
        s->crank_note_ticks = step_ticks[s->step];
    }
    uint32_t ticks[4], at[4];
    const jim_clock *c = s->clock;
    const uint32_t k = c ? jim_tick_read(&s->reader, c->tick, c->tick_fraction, c->frames_per_tick_q16, frames, ticks,
                                         at, 4)
                         : jim_tick_read_own(&s->reader, frames, ticks, at, 4);
    for (uint32_t t = 0; t < k; t++) {
        if (s->crank_note_ticks && !s->playing && !--s->crank_note_ticks) {
            n = release_all(s, out, n, max, at[t]);
        }
        if (!s->playing) {
            continue;
        }
        int due;
        if (s->starting) { /* the first tick since the key: the clock's grid says when the first step plays */
            s->starting = 0;
            uint32_t pt;
            s->grid = (uint8_t)(jim_tick_grid_place(ticks[t], s->pair, s->swung, &pt) & 15u);
            s->pair_tick = (uint16_t)pt;
            due = s->pair_tick == 0 || s->pair_tick == s->swung;
        } else {
            if (++s->pair_tick >= s->pair) {
                s->pair_tick = 0;
            }
            due = s->pair_tick == 0 || s->pair_tick == s->swung;
        }
        /* a grid step due now plays when the song's groove says (ADR 0014): at once with none */
        if (due && !jim_groove_push(&s->queued, s->groove, ticks[t], c ? c->beats_per_bar : 4u, &s->hit)) {
            n = grid_step(s, out, n, max, at[t]);
        }
        while (jim_groove_take(&s->queued, ticks[t], &s->hit)) {
            n = grid_step(s, out, n, max, at[t]);
        }
    }
    return n;
}

/* Presets (ADR 0009): the steps; the settings are the host's values. The count, then each step's notes and its
 * velocity; a chord's notes but the last have their top bit set (0x80 | note), so a step of one note is two bytes. */
static JIM_COLD uint32_t save(const void *state, void *out, uint32_t max)
{
    const endless_state *s = state;
    uint8_t *o = out;
    uint32_t bytes = 1u;
    if (max < 1u) {
        return 0;
    }
    for (uint32_t i = 0; i < s->count; i++) {
        uint8_t notes[CHORD_MAX];
        const uint32_t k = step_notes(s, i, notes);
        if (bytes + (k ? k : 1u) + 1u > max) {
            return 0;
        }
        if (k == 0u) {
            o[bytes++] = s->note[i];
        }
        for (uint32_t j = 0; j < k; j++) {
            o[bytes++] = (uint8_t)(j + 1u < k ? 0x80u | notes[j] : notes[j]);
        }
        o[bytes++] = s->velocity[i];
    }
    o[0] = s->count;
    return bytes;
}

static JIM_COLD int load(void *state, const void *in, uint32_t bytes, uint16_t version)
{
    endless_state *s = state;
    const uint8_t *b = in;
    if (version != 1u || bytes < 1u || b[0] > JIM_ENDLESS_STEPS) {
        return -1;
    }
    uint32_t at = 1u;
    for (uint32_t i = 0; i < b[0]; i++) { /* check it all before anything changes */
        uint32_t k = 0;
        while (at < bytes && (b[at] & 0x80u) && b[at] < JIM_ENDLESS_TIE) {
            at++, k++;
        }
        if (k >= CHORD_MAX || at + 2u > bytes) {
            return -1;
        }
        at += 2u;
    }
    s->count = 0;
    at = 1u;
    for (uint32_t i = 0; i < b[0]; i++) {
        uint32_t k = 0;
        uint8_t chord[CHORD_MAX - 1u];
        while ((b[at] & 0x80u) && b[at] < JIM_ENDLESS_TIE) {
            chord[k++] = b[at++] & 0x7Fu;
        }
        const uint8_t last = b[at++], velocity = b[at++];
        if (k) { /* the first note is the step's; the others its chord */
            put_step(s, chord[0], velocity);
            for (uint32_t j = 1; j < k; j++) {
                s->chord[i][j - 1u] = chord[j];
            }
            s->chord[i][k - 1u] = last;
        } else {
            put_step(s, last, velocity);
        }
    }
    s->pos = 0;
    return 0;
}

static JIM_COLD int animating(const void *state)
{
    const endless_state *s = state;
    return s->playing || s->sounding[0] != NO_NOTE;
}

static JIM_COLD void note_name(char *out, int max, uint8_t note)
{
    static const char *const names[12] = { "c", "c#", "d", "d#", "e", "f", "f#", "g", "g#", "a", "a#", "b" };
    char octave[4];
    jim_str_copy(out, max, names[note % 12u]);
    jim_decimal(octave, (int32_t)(note / 12u) - 1);
    jim_str_append(out, max, octave);
}

/* A choice's gauge: where the i-th of n stands, 0-1000. */
static JIM_COLD int place_of(uint32_t i, uint32_t n)
{
    return n > 1u ? (int)(i * 1000u / (n - 1u)) : 0;
}

/* A block's words and gauge (the core's standard page: issue #30, "Blocks"), from the state: "1/16",
 * "65%", "x...", "on"; shift's "5 of 13" (the step played, which the crank moves), "transpose", "3" (the pattern's
 * turn), "forward". */
static JIM_COLD int show(const void *state, uint32_t param, char *text, uint32_t max)
{
    const endless_state *s = state;
    char n[8];
    switch (param) {
    case JIM_ENDLESS_PARAM_STEP:
        jim_str_copy(text, (int)max, step_names[s->step]);
        return place_of(s->step, STEP_CHOICES);
    case JIM_ENDLESS_PARAM_SWING:
        jim_decimal(text, s->swing_pct);
        jim_str_append(text, (int)max, "%");
        return ((int)s->swing_pct - 50) * 1000 / 25;
    case JIM_ENDLESS_PARAM_PATTERN:
        jim_str_copy(text, (int)max, pattern_names[s->pattern]);
        return place_of(s->pattern, PATTERNS);
    case JIM_ENDLESS_PARAM_HOLD:
        jim_str_copy(text, (int)max, hold_names[s->hold]);
        return place_of(s->hold, 2u);
    case JIM_ENDLESS_PARAM_CRANK:
        if (!s->count) {
            jim_str_copy(text, (int)max, "empty");
            return -1;
        }
        jim_decimal(text, (int32_t)s->played + 1);
        jim_str_append(text, (int)max, " of "); /* not "1/4": a step's length reads so */
        jim_decimal(n, s->count);
        jim_str_append(text, (int)max, n);
        return place_of(s->played, s->count);
    case JIM_ENDLESS_PARAM_KEYS:
        jim_str_copy(text, (int)max, keys_names[s->keys_start]);
        return place_of(s->keys_start, 2u);
    case JIM_ENDLESS_PARAM_ROTATE:
        jim_decimal(text, s->rotate);
        return place_of(s->rotate, 16u);
    case JIM_ENDLESS_PARAM_DIRECTION:
        jim_str_copy(text, (int)max, direction_names[s->direction]);
        return place_of(s->direction, DIRECTIONS);
    default:
        return -2;
    }
}

/* The page's picture, over the blocks: the steps as a strip of 32 (the page with the step playing, or the last
 * stored), each a bar at its pitch (a chord: a bar for each note); a tie joins its cell to the one before; under it
 * what it is doing and the pattern's 16 dots, turned by rotate. Records "endless.edit", "endless.steps",
 * "endless.state" and each setting ("endless.swing": "65%"). */
static JIM_COLD void visual(const void *state, const struct jim_canvas *canvas, int x0, int y0, int x1, int y1)
{
    const endless_state *s = state;
    const jim_canvas *c = canvas;
    const int w = x1 - x0;
    const int top = y0 + 2, strip_h = y1 - y0 - 18;
    char text[32];

    /* the page holds the step being played, or else the one the next note is written to (the edit position) */
    const uint32_t focus = s->playing                                ? s->played
                           : s->rec_count && s->rec_step < s->count ? s->rec_step
                           : s->count < JIM_ENDLESS_STEPS           ? s->count
                                                                    : s->count - 1u;
    const uint32_t first = focus / 32u * 32u, cell = (uint32_t)w / 32u;
    int lo = 127, hi = 0; /* the page's notes span the strip's height (an octave at least) */
    uint8_t notes[CHORD_MAX];
    for (uint32_t i = first; i < first + 32u && i < s->count; i++) {
        const uint32_t k = step_notes(s, i, notes);
        for (uint32_t j = 0; j < k; j++) {
            lo = notes[j] < lo ? notes[j] : lo;
            hi = notes[j] > hi ? notes[j] : hi;
        }
    }
    const int span = hi - lo < 12 ? 12 : hi - lo;
    for (uint32_t i = 0; i < 32u; i++) {
        const uint32_t step = first + i;
        const int cx = x0 + (int)(i * cell);
        jim_fill(c, cx, top + strip_h - 1, cx + (int)cell - 1, top + strip_h, JIM_UI_LINE);
        if (step >= s->count) {
            continue;
        }
        const jim_rgb565 colour = s->playing && step == s->played ? JIM_UI_ACCENT : JIM_UI_TEXT;
        uint32_t held = step;
        int joined = 0;
        while (s->note[held] == JIM_ENDLESS_TIE && held > 0u) { /* a tie: the pitches of the step it holds */
            held--;
            joined = 1;
        }
        const uint32_t k = step_notes(s, held, notes);
        for (uint32_t j = 0; j < k; j++) {
            const int y = top + strip_h - 6 - ((int)notes[j] - lo) * (strip_h - 10) / span;
            jim_fill(c, joined ? cx - 1 : cx + 1, y, cx + (int)cell - 1, y + 3, colour);
        }
    }
    /* the owner: a blue bar under the step being edited; while keys are held, the step they write to (it moves on when
     * they are all let go) */
    const uint32_t edit = s->rec_count && s->rec_step < s->count ? s->rec_step : s->count;
    if (!s->playing && edit < JIM_ENDLESS_STEPS && edit >= first && edit < first + 32u) {
        const int ex = x0 + (int)((edit - first) * cell);
        jim_fill(c, ex, top + strip_h + 1, ex + (int)cell - 1, top + strip_h + 4, jim_ui_encoder_colour(JIM_ENCODER_1));
        jim_decimal(text, (int32_t)edit + 1);
        jim_ui_note("endless.edit", text, ex, top + strip_h + 1, (int)cell, 3);
    }
    jim_decimal(text, s->count);
    jim_str_append(text, sizeof text, "/128");
    jim_ui_note("endless.steps", text, x0, top, w, strip_h);

    /* the settings, as the blocks show them (recorded for the sessions) */
    static const char *const names[JIM_PARAM_COUNT] = { "endless.step", "endless.swing", "endless.pattern",
                                                        "endless.hold", 0, 0, 0, "endless.direction" };
    for (uint32_t p = 0; p < JIM_PARAM_COUNT; p++) {
        if (names[p]) {
            show(s, p, text, sizeof text);
            jim_ui_note(names[p], text, x0 + (int)(p % 4u) * w / 4, y1, w / 4, JIM_GLYPH_H);
        }
    }

    /* the pattern's 16 dots at the right, turned by rotate */
    const int y2 = y1 - JIM_GLYPH_H - 1;
    for (uint32_t i = 0; i < 16u; i++) {
        const uint32_t bit = (i + 16u - s->rotate) & 15u;
        const int on = (pattern_masks[s->pattern] >> bit) & 1u;
        const int dx = x1 - 96 + (int)i * 6;
        jim_fill(c, dx, y2 + 2, dx + 4, y2 + 6, on ? jim_ui_encoder_colour(JIM_ENCODER_3) : JIM_UI_LINE);
    }
    if (s->rec_count) { /* the keys held, as they are stored: a chord's notes */
        text[0] = 0;
        for (uint32_t i = 0; i < CHORD_MAX; i++) {
            if (s->rec_keys[i] != NO_NOTE) {
                char name[8];
                note_name(name, sizeof name, s->rec_keys[i]);
                jim_str_append(text, sizeof text, name);
                jim_str_append(text, sizeof text, " ");
            }
        }
        jim_str_append(text, sizeof text, "recording");
    } else if (s->playing) {
        note_name(text, sizeof text, s->root);
        jim_str_append(text, sizeof text, " playing");
    } else {
        jim_str_copy(text, sizeof text, s->count ? "stopped" : "empty");
    }
    jim_text(c, x0, y2, 1, text, JIM_UI_TEXT);
    jim_ui_note("endless.state", text, x0, y2, w / 2, JIM_GLYPH_H);
}

static const jim_key_help key_help[] = {
    { JIM_MKEY_LEFT, "octave down", "delete last" },
    { JIM_MKEY_RIGHT, "octave up", "rest" },
    { 0, NULL, NULL },
};

const jim_module jim_engine_endless = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_NOTE,
    .id = "org.jimos.endless",
    .name = "endless",
    .state_size = sizeof(endless_state),
    .state_align = _Alignof(endless_state),
    .keys = JIM_MKEY_BIT(JIM_MKEY_LEFT) | JIM_MKEY_BIT(JIM_MKEY_RIGHT),
    .endless = (1u << JIM_ENDLESS_PARAM_CRANK) | (1u << JIM_ENDLESS_PARAM_ROTATE),
    .params = {
        { "step", 18724 }, /* 1/16: the 5th of 8 */
        { "swing", 0 },
        { "pattern", 0 },
        { "hold", 0 },
        { "crank", 0 },
        { "keys", 0 },
        { "rotate", 0 },
        { "direction", 0 },
    },
    .choices = {
        [JIM_ENDLESS_PARAM_STEP] = step_names,
        [JIM_ENDLESS_PARAM_PATTERN] = pattern_names,
        [JIM_ENDLESS_PARAM_HOLD] = hold_names,
        [JIM_ENDLESS_PARAM_KEYS] = keys_names,
        [JIM_ENDLESS_PARAM_DIRECTION] = direction_names,
    },
    .help = { "shift + keys: record steps", "keys together: a chord on a step", "a key plays it, from c4",
              "> with keys held: longer" },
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
