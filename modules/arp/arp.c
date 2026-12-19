/*
 * The arpeggiator (the OP-1 guide 7.13-7.14, p. 21-22; issue #43), a note effect.
 *
 * Hold a chord: its notes play one at a time, a step each, on the clock's ticks (jim/dsp/tick.h). The sequence is
 * rebuilt whenever the notes held or the settings change:
 *   none   the notes held, low to high
 *   once   those, then the type's notes added once, to the last note pressed
 *   each   each note followed by its added notes
 *   all    the whole chord, then the whole chord moved by each added interval
 *   trig   the notes in the order pressed, starting again every 4 steps, so the first one pressed stays on the
 *          beat (at 1/16; "good for drums": no notes added)
 * Types (from the base note): octave up; octave up and down; +7, +9, -5; +2, +4, +5, +7, +9 (the guide's list is cut
 * there).
 *
 * A trigger pattern of 16 steps: on an x a note plays; on a dash the step is silent and, as the dash setting says, the
 * arpeggio either waits (skip: no note is lost) or moves on (pause: that note is left out). Each note lasts its
 * length in ticks (1-64), or until the next note if that comes first. Steps go in pairs and swing moves the second
 * of each pair later. Steps are locked to the clock (the owner, 2026-12-07): the first key starts it on the clock's next
 * grid step, the pairs and the pattern counted from the bar's start, so trig's first note falls on the beat.
 *
 * Hold latches the chord: released keys keep playing; the next key pressed with none down starts a new chord.
 */
#include "jim/engines/arp.h"

#include <stddef.h>

#include "jim/dsp/groove.h"
#include "jim/dsp/tick.h"
#include "jim/gfx.h"
#include "jim/ui.h"

#define NO_NOTE 0xFFu
#define SEQ_MAX 64u
#define PENDING_MAX 4u
#define STEP_CHOICES 8u
#define MODES 5u
#define PATTERNS 9u
#define TYPES 4u
#define VELOCITY 100u /* a note that came with none: as the unit's keys send (os.c's KEY_VELOCITY) */

enum { MODE_NONE, MODE_ONCE, MODE_EACH, MODE_ALL, MODE_TRIG };

static const uint8_t step_ticks[STEP_CHOICES] = { 96, 64, 48, 32, 24, 16, 12, 8 };
static const char *const step_names[STEP_CHOICES + 1] = { "1/4", "1/4T", "1/8", "1/8T", "1/16", "1/16T", "1/32",
                                                          "1/32T", 0 };
static const char *const mode_names[MODES + 1] = { "none", "once", "each", "all", "trig", 0 };
static const uint16_t pattern_masks[PATTERNS] = { 0xFFFFu, 0x5555u, 0xBBBBu, 0x9999u, 0x7777u,
                                                  0xDDDDu, 0x1111u, 0x4949u, 0x3333u };
static const char *const pattern_names[PATTERNS + 1] = { "none", "x-x-", "xx-x", "x--x", "xxx-", "x-xx", "x---",
                                                         "x--x--x-", "xx--", 0 };
static const char *const hold_names[] = { "off", "on", 0 };
static const char *const type_names[TYPES + 1] = { "octave", "octave +/-", "+7 +9 -5", "2 4 5 7 9", 0 };
static const char *const dash_names[] = { "skip", "pause", 0 };
static const int8_t type_adds[TYPES][5] = { { 12 }, { 12, -12 }, { 7, 9, -5 }, { 2, 4, 5, 7, 9 } };
static const uint8_t type_counts[TYPES] = { 1, 2, 3, 5 };

typedef struct arp_state {
    uint8_t held[JIM_ARP_HELD]; /* in the order pressed */
    uint8_t down[JIM_ARP_HELD]; /* 1: its key is still down (0: kept by hold) */
    uint8_t held_ids[JIM_ARP_HELD]; /* issue #89: each key's note id (JIM_NOTE_ID; 0: none) */
    uint8_t held_count;
    uint8_t velocity;
    uint8_t seq[SEQ_MAX];
    uint8_t seq_ids[SEQ_MAX]; /* issue #89: the id of the key each note comes from, so it plays with its expression */
    uint8_t seq_len;
    /* settings */
    uint8_t step, mode, pattern, hold, length, type, dash, swing_pct;
    uint16_t pair, swung;
    /* playing */
    uint8_t playing, starting;
    uint8_t pos;      /* the next note in seq */
    uint8_t grid;     /* steps since the bar's start, 0..15 */
    uint16_t pair_tick;
    uint8_t sounding; /* NO_NOTE if none */
    uint8_t sounding_id;
    uint8_t ticks_on;
    jim_event pending[PENDING_MAX];
    uint8_t pending_count;
    jim_tick_reader reader;
    const jim_clock *clock;
    const jim_groove *groove; /* the song's (the transport service's, ADR 0014); null without a host */
    jim_groove_queue queued;  /* steps the groove holds back */
    jim_groove_hit hit;       /* the groove of the step playing: its velocity */
} arp_state;

static uint32_t choice(q15 value, uint32_t n)
{
    /* The host sends floor(i * Q15_MAX / (n - 1)) for the i-th of n: times n - 1 that is i * 2^15 less under 2^15, so
     * rounding by 2^15 gives i back (n < 128), with a multiply and a shift, no division (the audio path calls this). */
    const uint32_t v = value < 0 ? 0u : (uint32_t)value;
    const uint32_t i = (v * (n - 1u) + 16384u) >> 15;
    return i < n ? i : n - 1u;
}

static void add(arp_state *s, int note, uint8_t id)
{
    if (s->seq_len < SEQ_MAX && note >= 0 && note <= 127) {
        s->seq_ids[s->seq_len] = id;
        s->seq[s->seq_len++] = (uint8_t)note;
    }
}

/* The sequence from the notes held and the mode and type (top of the file). */
static void rebuild(arp_state *s)
{
    uint8_t sorted[JIM_ARP_HELD], ids[JIM_ARP_HELD];
    const uint8_t n = s->held_count;
    for (uint8_t i = 0; i < n; i++) { /* insertion sort, low to high, each key's id with it */
        uint8_t j = i;
        while (j > 0 && sorted[j - 1u] > s->held[i]) {
            sorted[j] = sorted[j - 1u];
            ids[j] = ids[j - 1u];
            j--;
        }
        sorted[j] = s->held[i];
        ids[j] = s->held_ids[i];
    }
    const int8_t *adds = type_adds[s->type];
    const uint8_t count = type_counts[s->type];
    s->seq_len = 0;
    switch (s->mode) {
    case MODE_TRIG:
        for (uint8_t i = 0; i < n; i++) {
            add(s, s->held[i], s->held_ids[i]);
        }
        break;
    case MODE_EACH:
        for (uint8_t i = 0; i < n; i++) {
            add(s, sorted[i], ids[i]);
            for (uint8_t a = 0; a < count; a++) {
                add(s, sorted[i] + adds[a], ids[i]);
            }
        }
        break;
    case MODE_ALL:
        for (uint8_t i = 0; i < n; i++) {
            add(s, sorted[i], ids[i]);
        }
        for (uint8_t a = 0; a < count; a++) {
            for (uint8_t i = 0; i < n; i++) {
                add(s, sorted[i] + adds[a], ids[i]);
            }
        }
        break;
    default: /* none, once */
        for (uint8_t i = 0; i < n; i++) {
            add(s, sorted[i], ids[i]);
        }
        if (s->mode == MODE_ONCE && n) {
            for (uint8_t a = 0; a < count; a++) {
                add(s, s->held[n - 1u] + adds[a], s->held_ids[n - 1u]);
            }
        }
        break;
    }
    if (s->pos >= s->seq_len) {
        s->pos = 0;
    }
}

static void timing(arp_state *s)
{
    s->pair = (uint16_t)(2u * step_ticks[s->step]);
    s->swung = (uint16_t)((s->pair * s->swing_pct * 41944u) >> 22); /* / 100, exact below 14,400 * 2 */
    if (s->pair_tick >= s->pair) {
        s->pair_tick = 0;
    }
}

static void pend_off(arp_state *s)
{
    if (s->sounding != NO_NOTE && s->pending_count < PENDING_MAX) {
        jim_event *e = &s->pending[s->pending_count++];
        e->frame = 0;
        e->type = JIM_EVENT_NOTE_OFF;
        e->note = s->sounding;
        e->velocity = 0;
        e->param = 0;
        e->value = s->sounding_id;
    }
    s->sounding = NO_NOTE;
}

static void stop(arp_state *s)
{
    jim_groove_clear(&s->queued);
    s->playing = 0;
    s->starting = 0;
    pend_off(s);
}

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    arp_state *s = state;
    s->step = 4; /* 1/16 (the guide, p. 22) */
    s->length = 12;
    s->swing_pct = 50;
    s->velocity = VELOCITY;
    s->sounding = NO_NOTE;
    s->clock = config && config->transport ? &config->transport->state->clock : NULL;
    s->groove = config && config->transport ? &config->transport->state->groove : NULL;
    s->hit.scale = JIM_GROOVE_UNITY;
    timing(s);
}

static void remove_at(arp_state *s, uint8_t i)
{
    for (uint8_t j = i; j + 1u < s->held_count; j++) {
        s->held[j] = s->held[j + 1u];
        s->down[j] = s->down[j + 1u];
        s->held_ids[j] = s->held_ids[j + 1u];
    }
    s->held_count--;
}

static uint8_t keys_down(const arp_state *s)
{
    uint8_t n = 0;
    for (uint8_t i = 0; i < s->held_count; i++) {
        n += s->down[i];
    }
    return n;
}

static void note_on(arp_state *s, const jim_event *e)
{
    if (s->hold && !keys_down(s)) {
        s->held_count = 0; /* a new chord */
    }
    for (uint8_t i = 0; i < s->held_count; i++) {
        if (s->held[i] == e->note) {
            remove_at(s, i);
            break;
        }
    }
    if (s->held_count == JIM_ARP_HELD) {
        remove_at(s, 0);
    }
    s->held[s->held_count] = e->note;
    s->held_ids[s->held_count] = JIM_NOTE_ID(e);
    s->down[s->held_count++] = 1;
    s->velocity = e->velocity ? e->velocity : VELOCITY;
    rebuild(s);
    if (!s->playing) {
        jim_groove_clear(&s->queued);
        s->playing = 1;
        s->starting = 1;
        s->pos = 0;
        s->grid = 0;
    }
}

static void note_off(arp_state *s, const jim_event *e)
{
    for (uint8_t i = 0; i < s->held_count; i++) {
        if (s->held[i] == e->note) {
            if (s->hold) {
                s->down[i] = 0;
            } else {
                remove_at(s, i);
            }
            break;
        }
    }
    rebuild(s);
    if (!s->held_count) {
        stop(s);
    }
}

static void set_param(arp_state *s, uint8_t p, q15 v)
{
    switch (p) {
    case JIM_ARP_PARAM_STEP: s->step = (uint8_t)choice(v, STEP_CHOICES); break;
    case JIM_ARP_PARAM_MODE: s->mode = (uint8_t)choice(v, MODES); break;
    case JIM_ARP_PARAM_PATTERN: s->pattern = (uint8_t)choice(v, PATTERNS); break;
    case JIM_ARP_PARAM_HOLD:
        s->hold = (uint8_t)choice(v, 2u);
        if (!s->hold) { /* the latched notes whose keys are up go */
            for (uint8_t i = s->held_count; i-- > 0;) {
                if (!s->down[i]) {
                    remove_at(s, i);
                }
            }
            if (!s->held_count && s->playing) {
                stop(s);
            }
        }
        break;
    case JIM_ARP_PARAM_LENGTH: s->length = (uint8_t)(1u + choice(v, 64u)); break;
    case JIM_ARP_PARAM_TYPE: s->type = (uint8_t)choice(v, TYPES); break;
    case JIM_ARP_PARAM_DASH: s->dash = (uint8_t)choice(v, 2u); break;
    case JIM_ARP_PARAM_SWING: s->swing_pct = (uint8_t)(50u + choice(v, 26u)); break;
    default: break;
    }
    if (s->length > 64u) {
        s->length = 64u;
    }
    rebuild(s);
    timing(s);
    s->starting |= s->playing; /* a new step or swing: its place on the clock's grid again at the next tick */
}

static void handle_event(void *state, const jim_event *e)
{
    arp_state *s = state;
    switch (e->type) {
    case JIM_EVENT_NOTE_ON: note_on(s, e); break;
    case JIM_EVENT_NOTE_OFF: note_off(s, e); break;
    case JIM_EVENT_PARAM: set_param(s, e->param, e->value); break;
    case JIM_EVENT_STOP:
        s->held_count = 0;
        s->seq_len = 0;
        stop(s);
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
        out[n].value = id; /* issue #89: the key's id it comes from: its expression follows it */
        n++;
    }
    return n;
}

static uint32_t step_now(arp_state *s, jim_event *out, uint32_t n, uint32_t max, uint32_t frame)
{
    if (s->mode == MODE_TRIG && !(s->grid & 3u)) {
        s->pos = 0; /* trig: the first note pressed on every beat (4 steps) */
    }
    const int dot = (pattern_masks[s->pattern] >> s->grid) & 1u;
    s->grid = (uint8_t)((s->grid + 1u) & 15u);
    if (!s->seq_len) {
        return n;
    }
    if (!dot) {
        if (s->dash) { /* pause: that note is left out */
            s->pos = s->pos + 1u < s->seq_len ? (uint8_t)(s->pos + 1u) : 0u;
        }
        return n;
    }
    if (s->sounding != NO_NOTE) {
        n = emit(out, n, max, frame, JIM_EVENT_NOTE_OFF, s->sounding, 0, s->sounding_id);
    }
    const uint8_t at = s->pos < s->seq_len ? s->pos : 0u;
    s->sounding = s->seq[at];
    s->sounding_id = s->seq_ids[at];
    s->ticks_on = 0;
    n = emit(out, n, max, frame, JIM_EVENT_NOTE_ON, s->sounding, jim_groove_velocity(s->velocity, s->hit),
             s->sounding_id);
    s->pos = s->pos + 1u < s->seq_len ? (uint8_t)(s->pos + 1u) : 0u;
    return n;
}

static uint32_t notes(void *state, uint32_t frames, jim_event *out, uint32_t max)
{
    arp_state *s = state;
    uint32_t n = 0;
    for (uint8_t i = 0; i < s->pending_count; i++) {
        if (n < max) {
            out[n++] = s->pending[i];
        }
    }
    s->pending_count = 0;
    uint32_t ticks[4], at[4];
    const jim_clock *c = s->clock;
    const uint32_t k = c ? jim_tick_read(&s->reader, c->tick, c->tick_fraction, c->frames_per_tick_q16, frames, ticks,
                                         at, 4)
                         : jim_tick_read_own(&s->reader, frames, ticks, at, 4);
    for (uint32_t t = 0; t < k; t++) {
        if (s->sounding != NO_NOTE && ++s->ticks_on >= s->length) { /* the note's length is up */
            n = emit(out, n, max, at[t], JIM_EVENT_NOTE_OFF, s->sounding, 0, s->sounding_id);
            s->sounding = NO_NOTE;
        }
        if (!s->playing) {
            continue;
        }
        int step;
        if (s->starting) { /* the first tick since the key: the clock's grid says when the first step plays */
            uint32_t pt;
            s->starting = 0;
            s->grid = (uint8_t)(jim_tick_grid_place(ticks[t], s->pair, s->swung, &pt) & 15u);
            s->pair_tick = (uint16_t)pt;
            step = s->pair_tick == 0 || s->pair_tick == s->swung;
        } else {
            if (++s->pair_tick >= s->pair) {
                s->pair_tick = 0;
            }
            step = s->pair_tick == 0 || s->pair_tick == s->swung;
        }
        /* a step due now plays when the song's groove says (ADR 0014): at once with none */
        if (step && !jim_groove_push(&s->queued, s->groove, ticks[t], c ? c->beats_per_bar : 4u, &s->hit)) {
            n = step_now(s, out, n, max, at[t]);
        }
        while (jim_groove_take(&s->queued, ticks[t], &s->hit)) {
            n = step_now(s, out, n, max, at[t]);
        }
    }
    return n;
}

static JIM_COLD int animating(const void *state)
{
    const arp_state *s = state;
    return s->playing || s->sounding != NO_NOTE;
}

/* A choice's gauge: where the i-th of n stands, 0-1000. */
static JIM_COLD int place_of(uint32_t i, uint32_t n)
{
    return n > 1u ? (int)(i * 1000u / (n - 1u)) : 0;
}

/* A block's words and gauge (the core's standard page: issue #30, "Blocks"), from the state: "1/16",
 * "each", "x-x-", "on"; shift's "12 ticks", "+7 +9 -5", "skip", "50%". */
static JIM_COLD int show(const void *state, uint32_t param, char *text, uint32_t max)
{
    const arp_state *s = state;
    switch (param) {
    case JIM_ARP_PARAM_STEP:
        jim_str_copy(text, (int)max, step_names[s->step]);
        return place_of(s->step, STEP_CHOICES);
    case JIM_ARP_PARAM_MODE:
        jim_str_copy(text, (int)max, mode_names[s->mode]);
        return place_of(s->mode, MODES);
    case JIM_ARP_PARAM_PATTERN:
        jim_str_copy(text, (int)max, pattern_names[s->pattern]);
        return place_of(s->pattern, PATTERNS);
    case JIM_ARP_PARAM_HOLD:
        jim_str_copy(text, (int)max, hold_names[s->hold]);
        return place_of(s->hold, 2u);
    case JIM_ARP_PARAM_LENGTH:
        jim_decimal(text, s->length);
        jim_str_append(text, (int)max, " ticks");
        return place_of(s->length - 1u, 64u);
    case JIM_ARP_PARAM_TYPE:
        jim_str_copy(text, (int)max, type_names[s->type]);
        return place_of(s->type, TYPES);
    case JIM_ARP_PARAM_DASH:
        jim_str_copy(text, (int)max, dash_names[s->dash]);
        return place_of(s->dash, 2u);
    case JIM_ARP_PARAM_SWING:
        jim_decimal(text, s->swing_pct);
        jim_str_append(text, (int)max, "%");
        return ((int)s->swing_pct - 50) * 1000 / 25;
    default:
        return -2;
    }
}

/* The page's picture, over the blocks: the sequence, a bar per note at its pitch, the one sounding yellow; under it
 * the pattern's 16 steps. Records "arp.notes" (the sequence's length) and each setting ("arp.length": "12 ticks"). */
static JIM_COLD void visual(const void *state, const struct jim_canvas *canvas, int x0, int y0, int x1, int y1)
{
    const arp_state *s = state;
    const jim_canvas *c = canvas;
    const int w = x1 - x0, top = y0 + 2, strip_h = y1 - y0 - 14;
    char text[32];

    const int cell = w / (int)SEQ_MAX * 2;
    int lo = 127, hi = 0; /* the notes span the strip's height (an octave at least) */
    for (uint8_t i = 0; i < s->seq_len && i < SEQ_MAX / 2u; i++) {
        lo = s->seq[i] < lo ? s->seq[i] : lo;
        hi = s->seq[i] > hi ? s->seq[i] : hi;
    }
    const int span = hi - lo < 12 ? 12 : hi - lo;
    for (uint8_t i = 0; i < s->seq_len && i < SEQ_MAX / 2u; i++) {
        const int cx = x0 + i * cell, y = top + strip_h - 6 - ((int)s->seq[i] - lo) * (strip_h - 10) / span;
        const uint8_t played = s->pos ? (uint8_t)(s->pos - 1u) : (uint8_t)(s->seq_len - 1u);
        jim_fill(c, cx + 1, y, cx + cell - 1, y + 3,
                 s->sounding != NO_NOTE && i == played ? JIM_UI_ACCENT : JIM_UI_TEXT);
    }
    jim_fill(c, x0, top + strip_h - 1, x1, top + strip_h, JIM_UI_LINE);
    jim_decimal(text, s->seq_len);
    jim_ui_note("arp.notes", text, x0, top, w, strip_h);

    /* the trigger pattern's 16 steps, white's colour where a note plays */
    const int dy = y1 - 6;
    for (uint32_t i = 0; i < 16u; i++) {
        const int on = (pattern_masks[s->pattern] >> i) & 1u, dx = x1 - 96 + (int)i * 6;
        jim_fill(c, dx, dy, dx + 4, dy + 4, on ? jim_ui_encoder_colour(JIM_ENCODER_3) : JIM_UI_LINE);
    }

    static const char *const names[JIM_PARAM_COUNT] = { "arp.step",   "arp.mode", "arp.pattern", "arp.hold",
                                                        "arp.length", "arp.type", "arp.dash",    "arp.swing" };
    for (uint32_t p = 0; p < JIM_PARAM_COUNT; p++) {
        show(s, p, text, sizeof text);
        jim_ui_note(names[p], text, x0 + (int)(p % 4u) * w / 4, y1, w / 4, JIM_GLYPH_H);
    }
}

const jim_module jim_engine_arp = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_NOTE,
    .id = "org.jimos.arp",
    .name = "arp",
    .state_size = sizeof(arp_state),
    .state_align = _Alignof(arp_state),
    .params = {
        { "step", 18724 }, /* 1/16: the 5th of 8 */
        { "mode", 0 },
        { "pattern", 0 },
        { "hold", 0 },
        { "length", 5722 }, /* 12 ticks: half a 1/16 */
        { "type", 0 },
        { "dash", 0 },
        { "swing", 0 },
    },
    .choices = {
        [JIM_ARP_PARAM_STEP] = step_names,
        [JIM_ARP_PARAM_MODE] = mode_names,
        [JIM_ARP_PARAM_PATTERN] = pattern_names,
        [JIM_ARP_PARAM_HOLD] = hold_names,
        [JIM_ARP_PARAM_TYPE] = type_names,
        [JIM_ARP_PARAM_DASH] = dash_names,
    },
    .help = { "hold a chord: one note a step", "mode and type add notes", "length in ticks, 96 a beat" },
    .init = init,
    .handle_event = handle_event,
    .animating = animating,
    .visual = visual,
    .show = show,
    .notes = notes,
};
