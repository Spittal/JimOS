/*
 * The recorder (issue #39, ADR 0009): one recording of the master, after its effects, and its playback.
 * Kind JIM_MODULE_RECORDER, in the recorder slot, after the master's effects; on the COM key, as the OP-1's album is
 * (guide v2.2, 13.1, p. 39). The owner (ADR 0009): one simple recording, no sides.
 *
 * As the album: T1 records (over what was there), T2 plays, T3 stops; recording goes on whatever mode is on screen,
 * so record here, go to tape and play, come back and stop. Ours, where the guide is silent: blue and green move the
 * playhead (half a second and 10 ms a detent) when not recording, T3 again while stopped goes to the start, white
 * trims what is recorded, orange sets the playback's level. T4 names the recording (E360, E362): it asks the album
 * service, and the core's text entry opens over this page with the name in it. The name is the recorder's (the owner,
 * 2026-12-11): the entry gives the name typed back, the recorder shows it under the overview and tells the core,
 * which writes it into the WAV. A new recording starts unnamed.
 *
 * The recording is in the module's bulk (the slow arena: SDRAM on the unit), interleaved stereo 16-bit frames,
 * rounded and saturated from Q31. Playback is added to the master after the capture point, so playing never records
 * into itself, and recording stops playback. The module never touches storage: the host writes the recording to
 * "recording.wav" when bulk_used() turns nonzero (it is 0 while recording). A recording is its WAV (the owner,
 * 2026-12-12): read back, its length and its name are the file's, given through the album service (frames, given;
 * name, named), and what save() wrote (the overview) comes back through load() when the file holds it. A WAV without
 * it (one copied in) plays the same, its overview empty.
 *
 * Fixed point throughout; no 64-bit products, no division on the audio path (AGENTS.md).
 */
#include "jim/engines/recorder.h"

#include "jim/ui.h"

#define RATE JIM_SAMPLE_RATE
#define COLUMNS 256u            /* the overview: a peak per column across the recording's span */
/* E364: the overview zooms to fit. A recording starts with 10 s across its columns (FIRST_PER_COLUMN frames each);
 * when it fills them, each pair merges into one (their peak) and a column takes twice the frames: the span doubles,
 * so the waveform always fills between half and all of the width. */
#define FIRST_PER_COLUMN (10u * RATE / COLUMNS)
#define GAIN_STEP 64            /* trim and level move at most this a frame (Q15): full scale in 512 frames */
#define COARSE (RATE / 2u)      /* blue: half a second a detent */
#define FINE (RATE / 100u)      /* green: 10 ms a detent */
#define DITHER_SEED 0x2545F491u /* issue #82: the dither's generator at each recording's start (to16_dithered) */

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
    uint32_t per_column;        /* frames a column of the overview (E364: doubles as the recording grows) */
    uint32_t column, column_left; /* the column being recorded and the frames left in it */
    uint8_t overview[COLUMNS];  /* each column's peak, 0-128; kept in the saved state (M7) */
    const jim_album_status *window; /* M7: the ring over a long recording (the album service's state), or null: what
                                     * fits */
    uint32_t most;              /* the longest recording: a ring's JIM_RECORDER_MAX_FRAMES, else the memory */
    const jim_album_service *album; /* E360: the album service (its name), or null */
    uint32_t name_asked;        /* T4 pressed: the name asked for from background() (the main loop's) */
    /* E362: the recording's name (the main loop's: background(), load(), draw()); the audio path only counts takes */
    char name[JIM_ALBUM_NAME_MAX + 1u];
    uint32_t named_seen;        /* the album service's `named` taken so far */
    uint32_t given_seen;        /* and its `given`: the lengths taken */
    uint32_t takes, takes_seen; /* recordings begun (the audio path's), and those background() has unnamed */
    uint32_t tell;              /* the name changed: to tell the core (background()) */
    uint32_t dither;            /* issue #82: the dither's generator, from DITHER_SEED at each recording */
} recorder_state;

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    recorder_state *s = state;
    s->buf = config && config->bulk ? config->bulk : 0;
    s->capacity = s->buf ? config->bulk_bytes / 4u : 0u;
    s->window = config && config->album ? config->album->state : 0;
    s->album = config ? config->album : 0;
    s->named_seen = s->window ? s->window->named : 0u; /* a name typed before this recorder isn't its */
    s->given_seen = s->window ? s->window->given : 0u; /* nor a length given before it */
    s->most = s->window && s->capacity ? JIM_RECORDER_MAX_FRAMES : s->capacity;
    s->per_column = FIRST_PER_COLUMN;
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
    s->per_column = FIRST_PER_COLUMN;
    s->column_left = s->per_column;
    s->say = SAY_NONE;
    s->takes++; /* E362: unnamed, by background() */
    s->dither = DITHER_SEED;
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

/* Issue #82: what is recorded is dithered to 16 bits, so a quiet passage's rounding error is a steady hiss, not
 * distortion that follows the sound. TPDF: two uniform values of 16 bits (the top halves of two steps of a linear
 * congruential generator, a 32-bit product), their sum less 65,535 added in Q31: -65,535 to 65,535, a triangle one
 * 16-bit step either way; then rounded and saturated. Left, then right, each frame; from DITHER_SEED at every
 * recording, so a recording is the same for the same sound. */
JIM_INLINE uint32_t dither_next(uint32_t *seed)
{
    *seed = *seed * 1664525u + 1013904223u;
    return *seed >> 16;
}
JIM_INLINE int16_t to16_dithered(q31 x, uint32_t *seed)
{
    const uint32_t u = dither_next(seed);
    const int32_t tpdf = (int32_t)(u + dither_next(seed)) - 65535;
    return to16(q31_add_sat(x, (q31)tpdf));
}

#if defined(__GNUC__) && !defined(__clang__)
#define HOT __attribute__((optimize("O2")))
#else
#define HOT
#endif

/* E364: the overview's columns merged in pairs (the louder of each), the span doubled; recording goes on at the
 * middle column. Once each 10 s, 20 s, 40 s... of a recording: 256 compares on the audio path. */
static HOT void zoom_out(recorder_state *s)
{
    for (unsigned c = 0; c < COLUMNS / 2u; c++) {
        const uint8_t a = s->overview[2u * c], b = s->overview[2u * c + 1u];
        s->overview[c] = a > b ? a : b;
    }
    for (unsigned c = COLUMNS / 2u; c < COLUMNS; c++) {
        s->overview[c] = 0;
    }
    s->column = COLUMNS / 2u;
    s->per_column *= 2u;
}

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
            const uint32_t saved = s->window->saved; /* E362: the last recording's until the core starts this one's */
            const uint32_t unsaved = saved > s->pos ? 0u : s->pos - saved;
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
        uint32_t seed = s->dither;
        uint32_t left = s->column_left;
        for (uint32_t k = 0; k < n; k++, i++) {
            const q31 l = in_left ? in_left[i] : 0, r = in_right ? in_right[i] : 0;
            trim = toward(trim, s->trim);
            const int16_t a = to16_dithered(trim == Q15_MAX ? l : q31_mul_q15(l, (q15)trim), &seed);
            const int16_t b = to16_dithered(trim == Q15_MAX ? r : q31_mul_q15(r, (q15)trim), &seed);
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
                if (s->column == COLUMNS) {
                    zoom_out(s); /* E364: every column full: half the columns, each twice the frames */
                }
                left = s->per_column;
                peak = 0;
            }
        }
        if (s->column < COLUMNS) {
            s->overview[s->column] = (uint8_t)(peak >> 8);
        }
        s->column_left = left;
        s->trim_now = trim;
        s->dither = seed;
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

/* A length given by the core (the album service's frames): a recording read back, or one the storage cut short. The
 * overview keeps its columns; when they span less than the length (no saved state came with it: 10 s), they merge
 * in pairs as a recording's do, until they do. */
static JIM_COLD void take_length(recorder_state *s, uint32_t frames)
{
    s->length = frames > s->most ? s->most : frames;
    if (s->pos > s->length) {
        s->pos = s->length;
    }
    while (s->per_column < s->length / COLUMNS + 1u) {
        for (unsigned c = 0; c < COLUMNS / 2u; c++) {
            const uint8_t a = s->overview[2u * c], b = s->overview[2u * c + 1u];
            s->overview[c] = a > b ? a : b;
        }
        for (unsigned c = COLUMNS / 2u; c < COLUMNS; c++) {
            s->overview[c] = 0;
        }
        s->per_column *= 2u;
    }
}

/* E360: the name's entry asked for once T4 was pressed (the album service asks from the main loop only). E362: a new
 * recording unnamed, a name typed in the entry (or a recording read back's) taken as the recording's, and the name
 * told to the core when it changed (for the WAV), until it is taken. A length the core gives taken, unless recording
 * (that recording replaces the one it is of). */
static JIM_COLD void background(void *state)
{
    recorder_state *s = state;
    if (s->window && s->window->given != s->given_seen) {
        s->given_seen = s->window->given;
        if (s->mode != RECORDING) {
            take_length(s, s->window->frames);
        }
    }
    if (s->name_asked) {
        s->name_asked = 0;
        (void)jim_album_name(s->album);
    }
    if (s->takes != s->takes_seen) {
        s->takes_seen = s->takes;
        s->name[0] = 0;
        s->tell = 1;
    }
    if (s->window && s->window->named != s->named_seen) {
        s->named_seen = s->window->named;
        jim_str_copy(s->name, (int)sizeof s->name, s->window->name);
        s->tell = 1;
    }
    if (s->tell && jim_album_tell(s->album, s->name) == 0) {
        s->tell = 0;
    }
}

/* M7: the frame it plays next, for the host to bring into the ring ahead of it. */
static JIM_COLD uint32_t bulk_wanted(const void *state)
{
    return ((const recorder_state *)state)->pos;
}

/* What it keeps (state version JIM_RECORDER_STATE_SAVE): the overview (a byte a column) and its zoom (frames a
 * column). The host keeps it inside the recording's file. The audio, the length and the name are that file's. */
#define SAVED_ZOOM COLUMNS
#define SAVED_BYTES (SAVED_ZOOM + 4u)

static JIM_COLD uint32_t save(const void *state, void *out, uint32_t max)
{
    const recorder_state *s = state;
    uint8_t *o = out;
    if (s->mode == RECORDING || max < SAVED_BYTES) {
        return 0;
    }
    for (unsigned c = 0; c < COLUMNS; c++) {
        o[c] = s->overview[c];
    }
    for (unsigned k = 0; k < 4u; k++) {
        o[SAVED_ZOOM + k] = (uint8_t)(s->per_column >> (8u * k));
    }
    return SAVED_BYTES;
}

static JIM_COLD int load(void *state, const void *in, uint32_t bytes, uint16_t version)
{
    recorder_state *s = state;
    const uint8_t *b = in;
    const uint32_t z = bytes == SAVED_BYTES ? (uint32_t)b[SAVED_ZOOM] | (uint32_t)b[SAVED_ZOOM + 1u] << 8 |
                                                  (uint32_t)b[SAVED_ZOOM + 2u] << 16 | (uint32_t)b[SAVED_ZOOM + 3u] << 24
                                            : 0u;
    /* its own version, whole, a zoom a recording can have; never over a recording being made */
    if (version != JIM_RECORDER_STATE_SAVE || !z || z > JIM_RECORDER_MAX_FRAMES || s->mode == RECORDING) {
        return -1;
    }
    for (unsigned c = 0; c < COLUMNS; c++) {
        s->overview[c] = b[c] > 128u ? 128u : b[c];
    }
    s->per_column = z;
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
    time_text(n, sizeof n, s->most); /* E364: the longest recording (a side), not the ring's memory */
    jim_str_copy(line, sizeof line, "room ");
    jim_str_append(line, sizeof line, n);
    jim_text(c, x1 - jim_text_width(1, line), top + 18, 1, line, JIM_UI_DIM);
    jim_ui_note("recorder.capacity", n, x1 - jim_text_width(1, line), top + 18, 60, JIM_GLYPH_H);

    /* the overview: the columns' span across the screen (E364: zoomed to fit the recording), a peak per column, the
     * head on it. E364: on the columns' own scale; it was the memory's, which with a ring (the album's, about 36 s)
     * put the head and the recorded part ten times further along than the columns drawn for them. */
    const int oy = top + 40, oh = 50, mid = oy + oh / 2, w = x1 - x0;
    jim_frame(c, x0, oy, x1, oy + oh, JIM_UI_LINE);
    if (s->most) {
        const uint32_t per_px = s->per_column * COLUMNS / (uint32_t)w + 1u; /* frames a pixel: the columns' span */
        const int recorded = (int)(s->length / per_px);
        for (int x = 0; x < recorded && x < w; x++) {
            const unsigned col = (unsigned)x * COLUMNS / (unsigned)w;
            const int h = s->overview[col] * (oh / 2 - 2) / 128;
            jim_fill(c, x0 + x, mid - h, x0 + x + 1, mid + h + 1, s->mode == RECORDING ? JIM_RED : JIM_ORANGE);
        }
        const int hx = x0 + (int)(s->pos / per_px);
        jim_fill(c, hx, oy - 2, hx + 1, oy + oh + 2, JIM_UI_TEXT);
    }
    /* E360, E362: the recording's name under it, what went wrong at the right */
    const char *name = s->name;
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
