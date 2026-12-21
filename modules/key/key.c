/*
 * The key: a note effect (the sequencer key's place, docs/modules.md "note") that keeps every note played in a key.
 *
 *   blue    the root, c to b
 *   green   the scale: major, minor, dorian, mixolydian, lydian, phrygian, locrian, harmonic minor, melodic minor
 *           (rising), major and minor pentatonic, blues, chromatic (every note: nothing moves)
 *   white   where a note outside the key goes: the nearest note in it (halfway between two: the lower), the next
 *           below, or the next above
 * A note in the key passes as it came. One that would leave 0-127 goes the other way.
 *
 * What a note started, its note-off ends: each note played keeps the note it gave, so a key changed while it is held
 * changes the next note, never what this one releases. Two held notes may give the same note (c and c# in c major):
 * it sounds again from the second (struck anew) and ends when the last note holding it is released. The note keeps
 * its velocity, its id (JIM_NOTE_ID) and its shift.
 *
 * notes() gives at most JIM_NOTES_MAX events a chunk; more wait in a queue for the next. A stop (the effect off,
 * swapped, removed) forgets everything and passes a stop to the instrument: every voice released.
 */
#include "jim/engines/key.h"

#include "jim/gfx.h"
#include "jim/ui.h"

#define QUEUE 64u /* events waiting for notes(): a power of two */
#define SNAPS 3u
#define ROOTS 12u
enum { SNAP_NEAREST, SNAP_DOWN, SNAP_UP };

/* Each scale's notes, bit i the note i semitones above the root. */
static const uint16_t scale_masks[JIM_INKEY_SCALES] = {
    0xAB5u, /* major: 0 2 4 5 7 9 11 */
    0x5ADu, /* minor: 0 2 3 5 7 8 10 */
    0x6ADu, /* dorian: 0 2 3 5 7 9 10 */
    0x6B5u, /* mixolydian: 0 2 4 5 7 9 10 */
    0xAD5u, /* lydian: 0 2 4 6 7 9 11 */
    0x5ABu, /* phrygian: 0 1 3 5 7 8 10 */
    0x56Bu, /* locrian: 0 1 3 5 6 8 10 */
    0x9ADu, /* harmonic minor: 0 2 3 5 7 8 11 */
    0xAADu, /* melodic minor: 0 2 3 5 7 9 11 */
    0x295u, /* major pentatonic: 0 2 4 7 9 */
    0x4A9u, /* minor pentatonic: 0 3 5 7 10 */
    0x4E9u, /* blues: 0 3 5 6 7 10 */
    0xFFFu, /* chromatic */
};
static const char *const scale_names[JIM_INKEY_SCALES + 1] = { "major", "minor", "dorian", "mixolydian", "lydian",
                                                               "phrygian", "locrian", "harmonic min", "melodic min",
                                                               "major pent", "minor pent", "blues", "chromatic", 0 };
static const char *const root_names[ROOTS + 1] = { "c", "c#", "d", "d#", "e", "f", "f#", "g", "g#", "a", "a#", "b", 0 };
static const char *const snap_names[SNAPS + 1] = { "nearest", "down", "up", 0 };

typedef struct held {
    uint8_t note, id, out;
} held;

typedef struct queued {
    uint8_t type, note, velocity, param, id;
} queued;

typedef struct key_state {
    uint8_t root, scale, snap;
    uint8_t held_count;
    held held[JIM_INKEY_HELD]; /* oldest first */
    uint8_t head, tail;        /* the queue: head - tail waiting (mod 256: QUEUE divides it) */
    queued queue[QUEUE];
} key_state;

static uint32_t choice(q15 value, uint32_t n)
{
    /* The host sends floor(i * Q15_MAX / (n - 1)) for the i-th of n: rounding by 2^15 gives i back (n < 128). */
    const uint32_t v = value < 0 ? 0u : (uint32_t)value;
    const uint32_t i = (v * (n - 1u) + 16384u) >> 15;
    return i < n ? i : n - 1u;
}

static int in_key(const key_state *s, int note)
{
    return note >= 0 && note <= 127 && ((scale_masks[s->scale] >> ((uint32_t)(note + 12 - s->root) % 12u)) & 1u);
}

/* The note `note` gives: itself in the key, else the snap's way (the other way at the ends of 0-127). */
static uint8_t snap(const key_state *s, int note)
{
    if (in_key(s, note)) {
        return (uint8_t)note;
    }
    for (int pass = 0; pass < 2; pass++) {
        for (int d = 1; d < 12; d++) {
            const int down = in_key(s, note - d), up = in_key(s, note + d);
            if (s->snap == SNAP_NEAREST && (down || up)) {
                return (uint8_t)(down ? note - d : note + d);
            }
            if (down && (s->snap == SNAP_DOWN) != pass) {
                return (uint8_t)(note - d);
            }
            if (up && (s->snap == SNAP_UP) != pass) {
                return (uint8_t)(note + d);
            }
        }
    }
    return (uint8_t)note; /* every scale has notes in any octave: not reached */
}

/* ---- the notes ---- */

static uint32_t waiting(const key_state *s)
{
    return (uint8_t)(s->head - s->tail);
}

static void push(key_state *s, uint8_t type, uint8_t note, uint8_t velocity, uint8_t param, uint8_t id)
{
    if (waiting(s) < QUEUE) {
        s->queue[s->head % QUEUE] = (queued){ type, note, velocity, param, id };
        s->head++;
    }
}

static int find(const key_state *s, uint8_t note, uint8_t id)
{
    for (uint32_t i = 0; i < s->held_count; i++) {
        if (s->held[i].note == note && s->held[i].id == id) {
            return (int)i;
        }
    }
    return -1;
}

/* The held note `i` released: its note ends unless another held note gives it too. */
static void release(key_state *s, uint32_t i, uint8_t velocity, uint8_t param)
{
    const held h = s->held[i];
    for (uint32_t j = i; j + 1u < s->held_count; j++) {
        s->held[j] = s->held[j + 1u];
    }
    s->held_count--;
    for (uint32_t j = 0; j < s->held_count; j++) {
        if (s->held[j].out == h.out && s->held[j].id == h.id) {
            return;
        }
    }
    push(s, JIM_EVENT_NOTE_OFF, h.out, velocity, param, h.id);
}

static void note_on(key_state *s, const jim_event *e)
{
    const uint8_t note = e->note & 0x7Fu, id = JIM_NOTE_ID(e);
    const int was = find(s, note, id);
    if (was >= 0) { /* the same note again before its note-off: the first ends, the second starts */
        release(s, (uint32_t)was, 0, e->param);
    }
    if (s->held_count == JIM_INKEY_HELD) {
        release(s, 0, 0, 0);
    }
    if (waiting(s) >= QUEUE) {
        return; /* no room: dropped (its note-off then passes as it came, harmlessly) */
    }
    const uint8_t out = snap(s, note);
    push(s, JIM_EVENT_NOTE_ON, out, e->velocity, e->param, id);
    s->held[s->held_count++] = (held){ note, id, out };
}

static void note_off(key_state *s, const jim_event *e)
{
    const int i = find(s, e->note & 0x7Fu, JIM_NOTE_ID(e));
    if (i >= 0) {
        release(s, (uint32_t)i, e->velocity, e->param);
    } else { /* not one it started: as it came */
        push(s, JIM_EVENT_NOTE_OFF, e->note, e->velocity, e->param, JIM_NOTE_ID(e));
    }
}

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    (void)config;
    key_state *s = state;
    s->root = 0;
    s->scale = 0;
    s->snap = SNAP_NEAREST;
    s->held_count = 0;
    s->head = s->tail = 0;
}

static void handle_event(void *state, const jim_event *e)
{
    key_state *s = state;
    switch (e->type) {
    case JIM_EVENT_NOTE_ON: note_on(s, e); break;
    case JIM_EVENT_NOTE_OFF: note_off(s, e); break;
    case JIM_EVENT_PARAM:
        if (e->param == JIM_INKEY_PARAM_ROOT) {
            s->root = (uint8_t)choice(e->value, ROOTS);
        } else if (e->param == JIM_INKEY_PARAM_SCALE) {
            s->scale = (uint8_t)choice(e->value, JIM_INKEY_SCALES);
        } else if (e->param == JIM_INKEY_PARAM_SNAP) {
            s->snap = (uint8_t)choice(e->value, SNAPS);
        }
        break;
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
    key_state *s = state;
    uint32_t n = 0;
    while (n < max && s->tail != s->head) {
        const queued q = s->queue[s->tail % QUEUE];
        s->tail++;
        out[n++] = (jim_event){ 0, q.type, q.note, q.velocity, q.param, (q15)q.id };
    }
    return n;
}

/* ---- the page ---- */

/* The encoders' colours as lines on black (docs/drawing.md). */
#define BLUE JIM_RGB(0x5b, 0x8d, 0xff)
#define GREEN JIM_RGB(0x1f, 0xe3, 0x9a)
#define WHITE JIM_RGB(0xee, 0xee, 0xee)
#define GREEN_FADED JIM_RGB(0x0b, 0x55, 0x3a) /* green at 0.375: depth, not grey (docs/drawing.md) */

/* Where each of the octave's notes sits on the keyboard: a white key's index, or a black key's (on the line between
 * two white keys, the line's index); `black` says which. */
static const uint8_t place[12] = { 0, 1, 1, 2, 2, 3, 4, 4, 5, 5, 6, 6 };
static const uint16_t black = 0x54Au; /* c# d# f# g# a# */

/* The page's picture, over the blocks: an octave of keys from c, the key's notes lit, the root blue (blue turns it)
 * and the others green (green chooses the scale), the rest faded green; under each note outside the key, white's
 * way: where it goes ("<" down, ">" up). Records "key.notes" (the key's notes, "c d e f g a b") and "key.moves" (each of the twelve:
 * "." stays, "<" or ">"). */
static JIM_COLD void visual(const void *state, const struct jim_canvas *canvas, int x0, int y0, int x1, int y1)
{
    const key_state *s = state;
    const jim_canvas *c = canvas;
    const int white_w = 24, black_w = 14;
    const int key_h = y1 - y0 - JIM_GLYPH_H - 12 > 48 ? 48 : y1 - y0 - JIM_GLYPH_H - 12;
    const int black_h = key_h * 3 / 5, left = x0 + (x1 - x0 - 7 * white_w) / 2, top = y0 + 4;
    const int marks = top + key_h + 4;
    char names[40] = "", moves[13];

    for (int pass = 0; pass < 2; pass++) { /* the white keys, then the black ones over them */
        for (int n = 0; n < 12; n++) {
            const int is_black = (black >> n) & 1;
            if (is_black != pass) {
                continue;
            }
            const int lit = in_key(s, 60 + n), root = n == s->root;
            const jim_rgb565 colour = !lit ? GREEN_FADED : root ? BLUE : GREEN;
            if (is_black) {
                const int x = left + place[n] * white_w - black_w / 2;
                jim_fill(c, x - 2, top, x + black_w + 2, top + black_h + 2, JIM_BLACK); /* a gap round it */
                if (lit) {
                    jim_fill(c, x, top, x + black_w, top + black_h, colour);
                } else {
                    jim_frame(c, x, top, x + black_w, top + black_h, GREEN_FADED);
                }
            } else {
                const int x = left + place[n] * white_w;
                jim_fill(c, x + 1, top, x + white_w - 1, top + key_h, colour);
            }
        }
    }
    for (int n = 0; n < 12; n++) {
        const int note = 60 + n, to = snap(s, note);
        const int is_black = (black >> n) & 1;
        const int cx = left + place[n] * white_w + (is_black ? 0 : white_w / 2);
        moves[n] = to < note ? '<' : to > note ? '>' : '.';
        if (to != note) {
            const char mark[2] = { moves[n], 0 };
            jim_text(c, cx - jim_text_width(1, mark) / 2, marks, 1, mark, WHITE);
        }
        if (to == note) {
            if (names[0]) {
                jim_str_append(names, sizeof names, " ");
            }
            jim_str_append(names, sizeof names, root_names[n]);
        }
    }
    moves[12] = 0;
    jim_ui_note("key.notes", names, left, top, 7 * white_w, key_h);
    jim_ui_note("key.moves", moves, left, marks, 7 * white_w, JIM_GLYPH_H);
}

const jim_module jim_engine_key = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_NOTE,
    .id = "org.jimos.key",
    .name = "key",
    .state_size = sizeof(key_state),
    .state_align = _Alignof(key_state),
    .params = {
        [JIM_INKEY_PARAM_ROOT] = { "root", 0 },   /* c */
        [JIM_INKEY_PARAM_SCALE] = { "scale", 0 }, /* major */
        [JIM_INKEY_PARAM_SNAP] = { "snap", 0 },   /* nearest */
    },
    .choices = {
        [JIM_INKEY_PARAM_ROOT] = root_names,
        [JIM_INKEY_PARAM_SCALE] = scale_names,
        [JIM_INKEY_PARAM_SNAP] = snap_names,
    },
    .help = { "every note played, moved into the key", "chromatic: every note as played",
              "nearest: halfway goes down" },
    .init = init,
    .handle_event = handle_event,
    .notes = notes,
    .visual = visual,
};
