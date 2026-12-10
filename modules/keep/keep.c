/*
 * keep: a level with a trim the unit remembers (E270): the example of the storage service (ADR 0020, section 2;
 * docs/modules.md, "storage"). Not in the default set: built as a module file, installed with
 * `jimos module install modules/keep` (its module.json declares "storage", so it has it).
 *
 * The level is an ordinary parameter: the host keeps it, with the sound. The trim (orange, 0-100) is the module's own:
 * an endless parameter it keeps itself, and saves in its own folder on the unit's storage (data/org.jimos.keep/trim,
 * a line of text: "75"), two seconds after the last turn. It reads it back the first time its main-loop work runs,
 * so the trim is the same in every sound and after a restart. On a unit without storage its storage service is null: it
 * works, and forgets.
 *
 * Storage is asked from background(), never process(). A request is answered JIM_ASKED: the core carries it out when
 * background() has returned, reading into or writing from this state, and the service's `done` counts up with its
 * `result`. An answer at once (a result that isn't JIM_ASKED) is handled the same way.
 */
#include "jim/engines/keep.h"

#include "jim/gfx.h"

#define TRIM_FILE "trim"
#define TRIM_MAX 100
#define SETTLE_S 2u /* seconds after the last turn before the trim is saved */

enum { IDLE, READING, WRITING };

typedef struct keep_state {
    const jim_log_service *log; /* the core's tables (not into this state): kept from init */
    const jim_storage_service *files;
    const jim_time_service *time;
    q15 level;
    uint8_t trim;      /* 0-100 */
    uint8_t loaded;    /* its file was asked for */
    uint8_t dirty;     /* turned since it was saved */
    uint8_t waiting;   /* READING or WRITING: asked, the answer comes after the callback */
    uint32_t seen;     /* the storage's `done` when it was asked */
    uint32_t turned_s; /* when it was last turned (the time since start) */
    char file[8];      /* the file's bytes, read or to write */
} keep_state;

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    keep_state *s = state;
    s->log = config->log;
    s->files = config->storage;
    s->time = config->time;
    s->level = jim_engine_keep.params[KEEP_PARAM_LEVEL].initial;
    s->trim = TRIM_MAX;
    if (!s->files) {
        jim_log(s->log, JIM_LOG_INFO, "no storage here: the trim isn't kept");
    }
}

static void handle_event(void *state, const jim_event *event)
{
    keep_state *s = state;
    if (event->type == JIM_EVENT_PARAM && event->param == KEEP_PARAM_LEVEL) {
        s->level = event->value < 0 ? 0 : event->value;
    } else if (event->type == JIM_EVENT_TURN && event->param == KEEP_PARAM_TRIM) {
        const int32_t t = (int32_t)s->trim + event->value;
        s->trim = (uint8_t)(t < 0 ? 0 : t > TRIM_MAX ? TRIM_MAX : t);
        s->dirty = 1;
        s->turned_s = s->time ? s->time->state->uptime_s : 0u;
    }
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *out_left, q31 *out_right,
                    uint32_t frames)
{
    const keep_state *s = state;
    const q15 gain = (q15)((int32_t)s->level * s->trim / TRIM_MAX);
    for (uint32_t n = 0; n < frames; n++) { /* in place or not: each frame read before written */
        out_left[n] = gain == Q15_MAX ? (in_left ? in_left[n] : 0) : q31_mul_q15(in_left ? in_left[n] : 0, gain);
        out_right[n] = gain == Q15_MAX ? (in_right ? in_right[n] : 0) : q31_mul_q15(in_right ? in_right[n] : 0, gain);
    }
}

/* The file's text ("75\n") as a trim, or -1: not one. */
static JIM_COLD int trim_of(const char *text, int32_t bytes)
{
    int32_t v = 0, digits = 0;
    for (; digits < bytes && digits < 3 && text[digits] >= '0' && text[digits] <= '9'; digits++) {
        v = v * 10 + (text[digits] - '0');
    }
    return digits && v <= TRIM_MAX ? (int)v : -1;
}

/* How a request went: `result` as the service answers it. */
static JIM_COLD void answered(keep_state *s, int what, int32_t result)
{
    s->waiting = IDLE;
    if (what == READING) {
        const int trim = result > 0 ? trim_of(s->file, result) : -1;
        if (result == JIM_STORAGE_NOT_READY) {
            s->loaded = 0; /* the storage is still mounting: asked again at the next pass */
        } else if (trim >= 0 && !s->dirty) {
            s->trim = (uint8_t)trim;
            jim_log(s->log, JIM_LOG_INFO, "the trim read from its file");
        } else if (result == JIM_STORAGE_NO_FILE) {
            jim_log(s->log, JIM_LOG_INFO, "no trim kept yet");
        }
    } else if (result == 0) {
        jim_log(s->log, JIM_LOG_INFO, "the trim saved");
    } else if (result == JIM_STORAGE_NOT_READY) {
        s->dirty = 1; /* again later */
    } else {
        jim_log(s->log, JIM_LOG_WARN, "the trim couldn't be saved");
    }
}

/* A request made: answered now (a module with privileges), or after this callback (isolated: JIM_ASKED). */
static JIM_COLD void asked(keep_state *s, int what, uint32_t done_before, int32_t result)
{
    if (result == JIM_ASKED) {
        s->waiting = (uint8_t)what;
        s->seen = done_before;
    } else if (result == JIM_STORAGE_NOT_NOW) {
        s->loaded = what == READING ? 0 : s->loaded; /* not from here: the next pass asks again */
        s->dirty = what == WRITING ? 1 : s->dirty;
    } else {
        answered(s, what, result);
    }
}

/* Every main-loop pass: the trim read once, and saved once it has settled. */
static JIM_COLD void background(void *state)
{
    keep_state *s = state;
    const jim_storage_service *files = s->files;
    if (!files) {
        return;
    }
    const uint32_t done = files->state->done;
    if (s->waiting) {
        if (done == s->seen) {
            return;
        }
        answered(s, s->waiting, files->state->result);
    }
    if (!s->loaded) {
        s->loaded = 1;
        asked(s, READING, done, jim_storage_read(files, TRIM_FILE, 0, s->file, sizeof s->file));
    } else if (s->dirty && (!s->time || s->time->state->uptime_s - s->turned_s >= SETTLE_S)) {
        s->dirty = 0;
        char number[12];
        jim_decimal(number, s->trim);
        jim_str_copy(s->file, (int)sizeof s->file, number);
        jim_str_append(s->file, (int)sizeof s->file, "\n");
        uint32_t bytes = 0;
        while (s->file[bytes]) {
            bytes++;
        }
        asked(s, WRITING, done, jim_storage_write(files, TRIM_FILE, s->file, bytes));
    }
}

/* The trim in words and as a gauge; the level the host's way. */
static JIM_COLD int show(const void *state, uint32_t param, char *text, uint32_t max)
{
    const keep_state *s = state;
    if (param != KEEP_PARAM_TRIM || max < 8u) {
        return -2;
    }
    char number[12];
    jim_decimal(number, s->trim);
    jim_str_copy(text, (int)max, number);
    return s->trim * 10;
}

const jim_module jim_engine_keep = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_EFFECT,
    .listed = { KEEP_PARAM_LEVEL + 1u, 0, 0 }, /* the effects list shows its level, on blue */
    .id = "org.jimos.keep",
    .name = "keep",
    .state_size = sizeof(keep_state),
    .state_align = _Alignof(keep_state),
    .endless = 1u << KEEP_PARAM_TRIM,
    .params = {
        [KEEP_PARAM_LEVEL] = { "level", Q15_MAX },
        [1] = { "-", 0 },
        [2] = { "-", 0 },
        [KEEP_PARAM_TRIM] = { "trim", 0 },
    },
    .help = { "the trim is kept on the unit, in the module's own file" },
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .background = background,
    .show = show,
};
