/*
 * The recorder (docs/plans/m5-mix.md, ADR 0009): one recording of the master, after its effects, and its playback.
 * Kind JIM_MODULE_RECORDER, in the recorder slot, after the master's effects; on the COM key, as the OP-1's album is
 * (guide v2.2, 13.1, p. 39). The owner (ADR 0009): one simple recording, no sides.
 *
 * As the album: T1 records (over what was there), T2 plays, T3 stops; recording goes on whatever mode is on screen,
 * so record here, go to tape and play, come back and stop. Ours, where the guide is silent: blue and green move the
 * playhead (half a second and 10 ms a detent) when not recording, T3 again while stopped goes to the start, white
 * trims what is recorded, orange sets the playback's level. T4 names the album (E360): it asks the album service, and the
 * core's text entry opens over this page with the name in it; the name is the core's, kept beside the recording, and
 * shown here under the overview.
 *
 * The recording is in the module's bulk (the slow arena: SDRAM on the unit), interleaved stereo 16-bit frames,
 * rounded and saturated from Q31. Playback is added to the master after the capture point, so playing never records
 * into itself, and recording stops playback. The module never touches storage: the host writes the recording to
 * "recording.wav" when bulk_used() turns nonzero (it is 0 while recording), and fills bulk from it at start.
 *
 * Fixed point throughout; no 64-bit products, no division on the audio path (AGENTS.md).
 */
#include "jim/engines/recorder.h"

#include "jim/ui.h"

#define RATE JIM_SAMPLE_RATE
#define COLUMNS 256u            /* the overview: a peak per column across the whole memory */
#define GAIN_STEP 64            /* trim and level move at most this a frame (Q15): full scale in 512 frames */
#define COARSE (RATE / 2u)      /* blue: half a second a detent */
#define FINE (RATE / 100u)      /* green: 10 ms a detent */

enum { P_POSITION, P_FINE, P_TRIM, P_LEVEL };
enum { STOPPED, RECORDING, PLAYING };
enum { SAY_NONE, SAY_FULL, SAY_NO_MEMORY };

typedef struct {
    int16_t *buf;               /* the recording: left, right, left, ... */
    uint32_t capacity;          /* frames the memory holds */
    uint32_t length;            /* frames recorded */
    uint32_t pos;               /* the head, in frames */
    uint32_t mode;
    uint32_t say;
    q15 trim, level;            /* where white and orange are */
    int32_t trim_now, level_now; /* moving there */
    uint32_t per_column;        /* frames a column of the overview */
    uint32_t column, column_left; /* the column being recorded and the frames left in it */
    uint8_t overview[COLUMNS];  /* each column's peak, 0-128; kept in the saved state (M7) */
    uint32_t loaded;            /* the recording came from load() without an overview: none drawn */
    const jim_album_status *window; /* M7: the ring over a long recording (the album service's state), or null: what
                                     * fits */
    uint32_t most;              /* the longest recording: a ring's JIM_RECORDER_MAX_FRAMES, else the memory */
    const jim_album_service *album; /* E360: the album service (its name), or null */
    uint32_t name_asked;        /* T4 pressed: the name asked for from background() (the main loop's) */
} recorder_state;

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    recorder_state *s = state;
    s->buf = config && config->bulk ? config->bulk : 0;
    s->capacity = s->buf ? config->bulk_bytes / 4u : 0u;
    s->window = config && config->album ? config->album->state : 0;
    s->album = config ? config->album : 0;
    s->most = s->window && s->capacity ? JIM_RECORDER_MAX_FRAMES : s->capacity;
    s->per_column = s->most / COLUMNS + 1u;
    s->trim = s->level = Q15_MAX;
    s->trim_now = s->level_now = Q15_MAX;
    s->mode = STOPPED;
}

static void start_recording(recorder_state *s)
{
    if (!s->capacity) {
        s->say = SAY_NO_MEMORY;
        return;
    }
    s->mode = RECORDING;
    s->pos = s->length = 0;
    s->column = 0;
    s->column_left = s->per_column;
    s->say = SAY_NONE;
    s->loaded = 0;
    for (unsigned c = 0; c < COLUMNS; c++) {
        s->overview[c] = 0;
    }
}

static void handle_event(void *state, const jim_event *e)
{
    recorder_state *s = state;
    if (e->type == JIM_EVENT_KEY && e->velocity) {
        if (e->param == JIM_MKEY_T1 && s->mode != RECORDING) {
            start_recording(s);
        } else if (e->param == JIM_MKEY_T2 && s->mode != PLAYING) {
            s->mode = STOPPED; /* a recording ends where it is */
            if (s->pos >= s->length) {
                s->pos = 0;
            }
            s->mode = s->length ? PLAYING : STOPPED;
        } else if (e->param == JIM_MKEY_T3) {
            if (s->mode == STOPPED) {
                s->pos = 0; /* stop again: to the start */
            }
            s->mode = STOPPED;
        } else if (e->param == JIM_MKEY_T4 && s->album) {
            s->name_asked = 1; /* asked from the main loop (background) */
        }
    } else if (e->type == JIM_EVENT_TURN && s->mode != RECORDING) {
        const int32_t step = (int32_t)(e->param == P_POSITION ? COARSE : FINE) * e->value;
        const int32_t to = (int32_t)s->pos + step;
        s->pos = to < 0 ? 0u : (uint32_t)to > s->length ? s->length : (uint32_t)to;
    } else if (e->type == JIM_EVENT_PARAM) {
        if (e->param == P_TRIM) {
            s->trim = e->value;
        } else if (e->param == P_LEVEL) {
            s->level = e->value;
        }
    }
}

JIM_INLINE int32_t toward(int32_t now, int32_t target)
{
    return target > now + GAIN_STEP ? now + GAIN_STEP : target < now - GAIN_STEP ? now - GAIN_STEP : target;
}

/* Q31 to 16 bits, rounded to nearest, saturated. */
JIM_INLINE int16_t to16(q31 x)
{
    const int32_t v = ((x >> 15) + 1) >> 1;
    return (int16_t)(v > 32767 ? 32767 : v);
}

#if defined(__GNUC__) && !defined(__clang__)
#define HOT __attribute__((optimize("O2")))
#else
#define HOT
#endif

/* Records frames [i, frames) into the memory from the head, until the room runs out: before the memory's end (a ring:
 * its end, then on from its start), the longest recording, and a ring past what the host has saved. The frames
 * recorded; the gain and the overview's column in registers. */
static HOT uint32_t record_from(recorder_state *s, const q31 *in_left, const q31 *in_right, q31 *out_left,
                                q31 *out_right, uint32_t i, uint32_t frames)
{
    const uint32_t start = i;
    while (i < frames && s->pos < s->most) {
        const uint32_t at = s->window ? s->pos % s->capacity : s->pos;
        uint32_t room = s->capacity - at;
        if (s->window) {
            const uint32_t unsaved = s->pos - s->window->saved;
            const uint32_t free_frames = unsaved < s->capacity ? s->capacity - unsaved : 0u;
            room = room < free_frames ? room : free_frames;
        }
        const uint32_t to_most = s->most - s->pos;
        room = room < to_most ? room : to_most;
        const uint32_t n = frames - i < room ? frames - i : room;
        if (n == 0u) {
            break;
        }
        int16_t *restrict w = s->buf + 2u * at;
        int32_t trim = s->trim_now, peak = s->column < COLUMNS ? s->overview[s->column] : 0;
        uint32_t left = s->column_left;
        for (uint32_t k = 0; k < n; k++, i++) {
            const q31 l = in_left ? in_left[i] : 0, r = in_right ? in_right[i] : 0;
            trim = toward(trim, s->trim);
            const int16_t a = to16(trim == Q15_MAX ? l : q31_mul_q15(l, (q15)trim));
            const int16_t b = to16(trim == Q15_MAX ? r : q31_mul_q15(r, (q15)trim));
            w[2u * k] = a;
            w[2u * k + 1u] = b;
            const int32_t pa = a < 0 ? -(int32_t)a : a, pb = b < 0 ? -(int32_t)b : b;
            peak = pa > peak ? pa : peak;
            peak = pb > peak ? pb : peak;
            out_left[i] = l;
            out_right[i] = r;
            if (--left == 0u) { /* the column is done: its peak into the overview, the next begins */
                if (s->column < COLUMNS) {
                    s->overview[s->column] = (uint8_t)(peak >> 8);
                }
                s->column++;
                left = s->per_column;
                peak = 0;
            }
        }
        if (s->column < COLUMNS) {
            s->overview[s->column] = (uint8_t)(peak >> 8);
        }
        s->column_left = left;
        s->trim_now = trim;
        s->pos += n;
        s->length = s->pos;
        if (!s->window) {
            break; /* the memory is the recording: its end is the end */
        }
    }
    return i - start;
}

/* Plays frames [i, frames) from the head while it has them (a ring: those it holds, up to its end, then on from its
 * start). The frames played. */
static HOT uint32_t play_from(recorder_state *s, const q31 *in_left, const q31 *in_right, q31 *out_left,
                              q31 *out_right, uint32_t i, uint32_t frames)
{
    const uint32_t start = i;
    while (i < frames && s->pos < s->length) {
        const uint32_t at = s->window ? s->pos % s->capacity : s->pos;
        uint32_t left = s->length - s->pos;
        if (s->window) {
            const uint32_t first = s->window->first, end = s->window->end;
            const uint32_t held = s->pos < first || s->pos >= end ? 0u : end - s->pos;
            const uint32_t to_ring_end = s->capacity - at;
            left = left < held ? left : held;
            left = left < to_ring_end ? left : to_ring_end;
        }
        const uint32_t n = frames - i < left ? frames - i : left;
        if (n == 0u) {
            break; /* not in the ring yet: held */
        }
        const int16_t *restrict rd = s->buf + 2u * at;
        int32_t level = s->level_now;
        for (uint32_t k = 0; k < n; k++, i++) {
            const q31 l = in_left ? in_left[i] : 0, r = in_right ? in_right[i] : 0;
            level = toward(level, s->level);
            q31 pl = (q31)rd[2u * k] << 16, pr = (q31)rd[2u * k + 1u] << 16;
            if (level != Q15_MAX) {
                pl = q31_mul_q15(pl, (q15)level);
                pr = q31_mul_q15(pr, (q15)level);
            }
            out_left[i] = q31_add_sat(l, pl);
            out_right[i] = q31_add_sat(r, pr);
        }
        s->level_now = level;
        s->pos += n;
    }
    return i - start;
}

static HOT void process(void *state, const q31 *in_left, const q31 *in_right, q31 *out_left, q31 *out_right,
                        uint32_t frames)
{
    recorder_state *s = state;
    uint32_t i = 0;
    if (s->mode == RECORDING) {
        i = record_from(s, in_left, in_right, out_left, out_right, 0, frames);
        if (i < frames) { /* the end: memory, length, or saving behind */
            s->mode = STOPPED;
            s->say = SAY_FULL;
        }
    } else if (s->mode == PLAYING) {
        i = play_from(s, in_left, in_right, out_left, out_right, 0, frames);
        if (s->pos >= s->length) { /* its end */
            s->mode = STOPPED;
        }
    }
    for (; i < frames; i++) { /* stopped, or the rest after an end: the master passes */
        out_left[i] = in_left ? in_left[i] : 0;
        out_right[i] = in_right ? in_right[i] : 0;
    }
}

/* ---- off the audio path ---- */

static JIM_COLD uint32_t bulk_used(const void *state)
{
    const recorder_state *s = state;
    return s->mode == RECORDING ? 0u : s->length * 4u;
}

/* While recording, the bytes recorded so far (the audio path writes the frames, then moves `length` past them). */
static JIM_COLD uint32_t bulk_recording(const void *state)
{
    const recorder_state *s = state;
    return s->mode == RECORDING ? s->length * 4u : 0u;
}

/* E360: the album's name, asked for once T4 was pressed (the album service asks from the main loop only). */
static JIM_COLD void background(void *state)
{
    recorder_state *s = state;
    if (s->name_asked) {
        s->name_asked = 0;
        (void)jim_album_name(s->album);
    }
}

/* M7: the frame it plays next, for the host to bring into the ring ahead of it. */
static JIM_COLD uint32_t bulk_wanted(const void *state)
{
    return ((const recorder_state *)state)->pos;
}

/* What it keeps: the recording's length in frames, then (M7) its overview (the audio itself is the host's file). */
static JIM_COLD uint32_t save(const void *state, void *out, uint32_t max)
{
    const recorder_state *s = state;
    uint8_t *o = out;
    if (s->mode == RECORDING || max < 4u) {
        return 0;
    }
    for (unsigned k = 0; k < 4u; k++) {
        o[k] = (uint8_t)(s->length >> (8u * k));
    }
    if (max < 4u + COLUMNS || s->loaded) {
        return 4u;
    }
    for (unsigned c = 0; c < COLUMNS; c++) {
        o[4u + c] = s->overview[c];
    }
    return 4u + COLUMNS;
}

static JIM_COLD int load(void *state, const void *in, uint32_t bytes, uint16_t version)
{
    recorder_state *s = state;
    const uint8_t *b = in;
    if (version != JIM_RECORDER_STATE_SAVE || bytes < 4u) {
        return -1;
    }
    const uint32_t length = (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
    s->length = length > s->most ? s->most : length;
    s->pos = 0;
    s->mode = STOPPED;
    s->loaded = s->length != 0u && bytes < 4u + COLUMNS; /* without its overview (M7: kept with it now) */
    for (unsigned c = 0; c < COLUMNS; c++) {
        s->overview[c] = bytes >= 4u + COLUMNS ? b[4u + c] : 0u;
    }
    return 0;
}

static JIM_COLD void time_text(char *out, int max, uint32_t frames)
{
    char n[12];
    const uint32_t tenths = frames / (RATE / 10u), seconds = tenths / 10u;
    jim_decimal(out, (int32_t)(seconds / 60u));
    jim_str_append(out, max, ":");
    if (seconds % 60u < 10u) {
        jim_str_append(out, max, "0");
    }
    jim_decimal(n, (int32_t)(seconds % 60u));
    jim_str_append(out, max, n);
    jim_str_append(out, max, ".");
    jim_decimal(n, (int32_t)(tenths % 10u));
    jim_str_append(out, max, n);
}

static JIM_COLD void draw(const void *state, const struct jim_canvas *canvas)
{
    const recorder_state *s = state;
    const jim_canvas *c = canvas;
    const jim_rect a = jim_ui_safe();
    const int x0 = a.x0 + JIM_UI_MARGIN, x1 = a.x1 - JIM_UI_MARGIN, top = a.y0 + 6;
    char line[40], n[20];
    static const char *const modes[] = { "stop", "rec", "play" };
    const jim_rgb565 colour = s->mode == RECORDING ? JIM_RED : JIM_UI_TEXT;

    jim_text(c, x0, top, 2, modes[s->mode], colour);
    jim_ui_note("recorder.state", modes[s->mode], x0, top, 40, 14);
    time_text(line, sizeof line, s->pos);
    jim_text(c, x0 + 60, top, 2, line, colour);
    jim_ui_note("recorder.time", line, x0 + 60, top, 80, 14);
    time_text(n, sizeof n, s->length);
    jim_str_copy(line, sizeof line, "/ ");
    jim_str_append(line, sizeof line, n);
    jim_text(c, x0 + 60, top + 18, 1, line, JIM_UI_DIM);
    jim_ui_note("recorder.length", n, x0 + 60, top + 18, 60, JIM_GLYPH_H);
    time_text(n, sizeof n, s->capacity);
    jim_str_copy(line, sizeof line, "room ");
    jim_str_append(line, sizeof line, n);
    jim_text(c, x1 - jim_text_width(1, line), top + 18, 1, line, JIM_UI_DIM);
    jim_ui_note("recorder.capacity", n, x1 - jim_text_width(1, line), top + 18, 60, JIM_GLYPH_H);

    /* the overview: the whole memory across the screen, a peak per column, the head on it */
    const int oy = top + 40, oh = 50, mid = oy + oh / 2, w = x1 - x0;
    jim_frame(c, x0, oy, x1, oy + oh, JIM_UI_LINE);
    if (s->capacity) {
        const uint32_t per_px = s->capacity / (uint32_t)w + 1u; /* frames a pixel */
        const int recorded = (int)(s->length / per_px);
        for (int x = 0; x < recorded && x < w; x++) {
            const unsigned col = (unsigned)x * COLUMNS / (unsigned)w;
            const int h = s->loaded ? oh / 4 : s->overview[col] * (oh / 2 - 2) / 128;
            jim_fill(c, x0 + x, mid - h, x0 + x + 1, mid + h + 1, s->mode == RECORDING ? JIM_RED : JIM_ORANGE);
        }
        const int hx = x0 + (int)(s->pos / per_px);
        jim_fill(c, hx, oy - 2, hx + 1, oy + oh + 2, JIM_UI_TEXT);
    }
    /* E360: the album's name under it (the core's: the album service's), what went wrong at the right */
    const char *name = s->window ? s->window->name : "";
    if (name[0]) {
        jim_text(c, x0, oy + oh + 8, 2, name, JIM_UI_TEXT);
        jim_ui_note("recorder.name", name, x0, oy + oh + 8, jim_text_width(2, name), 2 * JIM_GLYPH_H);
    }
    static const char *const says[] = { "", "full", "no memory" };
    const int sx = x1 - jim_text_width(1, says[s->say]);
    if (s->say) {
        jim_text(c, sx, oy + oh + 8, 1, says[s->say], JIM_RED);
    }
    jim_ui_note("recorder.say", s->say ? says[s->say] : "none", sx, oy + oh + 8, 40, JIM_GLYPH_H);
}

static JIM_COLD int animating(const void *state)
{
    const recorder_state *s = state;
    return s->mode != STOPPED;
}

static const jim_key_help key_help[] = {
    { JIM_MKEY_T1, "record", 0 },
    { JIM_MKEY_T2, "play", 0 },
    { JIM_MKEY_T3, "stop", 0 },
    { JIM_MKEY_T4, "name", 0 },
    { 0, 0, 0 },
};

const jim_module jim_engine_recorder = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_RECORDER,
    .id = "org.jimos.recorder",
    .name = "recorder",
    .state_size = sizeof(recorder_state),
    .state_align = _Alignof(recorder_state),
    .bulk_size = JIM_RECORDER_BULK,
    .keys = JIM_MKEY_BIT(JIM_MKEY_T1) | JIM_MKEY_BIT(JIM_MKEY_T2) | JIM_MKEY_BIT(JIM_MKEY_T3) | JIM_MKEY_BIT(JIM_MKEY_T4),
    .endless = (1u << P_POSITION) | (1u << P_FINE),
    .params = {
        { "position", 0 },
        { "fine pos", 0 },
        { "rec trim", Q15_MAX },
        { "play level", Q15_MAX },
    },
    .help = { "records the master, after its effects", "records over the last recording", 0, 0 },
    .key_help = key_help,
    .state_version = JIM_RECORDER_STATE_SAVE,
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .draw = draw,
    .animating = animating,
    .background = background,
    .save = save,
    .load = load,
    .bulk_used = bulk_used,
    .bulk_recording = bulk_recording,
    .bulk_wanted = bulk_wanted,
};
