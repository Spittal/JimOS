/*
 * The library (ADR 0009; docs/plans/m5-sampler.md, step 3; E139): an input module that browses the sample library,
 * every audio file on the drive by folder, and plays the chosen sample into the input channel.
 *
 *   browsing  the top lists the folders holding audio; an orange click enters one, a blue click goes back. Orange
 *             scrolls (endless). Main-loop code (idle) asks the library for the rows around the cursor and, when the
 *             cursor rests on another sample, loads it into bulk (config->samples: storage, never from the audio
 *             path; a 64 KB piece a call, "loading" meanwhile) and plays it from the start: scrolling auditions
 *   playing   the shared reader (jim/dsp/sample.h), once or looped, at a pitch (green) and a level (blue), the same in
 *             both channels; it rises over its first 64 frames and fades over a once-played sample's last 64, so it
 *             never clicks. The live input (in_*) is not heard: the library is the input
 *   handing   process() never reads bulk while idle() writes it: idle() stops playback first (`ready` 0), writes, then
 *             sets `ready` (a volatile handshake, as a ring's: E90's rule for idle and process)
 */
#include "jim/engines/library.h"

#include "jim/dsp/sample.h"
#include "jim/gfx.h"
#include "jim/ui.h"

#define BULK_BYTES (((JIM_LIBRARY_CAPACITY + 1u) * 2u + 31u) & ~31u)
#define RAMP 64u
#define TICK 16u
#define ROWS 5       /* rows cached around the cursor, for the screen (the waveform below them) */
#define OVERVIEW 100 /* the loaded sample's peaks across the waveform preview (the owner, 2026-12-03) */
#define NAME_MAX 32u
#define VALUE_MAX 16u
#define PATH (JIM_SAMPLE_PATH_MAX + 1u)

typedef struct library {
    const jim_samples *samples;
    int (*post)(const void *self, const jim_action *action);
    int16_t *data;
    uint32_t capacity;
    /* the main loop's */
    char folder[PATH];                         /* the folder entered, "" the top (its folders) */
    int32_t count, selected, top_selected;     /* top_selected: the folder's row, to go back to */
    int32_t first_row;                         /* the cached rows' first index */
    char names[ROWS][NAME_MAX];
    char values[ROWS][VALUE_MAX]; /* a file's size and length, "86 kB 0.5 s" (the owner, 2026-12-03: sizes shown); a
                                   * folder's "": its arrow */
    uint8_t named;                /* rows cached */
    uint8_t indexing;             /* the drive still being walked, nothing listed yet */
    char loading[PATH];           /* the sample being read into bulk, a piece an idle() ("": none) */
    uint32_t load_at;             /* its bytes read so far */
    int32_t loading_id, loaded_id; /* their ids in the drive's index (JIM_ACTION_TAKE_SAMPLE) */
    char loaded[PATH];            /* the sample in bulk ("": none) */
    char loaded_name[NAME_MAX];
    /* set by handle_event (the audio path), acted on by idle() */
    volatile uint8_t go_in, go_back, want_request;
    /* shared: idle() writes length and the head, then sets ready; process() plays only while ready */
    volatile uint8_t ready, restart;
    uint8_t loop, pitch_dirty;
    int8_t pitch;
    uint32_t length;
    q31 level;
    jim_sample_play play;
    uint32_t played; /* frames since the start */
    q31 env;         /* 0 to 1 over the first 64 frames; back to 0 over a once-played sample's last 64 */
    uint8_t ended, fading;
    uint8_t overview[OVERVIEW]; /* the loaded sample's peak a column, 0-255 (idle(), main loop) */
} library;

static void start(library *s)
{
    jim_sample_play_start(&s->play, 0, (int32_t)s->length, 0, s->loop ? JIM_SAMPLE_LOOP : JIM_SAMPLE_ONCE, 0,
                          (int32_t)s->pitch * 100);
    s->played = 0;
    s->ended = 0;
    s->env = 0;
    s->fading = 0;
}

static void handle_event(void *state, const jim_event *e)
{
    library *s = state;
    switch (e->type) {
    case JIM_EVENT_PARAM:
        if (e->param == JIM_LIBRARY_LEVEL) {
            s->level = (q31)((uint32_t)e->value << 16);
        } else if (e->param == JIM_LIBRARY_LOOP) {
            s->loop = e->value >= Q15_MAX / 2 ? 1u : 0u;
            s->restart = 1;
        }
        break;
    case JIM_EVENT_TURN:
        if (e->param == JIM_LIBRARY_PITCH) {
            const int32_t p = s->pitch + e->value;
            s->pitch = (int8_t)(p < -12 ? -12 : p > 12 ? 12 : p);
            s->restart = 1;
        } else if (e->param == JIM_LIBRARY_PICK && s->count > 0) {
            const int32_t p = s->selected + e->value;
            s->selected = p < 0 ? 0 : p >= s->count ? s->count - 1 : p; /* idle() loads it */
        }
        break;
    case JIM_EVENT_TAP:
        if (e->param == 0u) { /* blue click: back to the folders */
            s->go_back = 1;
        } else if (e->param == 1u) { /* green click: play it again */
            s->restart = 1;
        } else if (e->param == 3u) { /* orange click: into a folder, or the sample into the sampler on screen */
            s->go_in = 1;
            s->want_request = 1;
        }
        break;
    case JIM_EVENT_STOP:
        s->ended = 1;
        break;
    default:
        break;
    }
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *left, q31 *right, uint32_t frames)
{
    (void)in_left; /* the library is the input: the live one isn't heard */
    (void)in_right;
    library *s = state;
    for (uint32_t n = 0; n < frames; n++) {
        left[n] = 0;
    }
    if (s->ready && s->restart) {
        s->restart = 0;
        start(s);
    }
    if (s->ready && !s->ended && s->length) {
        /* every 16 frames played: the envelope steps (up a quarter, or down a quarter near a once-played sample's
         * end), and the gain ramps to it over the next 16: block-size invariant, no division */
        jim_sample_head *h = &s->play.head;
        uint32_t n = 0;
        while (n < frames) {
            if ((s->played & (TICK - 1u)) == 0u) {
                const int32_t w = h->step_whole, speed = w >= 0 ? w + 1 : -w;
                if (s->fading || (!s->loop && jim_sample_play_left(&s->play) <= (int32_t)RAMP * speed)) {
                    s->fading = 1;
                    s->env = s->env > Q31_MAX / 4 ? s->env - Q31_MAX / 4 : 0;
                } else {
                    s->env = s->env < Q31_MAX - Q31_MAX / 4 ? s->env + Q31_MAX / 4 : Q31_MAX;
                }
                const q31 target = q31_mul_q31(s->env, s->level);
                h->gain_step = (target >> 4) - (h->gain >> 4);
            }
            uint32_t run = TICK - (s->played & (TICK - 1u));
            run = run < frames - n ? run : frames - n;
            if (!jim_sample_play_run(&s->play, s->data, left + n, run)) {
                s->ended = 1;
                break;
            }
            s->played += run;
            n += run;
        }
    }
    for (uint32_t n = 0; n < frames; n++) {
        right[n] = left[n];
    }
}

/* ---- the main loop ---- */

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    library *s = state;
    s->samples = config->samples;
    s->post = config->post;
    uint32_t capacity = config->bulk && config->bulk_bytes >= 4u ? config->bulk_bytes / 2u - 1u : 0u;
    s->capacity = capacity > JIM_LIBRARY_CAPACITY ? JIM_LIBRARY_CAPACITY : capacity;
    s->data = s->capacity ? (int16_t *)config->bulk : 0;
    s->first_row = -1;
    s->level = 0x7FFF0000;
}

/* A size: kB below 1 MB, else MB to a tenth. */
static JIM_COLD void size_text(char *out, int max, uint32_t bytes)
{
    char n[12];
    if (bytes < 1000000u) {
        jim_decimal(n, (int32_t)((bytes + 999u) / 1000u));
        jim_str_copy(out, max, n);
        jim_str_append(out, max, " kB");
        return;
    }
    const uint32_t tenths = (bytes + 50000u) / 100000u;
    jim_decimal(n, (int32_t)(tenths / 10u));
    jim_str_copy(out, max, n);
    jim_str_append(out, max, ".");
    n[0] = (char)('0' + tenths % 10u), n[1] = 0;
    jim_str_append(out, max, n);
    jim_str_append(out, max, " MB");
}

/* A file's row value: its size and its length in seconds to a tenth ("86 kB 0.5 s", "1.4 MB 12.0 s"). */
static JIM_COLD void file_value(char out[VALUE_MAX], uint32_t bytes, uint32_t frames)
{
    size_text(out, VALUE_MAX, bytes);
    const uint32_t tenths = (frames + JIM_SAMPLE_RATE / 20u) / (JIM_SAMPLE_RATE / 10u);
    char n[12];
    jim_str_append(out, VALUE_MAX, " ");
    jim_decimal(n, (int32_t)(tenths / 10u));
    jim_str_append(out, VALUE_MAX, n);
    jim_str_append(out, VALUE_MAX, ".");
    n[0] = (char)('0' + tenths % 10u), n[1] = 0;
    jim_str_append(out, VALUE_MAX, n);
    jim_str_append(out, VALUE_MAX, " s");
}

/* The sample in bulk now whole: its guard, its waveform's peaks, and it plays from the start. */
static JIM_COLD void loaded(library *s, int32_t got)
{
    s->length = got > 0 ? (uint32_t)got / 2u : 0u;
    s->data[s->length] = s->length ? s->data[s->length - 1u] : 0; /* the guard */
    for (uint32_t col = 0; col < OVERVIEW; col++) { /* its waveform: every 4th frame is plenty for a preview */
        const uint32_t f0 = col * s->length / OVERVIEW, f1 = (col + 1u) * s->length / OVERVIEW;
        int32_t most = 0;
        for (uint32_t f = f0; f < f1; f += 4u) {
            const int32_t a = s->data[f] < 0 ? -s->data[f] : s->data[f];
            most = a > most ? a : most;
        }
        s->overview[col] = (uint8_t)(most >> 7 > 255 ? 255 : most >> 7);
    }
    jim_str_copy(s->loaded, PATH, s->loading); /* (unreadable: length 0, not tried again until chosen again) */
    s->loaded_id = s->loading_id;
    s->loading[0] = 0;
    s->restart = 1;
    s->ready = 1; /* auditioned from the start */
}

/* The sample being loaded, a piece further (storage: milliseconds, so here, never in process). */
static JIM_COLD void load_piece(library *s)
{
    const uint32_t room = s->capacity * 2u - s->load_at;
    const uint32_t want = room < JIM_LIBRARY_PIECE ? room : JIM_LIBRARY_PIECE;
    const int32_t n = want ? s->samples->read(s->loading, s->load_at / 2u, s->data + s->load_at / 2u, want) : 0;
    if (n == -2) {
        return; /* the storage isn't ready: again next time */
    }
    if (n > 0) {
        s->load_at += (uint32_t)n;
    }
    if (n > 0 && (uint32_t)n == want && s->load_at < s->capacity * 2u) {
        return; /* more to come */
    }
    loaded(s, n < 0 && !s->load_at ? -1 : (int32_t)s->load_at);
}

/* The rows around the cursor, the folder entered or left, and the chosen sample into memory. */
static JIM_COLD void idle(void *state)
{
    library *s = state;
    if (!s->samples) {
        return;
    }
    jim_sample_entry e;
    if (s->go_back) {
        s->go_back = 0;
        if (s->folder[0]) {
            s->folder[0] = 0;
            s->selected = s->top_selected;
        }
    }
    if (s->go_in) {
        s->go_in = 0;
        if (!s->folder[0] && s->samples->entry("", (uint32_t)s->selected, &e) == 0 && e.folder) {
            jim_str_copy(s->folder, PATH, e.path);
            s->top_selected = s->selected;
            s->selected = 0;
            s->want_request = 0; /* the click opened it */
        }
    }
    if (s->want_request) { /* ADR 0012: asked for, by its id; the host loads it into the instrument on screen */
        s->want_request = 0;
        if (s->folder[0] && s->loaded[0] && s->length && s->post) {
            const jim_action a = { JIM_ACTION_TAKE_SAMPLE, 0, 0, s->loaded_id };
            s->post(s, &a);
        }
    }
    s->count = s->samples->count(s->folder);
    if (s->count < 0) { /* the folder went (the drive changed): back to the top */
        s->folder[0] = 0;
        s->selected = s->top_selected;
        s->count = s->samples->count("");
    }
    s->count = s->count < 0 ? 0 : s->count;
    s->indexing = s->samples->indexing && s->samples->indexing() ? 1u : 0u;
    if (s->selected >= s->count) {
        s->selected = s->count ? s->count - 1 : 0;
    }
    int32_t first = s->selected - ROWS / 2;
    first = first + ROWS > s->count ? s->count - ROWS : first;
    first = first < 0 ? 0 : first;
    s->first_row = first;
    s->named = 0;
    const char *want = 0;
    char want_path[PATH];
    int32_t want_id = -1;
    for (int32_t r = 0; r < ROWS && first + r < s->count; r++) {
        if (s->samples->entry(s->folder, (uint32_t)(first + r), &e) != 0) {
            break;
        }
        jim_str_copy(s->names[r], NAME_MAX, e.name);
        if (e.folder) {
            s->values[r][0] = 0; /* an arrow: it opens */
        } else {
            file_value(s->values[r], e.bytes, e.frames);
        }
        if (!e.folder && first + r == s->selected) {
            jim_str_copy(want_path, PATH, e.path);
            want = want_path;
            want_id = e.id;
            if (jim_str_equal(want, s->loaded)) {
                s->loaded_id = e.id; /* the drive walked again since it loaded: its id now */
            } else if (jim_str_equal(want, s->loading)) {
                s->loading_id = e.id;
            }
            if (!jim_str_equal(want, s->loaded) && !jim_str_equal(want, s->loading)) {
                jim_str_copy(s->loaded_name, NAME_MAX, e.name);
            }
        }
        s->named++;
    }
    if (want && s->data && !jim_str_equal(want, s->loaded) && !jim_str_equal(want, s->loading)) {
        s->ready = 0; /* process() stops reading bulk before it is written */
        s->loaded[0] = 0;
        jim_str_copy(s->loading, PATH, want);
        s->loading_id = want_id;
        s->load_at = 0;
    }
    if (s->loading[0] && s->data) {
        load_piece(s);
    }
}

static JIM_COLD int playing(const library *s)
{
    return s->ready && !s->ended && s->length;
}

/* Frames (and so idle() calls) while it plays, loads, or the drive is being walked. */
static JIM_COLD int animating(const void *state)
{
    const library *s = state;
    return playing(s) || s->loading[0] || s->indexing;
}

static JIM_COLD void draw(const void *state, const struct jim_canvas *canvas)
{
    const library *s = state;
    const jim_canvas *c = canvas;
    const jim_rect a = jim_ui_safe();
    jim_ui_note("library.folder", s->folder, a.x0, a.y0, 1, 1);
    if (!s->samples || s->count == 0) {
        static const jim_ui_hint none[] = { { 0, -1, 0, JIM_UI_KEY_NONE, "sample from synth or drum", 0 } };
        jim_ui_empty(c, s->indexing && s->samples ? "reading the drive" : "no samples", s->indexing ? 0 : none,
                     s->indexing ? 0 : 1);
        return;
    }
    jim_ui_row rows[ROWS];
    for (int r = 0; r < s->named; r++) {
        rows[r].name = s->names[r];
        rows[r].value = s->values[r]; /* loaded and playing: the waveform and its playhead below */
        rows[r].bars[0] = rows[r].bars[1] = rows[r].bars[2] = 0;
    }
    jim_ui_list(c, rows, s->named, s->selected - s->first_row);
    /* the loaded sample's waveform below the list, the playhead on it (the owner: previews where samples are used) */
    const int x0 = a.x0 + JIM_UI_MARGIN, x1 = a.x1 - JIM_UI_MARGIN, w = x1 - x0;
    const int top = a.y0 + 6 + ROWS * 15 + 4, bottom = a.y1 - JIM_UI_BAR_H - JIM_UI_ABOVE_BAR - 2;
    const int mid = (top + bottom) / 2, half = (bottom - top) / 2;
    if (!s->folder[0] || bottom - top < 8 || !jim_canvas_rows(c, top, bottom + 1)) {
        return;
    }
    if (s->loading[0]) {
        const char *text = "loading";
        jim_text(c, x0 + (w - jim_text_width(1, text)) / 2, mid - JIM_GLYPH_H / 2, 1, text, JIM_UI_DIM);
        jim_ui_note("library.waveform", "loading", x0, top, w, bottom - top);
        return;
    }
    if (!s->loaded[0] || !s->length) {
        return;
    }
    for (int x = x0; x < x1; x++) {
        const int h = s->overview[(unsigned)(x - x0) * OVERVIEW / (unsigned)w] * half / 255;
        jim_fill(c, x, mid - h, x + 1, mid + h + 1, JIM_UI_TEXT);
    }
    if (s->ready && !s->ended) {
        const uint32_t at = s->play.head.index < 0 ? 0u : (uint32_t)s->play.head.index;
        const int px = x0 + (int)(at * (uint32_t)w / s->length); /* 24 s x 300 px fits 32 bits */
        jim_fill(c, px, top, px + 1, bottom, jim_ui_encoder_colour(JIM_ENCODER_4));
    }
    jim_ui_note("library.waveform", s->loaded_name, x0, top, w, bottom - top);
}

/* ---- for the host, tests and tools ---- */

JIM_COLD int32_t jim_library_selected(const void *state)
{
    const library *s = state;
    return s->count > 0 ? s->selected : -1;
}

JIM_COLD const char *jim_library_folder(const void *state)
{
    return ((const library *)state)->folder;
}

JIM_COLD const char *jim_library_loaded(const void *state)
{
    return ((const library *)state)->loaded;
}

JIM_COLD uint32_t jim_library_length(const void *state)
{
    return ((const library *)state)->length;
}

JIM_COLD int jim_library_playing(const void *state)
{
    return playing(state);
}

static const char *const loop_choices[] = { "once", "loop", 0 };

const jim_module jim_engine_library = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_INPUT,
    .id = "org.jimos.library",
    .name = "library",
    .state_size = sizeof(library),
    .state_align = _Alignof(library),
    .bulk_size = BULK_BYTES,
    .endless = (1u << JIM_LIBRARY_PITCH) | (1u << JIM_LIBRARY_PICK),
    .params = { { "level", Q15_MAX }, { "pitch", 0 }, { "loop", 0 }, { "sample", 0 } },
    .taps = { "back", "play", 0, "to sampler" },
    .help = { "a sample plays into the input", "an orange click opens a folder", "every audio file on the drive" },
    .choices = { [JIM_LIBRARY_LOOP] = loop_choices },
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .draw = draw,
    .animating = animating,
    .idle = idle,
};
