/*
 * Endless: the OP-1's quick step sequencer (the guide 7.3-7.4, p. 16-17; docs/plans/m5-time.md), a note effect.
 *
 * Recording: hold shift and play: each key stores a step (it moves on when the key is released). With a key still
 * held, > makes the note a step longer (a tie); shift + > stores a rest; shift + < deletes the last step. 128 steps.
 * Playing: a key (no shift) starts it, transposed by the key's distance from C4 (keys mode "start": not transposed, for
 * drums); releasing every key stops it unless hold is on. A new key while it plays changes the transposition at the
 * next step. < and > (no shift, no key recording) move it an octave.
 *
 * Time: steps fall on the clock's ticks (jim/dsp/tick.h; 96 a beat), so a step starts on its exact frame whatever
 * the host's block size. A sequence starts on the tick after its key: within 5 ms at 120 BPM. Steps go in pairs, and
 * swing moves the second of each pair later: 50% none, 75% the most. A pattern of 16 decides which grid steps play the
 * next note (a dot) and which are silent; rotate turns it. Each note sounds until the next step that plays starts (a
 * tie keeps it on).
 *
 * The audio path does no division: the settings' arithmetic is done when they change (handle_event).
 */
#include "jim/engines/endless.h"

#include <stddef.h>

#include "jim/dsp/tick.h"
#include "jim/gfx.h"
#include "jim/ui.h"

#define NO_NOTE 0xFFu
#define HELD_MAX 8u
#define PENDING_MAX 6u
#define STEP_CHOICES 8u
#define PATTERNS 9u
#define DIRECTIONS 3u
#define VELOCITY 100u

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
    uint8_t note[JIM_ENDLESS_STEPS]; /* a MIDI note, JIM_ENDLESS_REST or JIM_ENDLESS_TIE */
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
    uint8_t rec_key;    /* the key held while recording (shift), NO_NOTE if none */
    uint8_t audition;   /* the note sounding for it, NO_NOTE if none */
    uint8_t held[HELD_MAX];
    uint8_t held_count;
    uint8_t root;       /* the key transposing it */
    /* playing */
    uint8_t playing;
    uint8_t starting;   /* starts at the next tick */
    uint8_t pos;        /* the next step */
    uint8_t played;     /* the step playing (for the screen) */
    uint8_t sounding;   /* the note it plays now, NO_NOTE if none */
    uint8_t grid;       /* grid steps since the start, 0..15: the pattern's place */
    uint16_t pair_tick; /* ticks into the pair */
    int8_t crank;       /* steps turned by hand, not yet played */
    uint8_t crank_note_ticks; /* a cranked note's ticks left */
    uint32_t rng;
    /* events made outside notes() (keys, stop), given at the next chunk's frame 0 */
    jim_event pending[PENDING_MAX];
    uint8_t pending_count;
    jim_tick_reader reader;
    const jim_clock *clock;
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

static void pend(endless_state *s, uint8_t type, uint8_t note, uint8_t velocity)
{
    if (s->pending_count < PENDING_MAX) {
        jim_event *e = &s->pending[s->pending_count++];
        e->frame = 0;
        e->type = type;
        e->note = note;
        e->velocity = velocity;
        e->param = 0;
        e->value = 0;
    }
}

static void silence(endless_state *s)
{
    if (s->sounding != NO_NOTE) {
        pend(s, JIM_EVENT_NOTE_OFF, s->sounding, 0);
        s->sounding = NO_NOTE;
    }
}

static void stop(endless_state *s)
{
    s->playing = 0;
    s->starting = 0;
    silence(s);
}

static void start(endless_state *s)
{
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
    s->rec_key = s->audition = s->sounding = NO_NOTE;
    s->root = JIM_ENDLESS_ROOT;
    s->rng = 0x2545F491u;
    s->clock = config ? config->clock : NULL;
    timing(s);
}

static void held_remove(endless_state *s, uint8_t note)
{
    for (uint8_t i = 0; i < s->held_count; i++) {
        if (s->held[i] == note) {
            for (uint8_t j = i; j + 1u < s->held_count; j++) {
                s->held[j] = s->held[j + 1u];
            }
            s->held_count--;
            return;
        }
    }
}

static void note_on(endless_state *s, const jim_event *e)
{
    if (e->param & JIM_NOTE_SHIFT) { /* record a step, and let it be heard */
        if (s->count < JIM_ENDLESS_STEPS) {
            s->note[s->count] = e->note;
            s->velocity[s->count] = e->velocity ? e->velocity : VELOCITY;
            s->count++;
        }
        if (s->audition != NO_NOTE) {
            pend(s, JIM_EVENT_NOTE_OFF, s->audition, 0);
        }
        s->rec_key = s->audition = e->note;
        pend(s, JIM_EVENT_NOTE_ON, e->note, e->velocity ? e->velocity : VELOCITY);
        return;
    }
    held_remove(s, e->note);
    if (s->held_count == HELD_MAX) {
        held_remove(s, s->held[0]);
    }
    s->held[s->held_count++] = e->note;
    s->root = e->note;
    if (!s->playing) {
        start(s);
    }
}

static void note_off(endless_state *s, const jim_event *e)
{
    if (e->note == s->rec_key) { /* the recorded key's release: the step is done */
        s->rec_key = NO_NOTE;
        if (s->audition != NO_NOTE) {
            pend(s, JIM_EVENT_NOTE_OFF, s->audition, 0);
            s->audition = NO_NOTE;
        }
        return;
    }
    held_remove(s, e->note);
    if (s->held_count) {
        s->root = s->held[s->held_count - 1u];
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
        if (s->rec_key != NO_NOTE && s->count && s->count < JIM_ENDLESS_STEPS) {
            s->note[s->count] = JIM_ENDLESS_TIE; /* a long note: the held key's step lasts one more */
            s->velocity[s->count++] = 0;
        } else if (shift && s->count < JIM_ENDLESS_STEPS) {
            s->note[s->count] = JIM_ENDLESS_REST;
            s->velocity[s->count++] = 0;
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
        if (s->audition != NO_NOTE) {
            pend(s, JIM_EVENT_NOTE_OFF, s->audition, 0);
        }
        s->audition = s->rec_key = NO_NOTE;
        break;
    default: break;
    }
}

static uint32_t emit(jim_event *out, uint32_t n, uint32_t max, uint32_t frame, uint8_t type, uint8_t note,
                     uint8_t velocity)
{
    if (n < max) {
        out[n].frame = frame;
        out[n].type = type;
        out[n].note = note;
        out[n].velocity = velocity;
        out[n].param = 0;
        out[n].value = 0;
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
    const uint8_t v = s->note[i];
    s->played = i;
    if (v == JIM_ENDLESS_TIE) {
        return n;
    }
    if (s->sounding != NO_NOTE) {
        n = emit(out, n, max, frame, JIM_EVENT_NOTE_OFF, s->sounding, 0);
        s->sounding = NO_NOTE;
    }
    if (v != JIM_ENDLESS_REST) {
        s->sounding = transposed(s, v);
        n = emit(out, n, max, frame, JIM_EVENT_NOTE_ON, s->sounding, s->velocity[i] ? s->velocity[i] : VELOCITY);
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
    if (s->sounding != NO_NOTE) {
        n = emit(out, n, max, frame, JIM_EVENT_NOTE_OFF, s->sounding, 0);
        s->sounding = NO_NOTE;
    }
    return n;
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
            if (s->sounding != NO_NOTE) {
                n = emit(out, n, max, at[t], JIM_EVENT_NOTE_OFF, s->sounding, 0);
                s->sounding = NO_NOTE;
            }
        }
        if (!s->playing) {
            continue;
        }
        if (s->starting) {
            s->starting = 0;
            s->pair_tick = 0;
            n = grid_step(s, out, n, max, at[t]);
            continue;
        }
        if (++s->pair_tick >= s->pair) {
            s->pair_tick = 0;
        }
        if (s->pair_tick == 0 || s->pair_tick == s->swung) {
            n = grid_step(s, out, n, max, at[t]);
        }
    }
    return n;
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *out_left, q31 *out_right,
                    uint32_t frames)
{
    (void)state, (void)in_left, (void)in_right, (void)out_left, (void)out_right, (void)frames; /* no audio */
}

/* Presets (ADR 0009): the steps; the settings are the host's values. Version 1: count, then each step's note and
 * velocity. */
static JIM_COLD uint32_t save(const void *state, void *out, uint32_t max)
{
    const endless_state *s = state;
    uint8_t *o = out;
    const uint32_t bytes = 1u + 2u * s->count;
    if (bytes > max) {
        return 0;
    }
    o[0] = s->count;
    for (uint32_t i = 0; i < s->count; i++) {
        o[1u + 2u * i] = s->note[i];
        o[2u + 2u * i] = s->velocity[i];
    }
    return bytes;
}

static JIM_COLD int load(void *state, const void *in, uint32_t bytes, uint16_t version)
{
    endless_state *s = state;
    const uint8_t *b = in;
    if (version != 1u || bytes < 1u || b[0] > JIM_ENDLESS_STEPS || bytes < 1u + 2u * b[0]) {
        return -1;
    }
    s->count = b[0];
    for (uint32_t i = 0; i < s->count; i++) {
        s->note[i] = b[1u + 2u * i];
        s->velocity[i] = b[2u + 2u * i];
    }
    s->pos = 0;
    return 0;
}

static JIM_COLD int animating(const void *state)
{
    const endless_state *s = state;
    return s->playing || s->sounding != NO_NOTE;
}

static JIM_COLD void note_name(char *out, int max, uint8_t note)
{
    static const char *const names[12] = { "c", "c#", "d", "d#", "e", "f", "f#", "g", "g#", "a", "a#", "b" };
    char octave[4];
    jim_str_copy(out, max, names[note % 12u]);
    jim_decimal(octave, (int32_t)(note / 12u) - 1);
    jim_str_append(out, max, octave);
}

/* The steps as a strip of 32 (the page with the step playing, or the last stored), each a bar at its pitch; a tie
 * joins its cell to the one before; then the settings. */
static JIM_COLD void draw(const void *state, const struct jim_canvas *canvas)
{
    const endless_state *s = state;
    const jim_canvas *c = canvas;
    const jim_rect a = jim_ui_safe();
    const int x0 = a.x0 + JIM_UI_MARGIN, x1 = a.x1 - JIM_UI_MARGIN, w = x1 - x0;
    const int top = a.y0 + JIM_UI_MARGIN, strip_h = 40;
    char text[32];

    /* the page holds the step being played, or else the one the next note is written to (the edit position) */
    const uint32_t focus = s->playing ? s->played : s->count < JIM_ENDLESS_STEPS ? s->count : s->count - 1u;
    const uint32_t first = focus / 32u * 32u, cell = (uint32_t)w / 32u;
    int lo = 127, hi = 0; /* the page's notes span the strip's height (an octave at least) */
    for (uint32_t i = first; i < first + 32u && i < s->count; i++) {
        if (s->note[i] < JIM_ENDLESS_TIE) {
            lo = s->note[i] < lo ? s->note[i] : lo;
            hi = s->note[i] > hi ? s->note[i] : hi;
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
        uint8_t v = s->note[step];
        int joined = 0;
        for (uint32_t back = step; v == JIM_ENDLESS_TIE && back > 0u;) { /* a tie: the pitch of the note it holds */
            v = s->note[--back];
            joined = 1;
        }
        if (v == JIM_ENDLESS_REST || v == JIM_ENDLESS_TIE) {
            continue;
        }
        const int y = top + strip_h - 6 - ((int)v - lo) * (strip_h - 10) / span;
        jim_fill(c, joined ? cx - 1 : cx + 1, y, cx + (int)cell - 1, y + 3, colour);
    }
    if (!s->playing && s->count < JIM_ENDLESS_STEPS) { /* the owner: a blue bar under the step being edited */
        const int ex = x0 + (int)((s->count - first) * cell);
        jim_fill(c, ex, top + strip_h + 1, ex + (int)cell - 1, top + strip_h + 4, jim_ui_encoder_colour(JIM_ENCODER_1));
        jim_decimal(text, s->count + 1);
        jim_ui_note("endless.edit", text, ex, top + strip_h + 1, (int)cell, 3);
    }
    jim_decimal(text, s->count);
    jim_str_append(text, sizeof text, "/128");
    jim_ui_note("endless.steps", text, x0, top, w, strip_h);

    const int y = top + strip_h + 8;
    jim_text(c, x0, y, 2, step_names[s->step], jim_ui_encoder_colour(JIM_ENCODER_1));
    jim_ui_note("endless.step", step_names[s->step], x0, y, 60, 2 * JIM_GLYPH_H);
    jim_decimal(text, s->swing_pct);
    jim_str_append(text, sizeof text, "%");
    jim_text(c, x0 + w / 4, y, 2, text, jim_ui_encoder_colour(JIM_ENCODER_2));
    jim_ui_note("endless.swing", text, x0 + w / 4, y, 60, 2 * JIM_GLYPH_H);
    /* the pattern's 16 dots, turned by rotate */
    for (uint32_t i = 0; i < 16u; i++) {
        const uint32_t bit = (i + 16u - s->rotate) & 15u;
        const int on = (pattern_masks[s->pattern] >> bit) & 1u;
        const int dx = x0 + w / 2 + (int)(i % 8u) * 6, dy = y + (int)(i / 8u) * 6;
        jim_fill(c, dx, dy, dx + 3, dy + 3, on ? jim_ui_encoder_colour(JIM_ENCODER_3) : JIM_UI_LINE);
    }
    jim_ui_note("endless.pattern", pattern_names[s->pattern], x0 + w / 2, y, 48, 12);
    jim_text(c, x0 + 3 * w / 4 + 8, y, 2, s->hold ? "HOLD" : "", jim_ui_encoder_colour(JIM_ENCODER_4));
    jim_ui_note("endless.hold", hold_names[s->hold], x0 + 3 * w / 4 + 8, y, 48, 2 * JIM_GLYPH_H);

    const int y2 = y + 2 * JIM_GLYPH_H + 8;
    jim_str_copy(text, sizeof text, direction_names[s->direction]);
    if (s->keys_start) {
        jim_str_append(text, sizeof text, ", keys start");
    }
    jim_text(c, x0, y2, 1, text, JIM_UI_DIM);
    jim_ui_note("endless.direction", direction_names[s->direction], x0, y2, w / 2, JIM_GLYPH_H);
    if (s->rec_key != NO_NOTE) {
        note_name(text, sizeof text, s->rec_key);
        jim_str_append(text, sizeof text, " recording");
    } else if (s->playing) {
        note_name(text, sizeof text, s->root);
        jim_str_append(text, sizeof text, " playing");
    } else {
        jim_str_copy(text, sizeof text, s->count ? "stopped" : "empty");
    }
    jim_text(c, x0 + w / 2, y2, 1, text, JIM_UI_TEXT);
    jim_ui_note("endless.state", text, x0 + w / 2, y2, w / 2, JIM_GLYPH_H);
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
    .help = { "shift + keys: record steps", "a key plays it, from c4", "> with a key held: longer" },
    .key_help = key_help,
    .state_version = 1,
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .draw = draw,
    .animating = animating,
    .save = save,
    .load = load,
    .notes = notes,
};
