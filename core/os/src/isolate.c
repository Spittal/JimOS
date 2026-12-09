/* The core's seam for isolated modules (jim/isolate.h, ADR 0019, E220-E224): which modules are isolated, their memory,
 * their calls made isolated (what they may write handed over in the call's exchange, copied back after), their
 * requests (post), what ends a dead one. The gates: gates.c. */
#include "jim/isolate.h"

#include "arena.h"
#include "log.h"
#include "jim/gfx.h"
#include "jim/hal.h"
#include "jim/os.h"
#include "jim/path.h"

#if defined(__bfin__)
#define MAIN_LOOP_DATA __attribute__((section(".sdram"))) /* main loop and the audio path's isolated calls: SDRAM */
#else
#define MAIN_LOOP_DATA
#endif

#define POSTS 16u        /* requests a call may make (config.post), as the core's own queue a context */
#define TEXT 64u         /* show()'s text, at most */
#define PATH_WORDS 512u  /* jim_path_begin(p, 0, 0)'s words for an isolated module (the core's own are 1024) */
#define SMALL_HOME 4096u /* a home in a 4 KB page if this many places' states fit */
#define PLACES_HINT 4u

#define LOG_LINES 2u /* log lines a call may write (ADR 0020's log service: config.log), more dropped */

typedef struct {
    uint32_t count;
    jim_action a[POSTS];
    uint32_t lines; /* config.log's lines, written by the module in its user mode: read back bounded */
    struct {
        uint32_t level;
        char text[JIM_LOG_LINE_MAX + 1u];
    } line[LOG_LINES];
} post_queue;

typedef struct {
    const jim_module *m;
    void *domain;
    uint8_t *home, *bulk;
    uint32_t home_bytes, bulk_bytes;
    const uint8_t *block;
    uint32_t block_bytes;
    jim_arena states, bulks;
    volatile uint8_t dead;
    uint8_t reported, closing, open;
    jim_isolate_end end;
    uint32_t calls, gates, cycles;
    char id[65], name[JIM_NAME_MAX + 1u];
} rec_t;

static const jim_isolation_ops *ops;
static rec_t recs[JIM_ISOLATED_MAX] MAIN_LOOP_DATA;
static const jim_module *volatile by_module[JIM_ISOLATED_MAX]; /* recs[i].m while open: the audio path's lookup */
volatile uint32_t jim_isolated_count;
static int (*real_post)(const void *self, const jim_action *a);
static post_queue *volatile queue_now; /* the queue of the call being made (iso_post's, in the module's user mode) */
static const jim_module *volatile who_now; /* whose call it is (the core's: its log lines are that module's) */
static int16_t *path_words;            /* jim_path_begin(p, 0, 0)'s for an isolated module: the main exchange's end */
#if !defined(__bfin__)
static _Alignas(32) uint8_t host_exchange[2][4096]; /* without ops: the copies made as on the unit, so they're tested */
#endif

JIM_COLD void jim_os_isolation(const jim_isolation_ops *o)
{
    ops = o;
    path_words = 0;
}

int jim_isolate_active(void)
{
    return ops != 0;
}


static rec_t *find(const jim_module *m)
{
    for (unsigned i = 0; i < JIM_ISOLATED_MAX; i++) {
        if (by_module[i] == m && m) {
            return &recs[i];
        }
    }
    return 0;
}

int jim_isolate_readable(const void *p, uint32_t bytes)
{
    return !ops || !ops->readable || ops->readable(p, bytes);
}

int jim_isolate_is(const jim_module *m)
{
    return find(m) != 0;
}

int jim_isolate_has_memory(const jim_module *m)
{
    return ops && find(m);
}

/* ---- the exchange ---- */

typedef struct {
    uint8_t *base;
    uint32_t bytes;
    int audio;
    post_queue *queue, *was;
    const jim_module *was_who;
} exchange_t;

/* The exchange of a call made now. `audio`: whether the caller is the audio path, for the host (no ops), which has
 * no interrupt: one thread, the two exchanges never in use at once. */
static exchange_t begin(int audio)
{
    exchange_t x;
    x.audio = 0;
    x.bytes = 0;
    x.base = ops ? ops->exchange(&x.bytes, &x.audio) : 0;
#if !defined(__bfin__)
    if (!ops) { /* the copies made as on the unit, so they're tested */
        x.audio = audio;
        x.base = host_exchange[audio ? 0 : 1];
        x.bytes = 4096u - 1536u;
    }
#else
    (void)audio;
#endif
    x.queue = (post_queue *)x.base;
    x.queue->count = 0;
    x.queue->lines = 0;
    x.was = queue_now;
    x.was_who = who_now;
    who_now = 0;
    queue_now = x.queue;
    return x;
}

/* The call's requests, to the core's own queue (the reducer decides, as for any module), as `self` asked. */
static void end(exchange_t *x, const void *self)
{
    queue_now = x->was;
    const jim_module *who = who_now;
    who_now = x->was_who;
    uint32_t n = x->queue->count;
    n = n < POSTS ? n : POSTS;
    for (uint32_t i = 0; i < n && real_post; i++) {
        const jim_action a = x->queue->a[i];
        (void)real_post(self, &a);
    }
    /* ADR 0020: its log lines, each ended within its slot (the module wrote them), as the module whose call it was */
    n = x->queue->lines;
    n = n < LOG_LINES ? n : LOG_LINES;
    for (uint32_t i = 0; i < n && who; i++) {
        x->queue->line[i].text[JIM_LOG_LINE_MAX] = 0;
        (void)jim_log_from(who, x->queue->line[i].level, x->queue->line[i].text);
    }
}

#define AFTER_QUEUE ((sizeof(post_queue) + 31u) & ~31u)

static void copy_words(void *to, const void *from, uint32_t words)
{
    uint32_t *t = to;
    const uint32_t *f = from;
    for (uint32_t i = 0; i < words; i++) {
        t[i] = f[i];
    }
}

static void copy_bytes(void *to, const void *from, uint32_t bytes)
{
    uint8_t *t = to;
    const uint8_t *f = from;
    for (uint32_t i = 0; i < bytes; i++) {
        t[i] = f[i];
    }
}

/* config.post for an isolated module: in its user mode, into the call's queue. `self` is the core's to know: the state
 * the call was made with. */
static int iso_post(const void *self, const jim_action *action)
{
    (void)self;
    post_queue *q = queue_now;
    if (!q) {
        return -1;
    }
    const uint32_t n = q->count;
    if (n >= POSTS) {
        return -1;
    }
    q->a[n] = *action;
    q->count = n + 1u;
    return 0;
}

/* config.log's write for an isolated module (ADR 0020): in its user mode, the line into the call's queue; the core
 * writes it out after the call (end), as the module whose call it was, whatever table it passed. */
static int iso_log(const jim_log_service *log, uint32_t level, const char *text)
{
    (void)log;
    post_queue *q = queue_now;
    if (!q || q->lines >= LOG_LINES) {
        return -1;
    }
    char *to = q->line[q->lines].text;
    uint32_t i = 0;
    for (; text && text[i] && i < JIM_LOG_LINE_MAX; i++) {
        to[i] = text[i];
    }
    to[i] = 0;
    q->line[q->lines].level = level;
    q->lines++;
    return 0;
}

static const jim_log_service iso_log_service = { iso_log };

JIM_COLD void jim_isolate_config(const jim_module *m, jim_module_config *config)
{
    if (!find(m)) {
        return;
    }
    if (config->post != iso_post) {
        real_post = config->post;
    }
    config->post = iso_post;
    config->idle_scratch = config->audio_scratch = 0; /* the core's L1: not its to write */
    config->idle_scratch_bytes = config->audio_scratch_bytes = 0;
    config->samples = 0; /* the library reads storage: a service it may not have yet */
    config->installed = 0;
    config->installed_count = 0;
    if (config->log) {
        config->log = &iso_log_service; /* ADR 0020: through the call's queue */
    }
}

/* ---- the calls ---- */

typedef uint32_t (*direct6)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t);

/* fn(args) for `r`, begun: its status and how it ended (or asked a service). */
static uint32_t start(rec_t *r, const void *fn, const uintptr_t *args, uint32_t n, int audio, jim_isolate_end *e)
{
    r->calls++;
    who_now = r->m; /* ADR 0020: the call's log lines are its */
    if (!ops) { /* nothing to isolate it with (the simulator): called directly */
        uintptr_t a[6] = { 0 };
        for (uint32_t i = 0; i < n && i < 6u; i++) {
            a[i] = args[i];
        }
        const direct6 direct = (direct6)(uintptr_t)fn;
        e->ret = direct(a[0], a[1], a[2], a[3], a[4], a[5]);
        e->elapsed = e->gates = e->levels = e->context = 0;
        return e->status = JIM_ISOLATE_RETURNED;
    }
    uint32_t a[6];
    for (uint32_t i = 0; i < n && i < 6u; i++) {
        a[i] = (uint32_t)args[i];
    }
    return ops->call(r->domain, fn, a, n, audio ? JIM_ISOLATE_BUDGET_AUDIO : JIM_ISOLATE_BUDGET_MAIN, e);
}

/* 0 and *ret, or -1: it ended otherwise and is dead from now on (the main loop names and unloads it). */
static int ended(rec_t *r, uint32_t status, const jim_isolate_end *e, uint32_t *ret)
{
    r->gates += e->gates;
    r->cycles += e->elapsed;
    if (status != JIM_ISOLATE_RETURNED) {
        r->end = *e;
        r->end.status = status;
        r->dead = 1;
        return -1;
    }
    if (ret) {
        *ret = e->ret;
    }
    return 0;
}

/* A call that may not ask a service (all but drawing: a gate refused ends it). 0 and *ret, or -1 (dead: now or
 * before). Kept apart from run_served so the stack's worst case sees the audio path never reach a gate. */
static int run(rec_t *r, const void *fn, const uintptr_t *args, uint32_t n, int audio, uint32_t *ret)
{
    if (r->dead || !fn) {
        return -1;
    }
    jim_isolate_end e;
    uint32_t status = start(r, fn, args, n, audio, &e);
    if (status == JIM_ISOLATE_SERVICE) {
        status = ops->resume(0, 0, &e);
    }
    return ended(r, status, &e, ret);
}

/* A drawing call (draw, visual: the main loop's): its gates served (gates.c) until it ends. */
static int run_served(rec_t *r, const void *fn, const uintptr_t *args, uint32_t n)
{
    if (r->dead || !fn) {
        return -1;
    }
    jim_isolate_end e;
    uint32_t status = start(r, fn, args, n, 0, &e);
    while (status == JIM_ISOLATE_SERVICE) {
        uint32_t index = 0, value = 0;
        const uint32_t *gate = ops->service(&index);
        const int ok = jim_isolate_gate(index, gate, &value) == 0;
        status = ops->resume(value, ok, &e);
    }
    return ended(r, status, &e, 0);
}

#define FN(f) ((const void *)(uintptr_t)(f))
#define P(x) ((uintptr_t)(x))

void jim_isolated_process(const jim_module *m, void *state, const q31 *in_l, const q31 *in_r, q31 *out_l, q31 *out_r,
                          uint32_t frames)
{
    rec_t *r = find(m);
    exchange_t x = begin(1);
    const uint32_t room = (x.bytes - AFTER_QUEUE) / (2u * sizeof(q31));
    q31 *xl = (q31 *)(x.base + AFTER_QUEUE);
    for (uint32_t done = 0; done < frames;) {
        const uint32_t n = frames - done < room ? frames - done : room;
        q31 *xr = xl + n;
        const q31 *il = in_l ? in_l + done : 0, *ir = in_r ? in_r + done : 0;
        if (il && il == out_l + done) { /* in place: its input copied in too */
            copy_words(xl, il, n);
            il = xl;
        }
        if (ir && ir == out_r + done) {
            copy_words(xr, ir, n);
            ir = xr;
        }
        const uintptr_t a[6] = { P(state), P(il), P(ir), P(xl), P(xr), n };
        if (r && run(r, FN(m->process), a, 6, 1, 0) == 0) {
            copy_words(out_l + done, xl, n);
            copy_words(out_r + done, xr, n);
        } else { /* dead: bypassed (an effect's input passed, a source silent) */
            for (uint32_t i = 0; i < n; i++) {
                out_l[done + i] = in_l ? in_l[done + i] : 0;
                out_r[done + i] = in_r ? in_r[done + i] : 0;
            }
        }
        done += n;
    }
    end(&x, state);
}

JIM_COLD void jim_isolated_init(const jim_module *m, void *state, const jim_module_config *config)
{
    rec_t *r = find(m);
    exchange_t x = begin(0);
    const uintptr_t a[2] = { P(state), P(config) };
    (void)(r ? run(r, FN(m->init), a, 2, x.audio, 0) : -1);
    end(&x, state);
}

void jim_isolated_event(const jim_module *m, void *state, const jim_event *event)
{
    rec_t *r = find(m);
    exchange_t x = begin(0);
    const uintptr_t a[2] = { P(state), P(event) };
    (void)(r ? run(r, FN(m->handle_event), a, 2, x.audio, 0) : -1);
    end(&x, state);
}

static void one(const jim_module *m, const void *fn, void *state)
{
    rec_t *r = find(m);
    exchange_t x = begin(0);
    const uintptr_t a[1] = { P(state) };
    (void)(r ? run(r, fn, a, 1, x.audio, 0) : -1);
    end(&x, state);
}

JIM_COLD void jim_isolated_idle(const jim_module *m, void *state)
{
    one(m, FN(m->idle), state);
}

JIM_COLD void jim_isolated_background(const jim_module *m, void *state)
{
    one(m, FN(m->background), state);
}

JIM_COLD void jim_isolated_draw(const jim_module *m, const void *state, const struct jim_canvas *c)
{
    rec_t *r = find(m);
    exchange_t x = begin(0);
    const uintptr_t a[2] = { P(state), P(c) };
    jim_isolate_gate_canvas(c);
    (void)(r ? run_served(r, FN(m->draw), a, 2) : -1);
    jim_isolate_gate_canvas(0);
    end(&x, state);
}

JIM_COLD void jim_isolated_visual(const jim_module *m, const void *state, const struct jim_canvas *c, int x0, int y0,
                                  int x1, int y1)
{
    rec_t *r = find(m);
    exchange_t x = begin(0);
    const uintptr_t a[6] = { P(state), P(c), (uintptr_t)(uint32_t)x0, (uintptr_t)(uint32_t)y0, (uintptr_t)(uint32_t)x1,
                             (uintptr_t)(uint32_t)y1 };
    jim_isolate_gate_canvas(c);
    (void)(r ? run_served(r, FN(m->visual), a, 6) : -1);
    jim_isolate_gate_canvas(0);
    end(&x, state);
}

JIM_COLD int jim_isolated_show(const jim_module *m, const void *state, uint32_t param, char *text, uint32_t max)
{
    rec_t *r = find(m);
    exchange_t x = begin(0);
    char *t = (char *)(x.base + AFTER_QUEUE);
    const uint32_t room = max < TEXT ? max : TEXT;
    if (room) {
        t[0] = 0;
    }
    const uintptr_t a[4] = { P(state), param, P(t), room };
    uint32_t v = (uint32_t)-2;
    if (!r || run(r, FN(m->show), a, 4, x.audio, &v) != 0) {
        v = (uint32_t)-2;
    }
    if (room && max) {
        copy_bytes(text, t, room);
        text[room - 1u] = 0;
    }
    end(&x, state);
    const int shown = (int)v;
    return shown < -2 ? -2 : shown > 1000 ? 1000 : shown;
}

JIM_COLD int jim_isolated_animating(const jim_module *m, const void *state)
{
    rec_t *r = find(m);
    exchange_t x = begin(0);
    const uintptr_t a[1] = { P(state) };
    uint32_t v = 0;
    if (!r || run(r, FN(m->animating), a, 1, x.audio, &v) != 0) {
        v = 0;
    }
    end(&x, state);
    return v != 0;
}

JIM_COLD uint32_t jim_isolated_save(const jim_module *m, const void *state, void *out, uint32_t max)
{
    rec_t *r = find(m);
    exchange_t x = begin(0);
    uint8_t *b = x.base + AFTER_QUEUE;
    const uint32_t cap = x.bytes - AFTER_QUEUE - (x.audio ? 0u : PATH_WORDS * 2u);
    const uint32_t room = max < cap ? max : cap;
    const uintptr_t a[3] = { P(state), P(b), room };
    uint32_t n = 0;
    if (!r || run(r, FN(m->save), a, 3, x.audio, &n) != 0 || n > room) {
        n = 0;
    }
    copy_bytes(out, b, n);
    end(&x, state);
    return n;
}

int jim_isolated_load(const jim_module *m, void *state, const void *in, uint32_t bytes, uint16_t version)
{
    rec_t *r = find(m);
    exchange_t x = begin(0);
    const uintptr_t a[4] = { P(state), P(in), bytes, version };
    uint32_t v = (uint32_t)-1;
    if (!r || run(r, FN(m->load), a, 4, x.audio, &v) != 0) {
        v = (uint32_t)-1;
    }
    end(&x, state);
    return (int)v;
}

uint32_t jim_isolated_word(const jim_module *m, const void *fn, const void *state)
{
    rec_t *r = find(m);
    exchange_t x = begin(0);
    const uintptr_t a[1] = { P(state) };
    uint32_t v = 0;
    if (!r || run(r, fn, a, 1, x.audio, &v) != 0) {
        v = 0;
    }
    end(&x, state);
    return v;
}

JIM_COLD uint32_t jim_isolated_setting(const jim_module *m, const void *state, uint32_t index)
{
    rec_t *r = find(m);
    exchange_t x = begin(0);
    const uintptr_t a[2] = { P(state), index };
    uint32_t v = 0;
    if (!r || run(r, FN(m->setting), a, 2, x.audio, &v) != 0) {
        v = 0;
    }
    end(&x, state);
    return v;
}

uint32_t jim_isolated_notes(const jim_module *m, void *state, uint32_t frames, jim_event *out, uint32_t max)
{
    rec_t *r = find(m);
    exchange_t x = begin(1);
    jim_event *e = (jim_event *)(x.base + AFTER_QUEUE);
    const uint32_t cap = (x.bytes - AFTER_QUEUE) / sizeof(jim_event);
    const uint32_t room = max < cap ? max : cap;
    const uintptr_t a[4] = { P(state), frames, P(e), room };
    uint32_t n = 0;
    if (!r || run(r, FN(m->notes), a, 4, x.audio, &n) != 0 || n > room) {
        n = 0;
    }
    for (uint32_t i = 0; i < n; i++) {
        out[i] = e[i];
        out[i].frame = out[i].frame < frames ? out[i].frame : frames ? frames - 1u : 0u; /* inside the chunk */
    }
    end(&x, state);
    return n;
}

q15 jim_isolated_modulate(const jim_module *m, void *state, uint32_t frames)
{
    rec_t *r = find(m);
    exchange_t x = begin(1);
    const uintptr_t a[2] = { P(state), frames };
    uint32_t v = 0;
    if (!r || run(r, FN(m->modulate), a, 2, x.audio, &v) != 0) {
        v = 0;
    }
    end(&x, state);
    const int32_t s = (int32_t)(int16_t)(uint16_t)v;
    return (q15)(s < -Q15_MAX ? -Q15_MAX : s);
}

/* ---- what the core reads of a module, in supervisor mode: only its own memory ---- */

static int in_range(const void *p, uint32_t bytes, const void *lo, uint32_t span)
{
    const uintptr_t a = (uintptr_t)p, b = (uintptr_t)lo;
    return lo && a >= b && a - b <= span && bytes <= span - (uint32_t)(a - b);
}

static int mine(const rec_t *r, const void *p, uint32_t bytes)
{
    return in_range(p, bytes, r->block, r->block_bytes) || in_range(p, bytes, r->home, r->home_bytes) ||
           in_range(p, bytes, r->bulk, r->bulk_bytes);
}

/* A string of the module's own memory, ending within 128 bytes (null: allowed if `may_be_null`). */
static int mine_string(const rec_t *r, const char *s, int may_be_null)
{
    if (!s) {
        return may_be_null;
    }
    for (uint32_t i = 0; i < 128u; i++) {
        if (!mine(r, s + i, 1)) {
            return 0;
        }
        if (!s[i]) {
            return 1;
        }
    }
    return 0;
}

static int mine_fn(const rec_t *r, const void *fn)
{
    return !fn || in_range(fn, 2, r->block, r->block_bytes);
}

/* A list of strings (null-terminated, at most `most`), each the module's. */
static int mine_strings(const rec_t *r, const char *const *list, uint32_t most)
{
    if (!list) {
        return 1;
    }
    for (uint32_t i = 0; i < most; i++) {
        if (!mine(r, &list[i], sizeof list[i])) {
            return 0;
        }
        if (!list[i]) {
            return 1;
        }
        if (!mine_string(r, list[i], 0)) {
            return 0;
        }
    }
    return 0;
}

static int mine_controls(const rec_t *r, const jim_param_info *params, const char *const *taps, uint32_t taps_n,
                         const char *const *help, const jim_key_help *keys)
{
    if (params) {
        if (!mine(r, params, JIM_PARAM_COUNT * sizeof *params)) {
            return 0;
        }
        for (uint32_t p = 0; p < JIM_PARAM_COUNT; p++) {
            if (!mine_string(r, params[p].name, 1)) {
                return 0;
            }
        }
    }
    for (uint32_t t = 0; taps && t < taps_n; t++) {
        if (!mine(r, &taps[t], sizeof taps[t]) || !mine_string(r, taps[t], 1)) {
            return 0;
        }
    }
    for (uint32_t h = 0; help && h < JIM_HELP_LINES; h++) {
        if (!mine(r, &help[h], sizeof help[h]) || !mine_string(r, help[h], 1)) {
            return 0;
        }
    }
    for (uint32_t k = 0; keys; k++) {
        if (k >= 32u || !mine(r, &keys[k], sizeof keys[k])) {
            return 0;
        }
        if (!keys[k].text && !keys[k].shifted) {
            break;
        }
        if (!mine_string(r, keys[k].text, 1) || !mine_string(r, keys[k].shifted, 1)) {
            return 0;
        }
    }
    return 1;
}

/* Every pointer in the descriptor the core follows, in the module's block (it's read in supervisor mode). */
JIM_COLD static const char *descriptor_check(const rec_t *r)
{
    const jim_module *m = r->m;
    if (!mine(r, m, sizeof *m)) {
        return "its descriptor is outside its file";
    }
    if (!mine_string(r, m->id, 0) || !mine_string(r, m->name, 0)) {
        return "its id or name is outside its file";
    }
    if (!mine_controls(r, m->params, m->taps, JIM_TAP_COUNT, m->help, m->key_help)) {
        return "a name, help line or key's help is outside its file";
    }
    if (m->presets && !mine(r, m->presets, m->preset_count * sizeof *m->presets)) {
        return "its presets are outside its file";
    }
    for (uint32_t i = 0; m->presets && i < m->preset_count; i++) {
        if (!mine_string(r, m->presets[i].name, 0) ||
            (m->presets[i].state && !mine(r, m->presets[i].state, m->presets[i].state_bytes))) {
            return "a preset is outside its file";
        }
    }
    for (uint32_t p = 0; p < JIM_PARAM_COUNT; p++) {
        if (!mine_strings(r, m->choices[p], 64)) {
            return "a choice's name is outside its file";
        }
    }
    for (uint32_t s = 0; m->settings; s++) {
        if (s > JIM_SETTINGS_MAX || !mine(r, &m->settings[s], sizeof m->settings[s])) {
            return "its settings are outside its file";
        }
        if (!m->settings[s].name) {
            break;
        }
        if (!mine_string(r, m->settings[s].name, 0) || !mine_strings(r, m->settings[s].choices, 64)) {
            return "a setting is outside its file";
        }
    }
    const void *fns[] = { FN(m->init),       FN(m->handle_event),   FN(m->process),     FN(m->draw),
                          FN(m->animating),  FN(m->idle),           FN(m->save),        FN(m->load),
                          FN(m->bulk_used),  FN(m->notes),          FN(m->modulate),    FN(m->process_tracks),
                          FN(m->controls),   FN(m->background),     FN(m->bulk_recording), FN(m->bulk_wanted),
                          FN(m->setting),    FN(m->visual),         FN(m->show) };
    for (uint32_t i = 0; i < sizeof fns / sizeof fns[0]; i++) {
        if (!mine_fn(r, fns[i])) {
            return "a callback is outside its file";
        }
    }
    return 0;
}

JIM_COLD const jim_controls *jim_isolated_controls(const jim_module *m, const void *state)
{
    rec_t *r = find(m);
    exchange_t x = begin(0);
    const uintptr_t a[1] = { P(state) };
    uint32_t v = 0;
    if (!r || run(r, FN(m->controls), a, 1, x.audio, &v) != 0) {
        v = 0;
    }
    end(&x, state);
    const jim_controls *c = (const jim_controls *)(uintptr_t)v;
    if (c && r && mine(r, c, sizeof *c) &&
        mine_controls(r, c->params, c->taps, JIM_TAP_COUNT, c->help, c->key_help)) {
        return c;
    }
    return 0; /* null, or not its own: the descriptor's */
}

/* ---- the loader's ---- */

JIM_COLD const char *jim_isolate_unsupported(const jim_module *m)
{
    if (m->kind == JIM_MODULE_TAPE || m->kind == JIM_MODULE_MIXER || m->kind == JIM_MODULE_RECORDER) {
        return "the multitrack, the mixer and the recorder write the core's tracks";
    }
    if (m->kind == JIM_MODULE_UTILITY) {
        return "a utility's state is the core's";
    }
    if (m->flags & (JIM_FLAG_TRACKS | JIM_FLAG_ALBUM | JIM_FLAG_LIVE_LOAD)) {
        return "its flags (tracks, album, live load) are the core's";
    }
    if (m->process_tracks) {
        return "it writes tracks";
    }
    return 0;
}

static void clear(void *p, uint32_t bytes)
{
    uint8_t *b = p;
    for (uint32_t i = 0; i < bytes; i++) {
        b[i] = 0;
    }
}

JIM_COLD int jim_isolate_open(const jim_module *m, const void *block, uint32_t block_bytes, const char **why)
{
    const char *no = jim_isolate_unsupported(m);
    unsigned slot = JIM_ISOLATED_MAX;
    for (unsigned i = 0; i < JIM_ISOLATED_MAX && slot == JIM_ISOLATED_MAX && !no; i++) {
        slot = !recs[i].open ? i : JIM_ISOLATED_MAX;
    }
    if (!no && slot == JIM_ISOLATED_MAX) {
        no = "too many isolated modules";
    }
    rec_t *r = no ? 0 : &recs[slot];
    if (r) {
        clear(r, sizeof *r);
        r->m = m;
        r->block = block;
        r->block_bytes = block_bytes;
        jim_str_copy(r->id, (int)sizeof r->id, m->id);
        jim_str_copy(r->name, (int)sizeof r->name, m->name);
        no = block ? descriptor_check(r) : 0; /* a host library (the simulator): nothing to check it against */
    }
    if (r && !no && ops) {
        const uint32_t state = (m->state_size + 31u) & ~31u;
        const uint32_t home = state * PLACES_HINT <= SMALL_HOME ? SMALL_HOME : state * PLACES_HINT + 1024u;
        void *h = 0, *b = 0;
        uint32_t hb = 0, bb = 0;
        r->domain = ops->open(home, m->bulk_size, &h, &hb, &b, &bb);
        if (!r->domain) {
            no = "no room in the isolation arena";
        } else {
            r->home = h;
            r->home_bytes = hb;
            r->bulk = b;
            r->bulk_bytes = bb;
            const int bulk_inside = b && (uint8_t *)b >= (uint8_t *)h && (uint8_t *)b < (uint8_t *)h + hb;
            jim_arena_init(&r->states, h, bulk_inside ? (uint32_t)((uint8_t *)b - (uint8_t *)h) : hb);
            jim_arena_init(&r->bulks, b, bb);
        }
    }
    if (no) {
        if (why) {
            *why = no;
        }
        return -1;
    }
    r->open = 1;
    by_module[slot] = m;
    jim_isolated_count++;
    if (ops && !path_words) {
        uint32_t bytes = 0;
        int audio = 0;
        uint8_t *x = ops->exchange(&bytes, &audio); /* the main loop's: this is the main loop */
        path_words = (int16_t *)(x + bytes - PATH_WORDS * 2u);
    }
    return 0;
}

/* Its memory back once every state and bulk of it is free (a state freed late must never land in another module's
 * memory). */
JIM_COLD static void release(rec_t *r)
{
    if (r->closing && r->open && jim_arena_largest(&r->states) >= r->states.size &&
        jim_arena_largest(&r->bulks) >= r->bulks.size) {
        if (ops && r->domain) {
            ops->close(r->domain);
        }
        r->open = 0;
        r->closing = 0;
        r->m = 0;
    }
}

JIM_COLD void jim_isolate_close(const jim_module *m)
{
    rec_t *r = find(m);
    if (r && !r->closing) {
        r->closing = 1;
        r->dead = 1;
        for (unsigned i = 0; i < JIM_ISOLATED_MAX; i++) {
            if (by_module[i] == m) {
                by_module[i] = 0; /* never found again (its code may be another's soon): its memory waits for its states */
            }
        }
        jim_isolated_count--;
        release(r);
    }
}

JIM_COLD void *jim_isolate_state(const jim_module *m, uint32_t bytes, uint32_t align)
{
    rec_t *r = find(m);
    void *p = r && ops && !r->closing ? jim_arena_alloc(&r->states, bytes, align) : 0;
    if (p) {
        clear(p, (bytes + 31u) & ~31u);
    }
    return p;
}

JIM_COLD void *jim_isolate_bulk(const jim_module *m, uint32_t want, uint32_t *got)
{
    rec_t *r = find(m);
    *got = 0;
    if (!r || !ops || r->closing || !want) {
        return 0;
    }
    uint32_t n = want;
    const uint32_t largest = jim_arena_largest(&r->bulks);
    n = n < largest ? n : largest & ~31u;
    void *p = n ? jim_arena_alloc(&r->bulks, n, 32u) : 0;
    if (p) {
        clear(p, n);
        *got = n;
    }
    return p;
}

JIM_COLD int jim_isolate_free(void *p)
{
    if (!p) {
        return 0;
    }
    for (unsigned i = 0; i < JIM_ISOLATED_MAX; i++) {
        rec_t *r = &recs[i];
        if (!r->open) {
            continue;
        }
        if (jim_arena_owns(&r->states, p) || jim_arena_owns(&r->bulks, p)) {
            jim_arena_free(jim_arena_owns(&r->states, p) ? &r->states : &r->bulks, p);
            release(r);
            return 1;
        }
    }
    return 0;
}

/* ---- the variants an isolated module runs (isolated.def's JIM_SUBST) ---- */

void jim_isolated_jim_path_begin(struct jim_path *p, int16_t *words, int max_words)
{
#if !defined(__bfin__)
    static int16_t host_words[PATH_WORDS];
    if (!path_words) {
        path_words = host_words;
    }
#endif
    if (!words) {
        words = path_words;
        max_words = (int)PATH_WORDS;
    }
    jim_path_begin(p, words, max_words);
}

void jim_isolated_jim_path_scratch(void *cells, uint32_t bytes)
{
    (void)cells; /* the filler's cells are the core's to lend: an isolated module's request is ignored */
    (void)bytes;
}

/* ---- a dead module ---- */

JIM_COLD static const char *why(const jim_isolate_end *e)
{
    if (e->status == JIM_ISOLATE_OVERRUN) {
        return "took too long";
    }
    if (e->status == JIM_ISOLATE_REFUSED) {
        return "couldn't be run isolated";
    }
    if ((e->cause == 0x23u || e->cause == 0x26u) && e->addr >= 0xFFC00000u) {
        return "touched the hardware"; /* MMR space from user mode: 0x23 (PRM rev 2.2 p3-4) */
    }
    switch (e->cause) { /* EXCAUSE (Blackfin; PRM rev 2.2 Table 4-13) */
    case 0x0E: return "asked a service it may not have";
    case 0x21: return "undefined instruction";
    case 0x22: return "illegal instruction";
    case 0x23: return "wrote outside its memory";
    case 0x24: return "misaligned access";
    case 0x26: return "read outside its memory";
    case 0x2A: return "jumped to a bad address";
    case 0x2B: case 0x2C: return "ran outside its code";
    case 0x2E: return "touched the hardware";
    default: return "faulted";
    }
}

JIM_COLD void jim_isolate_describe(const jim_isolate_end *e, char *out, uint32_t max)
{
    char n[12];
    jim_str_copy(out, (int)max, why(e));
    if (e->status == JIM_ISOLATE_FAULT && e->cause != 0x2Eu && e->cause != 0x21u) {
        jim_str_append(out, (int)max, " (");
        jim_hex(n, e->addr, 8);
        jim_str_append(out, (int)max, n);
        jim_str_append(out, (int)max, ")");
    }
    jim_str_append(out, (int)max, " at ");
    jim_hex(n, e->pc, 8);
    jim_str_append(out, (int)max, n);
    if (e->levels || e->context) { /* where it was called from (IPEND), the context page it ran with */
        jim_str_append(out, (int)max, " [");
        jim_hex(n, e->levels, 4);
        jim_str_append(out, (int)max, n);
        jim_str_append(out, (int)max, " ");
        jim_hex(n, e->context, 8);
        jim_str_append(out, (int)max, n);
        jim_str_append(out, (int)max, "]");
    }
}

/* Main loop only; its texts off the stack (the main loop's worst case: docs/plans/audio-stack.md). */
static struct {
    char text[128], line[64], reason[64], id[65];
} said MAIN_LOOP_DATA;

JIM_COLD const char *jim_isolate_service(void)
{
    for (unsigned i = 0; i < JIM_ISOLATED_MAX; i++) {
        rec_t *r = &recs[i];
        if (!r->open || r->closing) {
            release(r);
            continue;
        }
        if (!r->dead || r->reported) {
            continue;
        }
        r->reported = 1;
        jim_isolate_describe(&r->end, said.reason, sizeof said.reason);
        jim_str_copy(said.text, sizeof said.text, r->name);
        jim_str_append(said.text, sizeof said.text, " stopped: ");
        jim_str_append(said.text, sizeof said.text, said.reason);
        jim_hal_log(JIM_LOG_ERROR, "isolate", said.text);
        jim_str_copy(said.line, sizeof said.line, r->name);
        jim_str_append(said.line, sizeof said.line, " stopped");
        const char *lines[3] = { said.line, said.reason, "unloaded; the rest plays on" };
        jim_os_module_stopped(lines, 3);
        jim_str_copy(said.id, sizeof said.id, r->id);
        return said.id; /* one a pass */
    }
    return 0;
}

JIM_COLD void jim_isolate_counts(const jim_module *m, uint32_t *calls, uint32_t *gates, uint32_t *cycles)
{
    rec_t *r = find(m);
    *calls = r ? r->calls : 0u;
    *gates = r ? r->gates : 0u;
    *cycles = r ? r->cycles : 0u;
    if (r) {
        r->calls = r->gates = r->cycles = 0;
    }
}
