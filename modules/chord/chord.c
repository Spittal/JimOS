/*
 * The chord: a note effect (the sequencer key's place, docs/modules.md "note"). Each note played sounds with up to six
 * notes added, each at its own interval from it (-36 to +36 semitones; 0: that note is off) and at its own share of the
 * played note's velocity (1-100 %). It starts as a major triad: +4 and +7, at full velocity.
 *
 * The controls, all endless (the module keeps the values; its save() keeps them with the sound), on two pages:
 *   notes 1-4   blue, green, white, orange: notes 1-4's intervals; with shift: their velocities
 *   notes 5-6   blue, green: notes 5 and 6's intervals; with shift: their velocities
 * An orange click goes to the second page, a blue click back (the kit's rule for clicks); the page is the first again
 * whenever it is opened.
 *
 * What a note started, its note-off ends: each note played keeps the notes it gave (played and added, by number and
 * id), so a setting changed while it is held changes the next note, never what this one releases. Two held notes may
 * give the same note (C with +7 and G played): it sounds again from the second (struck anew, at its velocity) and ends
 * when the last note holding it is released. One note never gives the same note twice: two added notes at one
 * interval sound once, at the first's velocity. Notes outside 0-127 are left out. The note's id (JIM_NOTE_ID: an MPE
 * controller's) goes with every note it gives, so its own bend and pressure move the whole chord.
 *
 * notes() gives at most JIM_NOTES_MAX events a chunk; more wait in a queue for the next. A stop (the effect off,
 * swapped, removed) forgets everything and passes a stop to the instrument: every voice released.
 */
#include "jim/engines/chord.h"

#include "jim/gfx.h"
#include "jim/ui.h"

#define OUTS (JIM_CHORD_NOTES + 1u) /* the note played and those added */
#define QUEUE 128u                  /* events waiting for notes(): a power of two */
#define VELOCITY 127u               /* a note that came with none */
#define PAGES 2u
#define ROW 4u /* encoders */
#define NO_SLOT 0xFFu

typedef struct held {
    uint8_t note, id, count;
    uint8_t out[OUTS]; /* the notes it gave, the played one (if in range) first */
} held;

typedef struct queued {
    uint8_t type, note, velocity, param, id;
} queued;

typedef struct chord_state {
    int8_t interval[JIM_CHORD_NOTES]; /* -36..36, 0 off */
    uint8_t velocity[JIM_CHORD_NOTES]; /* 1..100 % of the note played */
    uint8_t page;
    uint8_t held_count;
    held held[JIM_CHORD_HELD]; /* oldest first */
    uint8_t head, tail;        /* the queue: head - tail waiting (mod 256: QUEUE divides it) */
    queued queue[QUEUE];
} chord_state;

static const int8_t start_interval[JIM_CHORD_NOTES] = { 4, 7, 0, 0, 0, 0 };

/* ---- the notes ---- */

static uint32_t waiting(const chord_state *s)
{
    return (uint8_t)(s->head - s->tail);
}

static void push(chord_state *s, uint8_t type, uint8_t note, uint8_t velocity, uint8_t param, uint8_t id)
{
    if (waiting(s) < QUEUE) {
        s->queue[s->head % QUEUE] = (queued){ type, note, velocity, param, id };
        s->head++;
    }
}

/* Whether a held note other than none of them still gives `note` with `id`. */
static int sounding(const chord_state *s, uint8_t note, uint8_t id)
{
    for (uint32_t i = 0; i < s->held_count; i++) {
        const held *h = &s->held[i];
        if (h->id != id) {
            continue;
        }
        for (uint32_t k = 0; k < h->count; k++) {
            if (h->out[k] == note) {
                return 1;
            }
        }
    }
    return 0;
}

/* The held note `i` released: those of its notes nothing else holds end. */
static void release(chord_state *s, uint32_t i, uint8_t velocity, uint8_t param)
{
    const held h = s->held[i];
    for (uint32_t j = i; j + 1u < s->held_count; j++) {
        s->held[j] = s->held[j + 1u];
    }
    s->held_count--;
    for (uint32_t k = 0; k < h.count; k++) {
        if (!sounding(s, h.out[k], h.id)) {
            push(s, JIM_EVENT_NOTE_OFF, h.out[k], velocity, param, h.id);
        }
    }
}

static int find(const chord_state *s, uint8_t note, uint8_t id)
{
    for (uint32_t i = 0; i < s->held_count; i++) {
        if (s->held[i].note == note && s->held[i].id == id) {
            return (int)i;
        }
    }
    return -1;
}

static void note_on(chord_state *s, const jim_event *e)
{
    const uint8_t note = e->note & 0x7Fu, id = JIM_NOTE_ID(e);
    const uint8_t v = e->velocity ? e->velocity : VELOCITY;
    const int was = find(s, note, id);
    if (was >= 0) { /* the same note again before its note-off: the first ends, the second starts */
        release(s, (uint32_t)was, 0, e->param);
    }
    if (s->held_count == JIM_CHORD_HELD) {
        release(s, 0, 0, 0);
    }
    held h = { note, id, 0, { 0 } };
    uint8_t vel[OUTS];
    h.out[h.count] = note;
    vel[h.count++] = v;
    for (uint32_t a = 0; a < JIM_CHORD_NOTES; a++) {
        const int n = (int)note + s->interval[a];
        if (!s->interval[a] || n < 0 || n > 127) {
            continue;
        }
        int dup = 0;
        for (uint32_t k = 0; k < h.count; k++) {
            dup |= h.out[k] == (uint8_t)n;
        }
        if (!dup) {
            const uint32_t scaled = ((uint32_t)v * s->velocity[a] + 50u) / 100u;
            h.out[h.count] = (uint8_t)n;
            vel[h.count++] = (uint8_t)(scaled ? scaled : 1u);
        }
    }
    if (QUEUE - waiting(s) < h.count) {
        return; /* no room: the note is dropped whole (its note-off then passes as it came, harmlessly) */
    }
    for (uint32_t k = 0; k < h.count; k++) {
        push(s, JIM_EVENT_NOTE_ON, h.out[k], vel[k], e->param, id);
    }
    s->held[s->held_count++] = h;
}

static void note_off(chord_state *s, const jim_event *e)
{
    const int i = find(s, e->note & 0x7Fu, JIM_NOTE_ID(e));
    if (i >= 0) {
        release(s, (uint32_t)i, e->velocity, e->param);
    } else { /* not one it started: as it came */
        push(s, JIM_EVENT_NOTE_OFF, e->note, e->velocity, e->param, JIM_NOTE_ID(e));
    }
}

/* ---- the controls ---- */

/* The added note a control of the page shown turns (NO_SLOT: none), and whether it is its velocity. */
static uint8_t slot_of(const chord_state *s, uint32_t param, int *velocity)
{
    const uint32_t column = param % ROW;
    *velocity = param >= ROW;
    const uint32_t slot = (s->page ? ROW : 0u) + column;
    return slot < JIM_CHORD_NOTES ? (uint8_t)slot : (uint8_t)NO_SLOT;
}

static int clamp(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static void turn(chord_state *s, uint32_t param, int delta)
{
    int velocity;
    const uint8_t slot = slot_of(s, param, &velocity);
    if (slot == NO_SLOT) {
        return;
    }
    if (velocity) {
        s->velocity[slot] = (uint8_t)clamp(s->velocity[slot] + delta, 1, 100);
    } else {
        s->interval[slot] = (int8_t)clamp(s->interval[slot] + delta, -JIM_CHORD_INTERVAL_MAX, JIM_CHORD_INTERVAL_MAX);
    }
}

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    (void)config;
    chord_state *s = state;
    for (uint32_t a = 0; a < JIM_CHORD_NOTES; a++) {
        s->interval[a] = start_interval[a];
        s->velocity[a] = 100;
    }
    s->page = 0;
    s->held_count = 0;
    s->head = s->tail = 0;
}

static void handle_event(void *state, const jim_event *e)
{
    chord_state *s = state;
    switch (e->type) {
    case JIM_EVENT_NOTE_ON: note_on(s, e); break;
    case JIM_EVENT_NOTE_OFF: note_off(s, e); break;
    case JIM_EVENT_TURN:
        if (e->param < JIM_PARAM_COUNT) {
            turn(s, e->param, e->value);
        }
        break;
    case JIM_EVENT_TAP:
        if (e->param == 3u && s->page + 1u < PAGES) { /* an orange click: the next page */
            s->page++;
        } else if (e->param == 0u && s->page > 0u) { /* a blue click: back */
            s->page--;
        }
        break;
    case JIM_EVENT_SHOWN: s->page = 0; break; /* opened or left: the first page */
    case JIM_EVENT_STOP:
        s->held_count = 0;
        s->head = s->tail = 0;
        push(s, JIM_EVENT_STOP, 0, 0, 0, 0); /* the instrument: every voice released */
        break;
    default: break;
    }
}

static uint32_t notes(void *state, uint32_t frames, jim_event *out, uint32_t max)
{
    (void)frames;
    chord_state *s = state;
    uint32_t n = 0;
    while (n < max && s->tail != s->head) {
        const queued q = s->queue[s->tail % QUEUE];
        s->tail++;
        out[n++] = (jim_event){ 0, q.type, q.note, q.velocity, q.param, (q15)q.id };
    }
    return n;
}

/* ---- what is kept: the twelve values ---- */

#define SAVED 12u

static JIM_COLD uint32_t save(const void *state, void *out, uint32_t max)
{
    const chord_state *s = state;
    uint8_t *b = out;
    if (max < SAVED) {
        return 0;
    }
    for (uint32_t a = 0; a < JIM_CHORD_NOTES; a++) {
        b[a] = (uint8_t)(s->interval[a] + JIM_CHORD_INTERVAL_MAX);
        b[JIM_CHORD_NOTES + a] = s->velocity[a];
    }
    return SAVED;
}

static JIM_COLD int load(void *state, const void *in, uint32_t bytes, uint16_t version)
{
    chord_state *s = state;
    const uint8_t *b = in;
    if (version != 1u || bytes < SAVED) {
        return -1;
    }
    for (uint32_t a = 0; a < JIM_CHORD_NOTES; a++) {
        if (b[a] > 2u * JIM_CHORD_INTERVAL_MAX || b[JIM_CHORD_NOTES + a] < 1u || b[JIM_CHORD_NOTES + a] > 100u) {
            return -1;
        }
    }
    for (uint32_t a = 0; a < JIM_CHORD_NOTES; a++) {
        s->interval[a] = (int8_t)(b[a] - JIM_CHORD_INTERVAL_MAX);
        s->velocity[a] = b[JIM_CHORD_NOTES + a];
    }
    return 0;
}

/* ---- the page ---- */

static const jim_param_info page_params[PAGES][JIM_PARAM_COUNT] = {
    { { "interval 1", 0 }, { "interval 2", 0 }, { "interval 3", 0 }, { "interval 4", 0 },
      { "velocity 1", 0 }, { "velocity 2", 0 }, { "velocity 3", 0 }, { "velocity 4", 0 } },
    { { "interval 5", 0 }, { "interval 6", 0 }, { 0, 0 }, { 0, 0 }, { "velocity 5", 0 }, { "velocity 6", 0 } },
};
static const char *const page_taps[PAGES][JIM_TAP_COUNT] = {
    { 0, 0, 0, "notes 5-6" },
    { "notes 1-4" },
};
static const char *const page_help[JIM_HELP_LINES] = { "each note played, with up to six added",
                                                      "an interval of 0 leaves a note out",
                                                      "velocity: % of the note played" };
static const jim_controls page_controls[PAGES] = {
    { page_params[0], page_taps[0], 0xFFu, page_help, 0 },
    { page_params[1], page_taps[1], 0xFFu, page_help, 0 },
};

static JIM_COLD const jim_controls *controls(const void *state)
{
    const chord_state *s = state;
    return &page_controls[s->page < PAGES ? s->page : 0u];
}

static JIM_COLD void interval_text(char *text, uint32_t max, int interval)
{
    if (!interval) {
        jim_str_copy(text, (int)max, "off");
        return;
    }
    char n[8];
    jim_decimal(n, interval);
    jim_str_copy(text, (int)max, interval > 0 ? "+" : "");
    jim_str_append(text, (int)max, n);
}

/* A block's words and gauge (the kit's blocks): an interval "+7", "-12" or "off", a velocity "80%". */
static JIM_COLD int show(const void *state, uint32_t param, char *text, uint32_t max)
{
    const chord_state *s = state;
    int velocity;
    const uint8_t slot = param < JIM_PARAM_COUNT ? slot_of(s, param, &velocity) : (uint8_t)NO_SLOT;
    if (slot == NO_SLOT) {
        return -2;
    }
    if (velocity) {
        jim_decimal(text, s->velocity[slot]);
        jim_str_append(text, (int)max, "%");
        return s->velocity[slot] * 10;
    }
    interval_text(text, max, s->interval[slot]);
    return (s->interval[slot] + JIM_CHORD_INTERVAL_MAX) * 1000 / (2 * JIM_CHORD_INTERVAL_MAX);
}

/* The encoders' colours as lines on black (docs/drawing.md), and each at 0.375 for depth. */
static const jim_rgb565 bright[ROW] = { JIM_RGB(0x5b, 0x8d, 0xff), JIM_RGB(0x1f, 0xe3, 0x9a),
                                        JIM_RGB(0xee, 0xee, 0xee), JIM_RGB(0xff, 0xa6, 0x00) };
static const jim_rgb565 faded[ROW] = { JIM_RGB(0x22, 0x35, 0x60), JIM_RGB(0x0b, 0x55, 0x3a),
                                       JIM_RGB(0x59, 0x59, 0x59), JIM_RGB(0x60, 0x3e, 0x00) };

/* The page's picture, over the blocks: the chord on a line of pitch, -36 to +36 semitones across, the note played a
 * white bar in the middle and each added note a bar at its interval, as tall as its velocity, in the colour of the
 * encoder that turns it (the other page's notes faded); a tick at each octave. Records "chord.page" ("1-4"),
 * "chord.notes" (the added intervals, "+4 +7"), and "chord.note1".."chord.note6" ("+4 100%", "off"). */
static JIM_COLD void visual(const void *state, const struct jim_canvas *canvas, int x0, int y0, int x1, int y1)
{
    const chord_state *s = state;
    const jim_canvas *c = canvas;
    const int span = 2 * JIM_CHORD_INTERVAL_MAX + 1;
    const int step = (x1 - x0 - 8) / span, left = x0 + (x1 - x0 - step * span) / 2;
    const int base = y1 - 8, top = y0 + JIM_GLYPH_H + 6, tall = base - top;
    char text[32];

    jim_text(c, x0 + 2, y0 + 2, 1, s->page ? "notes 5-6" : "notes 1-4", JIM_UI_DIM);
    jim_ui_note("chord.page", s->page ? "5-6" : "1-4", x0 + 2, y0 + 2, 60, JIM_GLYPH_H);

    jim_fill(c, left, base, left + step * span, base + 1, JIM_UI_LINE);
    for (int o = -JIM_CHORD_INTERVAL_MAX; o <= JIM_CHORD_INTERVAL_MAX; o += 12) {
        const int x = left + (o + JIM_CHORD_INTERVAL_MAX) * step + step / 2;
        jim_fill(c, x, base + 2, x + 1, base + 5, JIM_UI_DIM);
    }
    const int mid = left + JIM_CHORD_INTERVAL_MAX * step;
    jim_fill(c, mid, top, mid + step - 1, base, JIM_UI_TEXT);

    text[0] = 0;
    for (uint32_t a = 0; a < JIM_CHORD_NOTES; a++) {
        const uint32_t page = a / ROW, column = a % ROW;
        const int iv = s->interval[a];
        char one[16], name[12] = "chord.note";
        interval_text(one, sizeof one, iv);
        if (iv) {
            const int x = left + (iv + JIM_CHORD_INTERVAL_MAX) * step, h = tall * s->velocity[a] / 100;
            jim_fill(c, x, base - (h < 2 ? 2 : h), x + step - 1, base, page == s->page ? bright[column] : faded[column]);
            if (text[0]) {
                jim_str_append(text, sizeof text, " ");
            }
            jim_str_append(text, sizeof text, one);
            char pct[8];
            jim_decimal(pct, s->velocity[a]);
            jim_str_append(one, sizeof one, " ");
            jim_str_append(one, sizeof one, pct);
            jim_str_append(one, sizeof one, "%");
        }
        char digit[2] = { (char)('1' + a), 0 };
        jim_str_append(name, sizeof name, digit);
        jim_ui_note(name, one, x0, y0, x1 - x0, y1 - y0);
    }
    jim_ui_note("chord.notes", text[0] ? text : "none", left, top, step * span, tall);
}

const jim_module jim_engine_chord = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_NOTE,
    .id = "org.jimos.chord",
    .name = "chord",
    .state_size = sizeof(chord_state),
    .state_align = _Alignof(chord_state),
    .endless = 0xFFu, /* all eight: the module keeps the values, two pages of them */
    .params = {
        { "interval 1", 0 }, { "interval 2", 0 }, { "interval 3", 0 }, { "interval 4", 0 },
        { "velocity 1", 0 }, { "velocity 2", 0 }, { "velocity 3", 0 }, { "velocity 4", 0 },
    },
    .taps = { 0, 0, 0, "notes 5-6" },
    .help = { "each note played, with up to six added", "an interval of 0 leaves a note out",
              "velocity: % of the note played" },
    .state_version = 1,
    .init = init,
    .handle_event = handle_event,
    .notes = notes,
    .save = save,
    .load = load,
    .controls = controls,
    .visual = visual,
    .show = show,
};
