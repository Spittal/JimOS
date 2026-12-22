/* The core's seam for isolated modules (jim/isolate.h, ADR 0019, E220-E224, E234): which modules are isolated, their
 * memory, their calls made isolated (what they may write handed over in the call's exchange, copied back after; a
 * drawing call's list in the draw window, checked after), their requests (the services'), what ends a dead one. */
#include "jim/isolate.h"
#include "jim/modfile.h"

#include "arena.h"
#include "log.h"
#include "services.h"
#include "jim/dsp/groove.h"
#include "state.h"
#include "jim/gfx.h"
#include "jim/gfx_work.h"
#include "jim/hal.h"
#include "jim/os.h"
#include "jim/ui.h"
#include "jim/ui_work.h"

#include "sdram.h"

#define POSTS 16u        /* requests a call may make (its services'), as the core's own queue a context */
#define TEXT 64u         /* show()'s text, at most */
#define LIST_WORDS 32768u /* a drawing call's list, at most (the unit's frame list's size: hal_op1.c) */

#define LOG_LINES 2u /* log lines a call may write (ADR 0020's log service: config.log), more dropped */

typedef struct {
    uint32_t count;
    jim_action a[POSTS];
    uint32_t lines; /* config.log's lines, written by the module in its user mode: read back bounded */
    struct {
        uint32_t level;
        char text[JIM_LOG_LINE_MAX + 1u];
    } line[LOG_LINES];
    uint16_t silent; /* a multitrack's silent tracks (the tracks service), a bit each */
} post_queue;

/* E270: the asks a main-loop call may make (services.h's jim_ask: storage, the sample library): the core carries them
 * out after the call. At the end of the main loop's exchange, which the call's buffers then stop short of. */
#define ASKS 2u
typedef struct {
    uint32_t count;
    jim_ask ask[ASKS];
} ask_queue;
#define ASK_BYTES ((sizeof(ask_queue) + 31u) & ~31u)

#define AFTER_QUEUE ((sizeof(post_queue) + 31u) & ~31u)

typedef struct {
    const jim_module *m;
    void *domain;
    const uint8_t *block;
    uint32_t block_bytes;
    struct { /* E252: its own memory, pages the platform gave (base null: none), each split among its states and bulks */
        uint8_t *base;
        uint32_t bytes;
        jim_arena a;
        jim_arena_block blocks[JIM_ARENA_BLOCKS];
    } page[JIM_ISOLATE_PAGES];
    void *statics; /* E254: its file's data and bss, in one of its pages from its load to its close */
    /* E285: the core's memory lent to it (its role's big share: the multitrack's tracks' memory, the album's ring): the
     * part it may write while its calls run, `lent_base` what the core allocated for it (jim_isolate_lend) */
    uint8_t *lent, *lent_base;
    uint32_t lent_bytes;
    volatile uint8_t dead;
    uint8_t reported, closing, open;
    uint8_t sends; /* E357: it was given the sends: its process() gets the buses lent in its exchange */
    uint8_t usb_out; /* issue #124: it was given the USB out: chosen, its process() gets the streams the same way */
    jim_isolate_end end;
    char id[65], name[JIM_NAME_MAX + 1u];
} rec_t;

static const jim_isolation_ops *ops;
static rec_t recs[JIM_ISOLATED_MAX] MAIN_LOOP_DATA;
static const jim_module *volatile by_module[JIM_ISOLATED_MAX]; /* recs[i].m while open: the audio path's lookup */
static volatile unsigned by_top; /* one past the highest slot of by_module in use: a search goes no further. Slots are
                                  * taken lowest first, so it is the number of modules isolated when none has gone */
static unsigned recs_top; /* one past the highest record open (one closing, its memory not yet back, is still open):
                           * the main loop's passes over the records go no further */
volatile uint32_t jim_isolated_count;
static post_queue *volatile queue_now; /* the queue of the call being made (jim_isolate_request's, in the module's
                                         * user mode) */
static const jim_module *volatile who_now; /* whose call it is (the core's: its log lines are that module's) */
/* E270: the main loop's call in progress has a queue of asks: `asks_now`, and `asks_of` the request queue of that
 * call (queue_now while it runs: the audio path's call preempting it has another, and so no asks). */
static ask_queue *volatile asks_now;
static post_queue *volatile asks_of;
static jim_ask ask_copy MAIN_LOOP_DATA; /* an ask as the core read it once (the module can't change it after) */
#if !defined(__bfin__)
static _Alignas(32) uint8_t host_exchange[2][4096]; /* without ops: the copies made as on the unit, so they're tested */
static _Alignas(32) uint8_t host_window[LIST_WORDS * 2u + 96u * 1024u]; /* and the draw window's */
#endif

JIM_COLD void jim_os_isolation(const jim_isolation_ops *o)
{
    ops = o;
}

int jim_isolate_active(void)
{
    return ops != 0;
}


/* E374: where a module was last found, by its descriptor's address: every isolated call looks its module up (twice:
 * JIM_MODULE_ISOLATED, then the call), and the search through by_module cost about 16 cycles a place passed. A guess
 * only: by_module says whether it is right, so a stale or shared entry costs the search and nothing else, and the
 * audio path's write between the main loop's read and its check is harmless (a byte, checked before it is used).
 * With room for 128 modules: a guess for each of 256 addresses' hashes (two modules in play seldom share one), and
 * the search, when a guess is wrong or the module isn't isolated, stops at by_top: it passes the slots in use, as
 * many as there are modules isolated, never the limit's 128. */
static volatile uint8_t found_at[256];
_Static_assert(JIM_ISOLATED_MAX <= 256, "found_at holds a slot in a byte");

static rec_t *find(const jim_module *m)
{
    const unsigned h = (unsigned)(((uintptr_t)m >> 5) ^ ((uintptr_t)m >> 11)) & 255u;
    const unsigned guess = found_at[h];
    if (guess < JIM_ISOLATED_MAX && by_module[guess] == m && m) {
        return &recs[guess];
    }
    const unsigned top = by_top;
    for (unsigned i = 0; i < top; i++) {
        if (by_module[i] == m && m) {
            found_at[h] = (uint8_t)i;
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

/* The exchange of a call `r` makes now (its windows put in first: E236, the core's writes here then land in them, not
 * in the arena's supervisor pages). `audio`: whether the caller is the audio path, for the host (no ops), which has
 * no interrupt: one thread, the two exchanges never in use at once. */
static exchange_t begin(const rec_t *r, int audio)
{
    exchange_t x;
    x.audio = 0;
    x.bytes = 0;
    x.base = ops ? ops->exchange(r ? r->domain : 0, &x.bytes, &x.audio) : 0;
#if !defined(__bfin__)
    if (!ops) { /* the copies made as on the unit, so they're tested */
        x.audio = audio;
        x.base = host_exchange[audio ? 0 : 1];
        x.bytes = audio ? 4096u - JIM_MODFILE_STACK_ISOLATED_AUDIO : 4096u; /* as the unit's exchanges (E331) */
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

/* E270: the asks of the main loop's call just ended, each copied once, its text ended, and handed to the services
 * (which check the module's capability, its pointers and the sizes). Only idle() and background() may ask (`one`):
 * the main loop calls those from its top, so the storage's work has the stack it needs; a call from deep inside the
 * core (init while a module is put, an event, a drawing) is answered JIM_STORAGE_NOT_NOW. */
__attribute__((noinline)) JIM_COLD static void asks_carried(const jim_module *who)
{
    ask_queue *q = asks_now;
    asks_now = 0;
    asks_of = 0;
    if (!q) {
        return;
    }
    uint32_t n = q->count;
    n = n < ASKS ? n : ASKS;
    for (uint32_t i = 0; i < n && who; i++) {
        ask_copy = q->ask[i];
        ask_copy.text[JIM_ASK_TEXT] = 0;
        jim_services_ask(who, &ask_copy);
    }
}

/* The call's requests, to the services (E257: every one is a service's; they check the module's capability and post
 * it to the core's own queue as that module's, where the reducer decides as for any module). */
static void end(exchange_t *x)
{
    queue_now = x->was;
    const jim_module *who = who_now;
    who_now = x->was_who;
    uint32_t n = x->queue->count;
    n = n < POSTS ? n : POSTS;
    for (uint32_t i = 0; i < n && jim_isolate_is(who); i++) { /* E268: only a module whose isolation is open */
        const jim_action a = x->queue->a[i];
        (void)jim_services_request(who, &a); /* ADR 0020: a service's request, if the module has its capability */
    }
    /* ADR 0020: its log lines, each ended within its slot (the module wrote them), as the module whose call it was */
    n = x->queue->lines;
    n = n < LOG_LINES ? n : LOG_LINES;
    for (uint32_t i = 0; i < n && who; i++) {
        x->queue->line[i].text[JIM_LOG_LINE_MAX] = 0;
        (void)jim_log_from(who, x->queue->line[i].level, x->queue->line[i].text);
    }
}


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

/* A service's request from an isolated module (ADR 0020; services.c's isolated tables): in its user mode, into the
 * call's queue, as the action the service would post. end() hands it to the services, which check the module's
 * capability and know who it is. */
int jim_isolate_request(uint8_t type, int32_t value)
{
    post_queue *q = queue_now;
    if (!q) {
        return -1;
    }
    const uint32_t n = q->count;
    if (n >= POSTS) {
        return -1;
    }
    q->a[n] = (jim_action){ type, 0, 0, value };
    q->count = n + 1u;
    return 0;
}

JIM_COLD int32_t jim_isolate_ask(uint32_t op, const char *text, void *p, uint32_t a, uint32_t b)
{
    ask_queue *q = asks_now;
    if (!q || asks_of != queue_now) {
        return JIM_STORAGE_NOT_NOW; /* the audio path's call, or none */
    }
    const uint32_t n = q->count;
    if (n >= ASKS) {
        return JIM_STORAGE_NOT_NOW;
    }
    jim_ask *ask = &q->ask[n];
    ask->op = op;
    uint32_t i = 0;
    for (; text && text[i] && i < JIM_ASK_TEXT; i++) {
        ask->text[i] = text[i];
    }
    ask->text[i] = 0;
    ask->p = p;
    ask->a = a;
    ask->b = b;
    q->count = n + 1u;
    return JIM_ASKED;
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
    config->idle_scratch = config->audio_scratch = 0; /* the core's L1: not its to write */
    config->idle_scratch_bytes = config->audio_scratch_bytes = 0;
    if (config->log) {
        config->log = &iso_log_service; /* ADR 0020: through the call's queue */
    }
    jim_services_isolated(m, config); /* ADR 0020: the other services' tables, their requests through the queue too */
}

/* ---- the calls ---- */

typedef uint32_t (*direct6)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t);

static uint8_t init_now; /* the main loop's call being made is an init(): its budget (JIM_ISOLATE_BUDGET_INIT) */

/* fn(args) for `r`, begun: its status and how it ended (or asked a service). */
static uint32_t start(rec_t *r, const void *fn, const uintptr_t *args, uint32_t n, int audio, uint32_t flags,
                      jim_isolate_end *e)
{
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
    const uint32_t budget = audio      ? JIM_ISOLATE_BUDGET_AUDIO
                            : init_now ? JIM_ISOLATE_BUDGET_INIT
                                       : JIM_ISOLATE_BUDGET_MAIN;
    return ops->call(r->domain, fn, a, n, budget, flags, e);
}

/* 0 and *ret, or -1: it ended otherwise and is dead from now on (the main loop names and unloads it). */
static int ended(rec_t *r, uint32_t status, const jim_isolate_end *e, uint32_t *ret)
{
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

/* 0 and *ret, or -1 (dead: now or before). */
static int run(rec_t *r, const void *fn, const uintptr_t *args, uint32_t n, int audio, uint32_t *ret)
{
    if (r->dead || !fn) {
        return -1;
    }
    jim_isolate_end e;
    const uint32_t status = start(r, fn, args, n, audio, 0, &e);
    return ended(r, status, &e, ret);
}

#define FN(f) ((const void *)(uintptr_t)(f))
#define P(x) ((uintptr_t)(x))

/* E357, issue #124: what the audio path lends a process() call, by number: the sends' buses, then the USB out's
 * streams. The core's buffer (null: not lent to this call), and where its copy in the exchange is lent. */
#define LENDS (2u * JIM_SENDS + 2u * JIM_USB_OUT_PAIRS)
static inline q31 *lend_from(unsigned b, int sends, int usb_on)
{
    return b < 2u * JIM_SENDS ? (sends ? (&jim_service_sends.bus[0][0])[b] : 0)
                              : (usb_on ? (&jim_service_usb_out.stream[0][0])[b - 2u * JIM_SENDS] : 0);
}
static inline q31 **lend_to(unsigned b)
{
    return b < 2u * JIM_SENDS ? &(&jim_service_sends_lent.bus[0][0])[b]
                              : &(&jim_service_usb_out_lent.stream[0][0])[b - 2u * JIM_SENDS];
}

void jim_isolated_process(const jim_module *m, void *state, const q31 *in_l, const q31 *in_r, q31 *out_l, q31 *out_r,
                          uint32_t frames)
{
    rec_t *r = find(m);
    exchange_t x = begin(r, 1);
    /* E357: a module given the sends, while they are lent: each bus with an effect after the two sides, copied in
     * (what was sent before it) and back (with what it added). Issue #124: the USB out's streams the same way, after
     * them, while it is the chosen sender. */
    const int sends = r && r->sends && jim_service_sends.lent;
    const int usb_on = r && r->usb_out && jim_service_usb_out.lent;
    unsigned buses = 0;
    /* the lent buses' loops test their flag outside, here and below: GCC 11 drops an unroll annotation over an && */
    if (sends || usb_on) {
#pragma GCC unroll 1 /* here and below: a dozen copies of the body would only crowd the instruction cache */
        for (unsigned b = 0; b < LENDS; b++) {
            buses += lend_from(b, sends, usb_on) != 0;
        }
    }
    if (buses) { /* nothing lent (all but a send's or the chosen sender's call): SDRAM untouched */
        jim_service_sends_lent.lent = (uint8_t)sends;
        jim_service_usb_out_lent.lent = (uint8_t)usb_on;
        jim_service_usb_out_lent.pairs = jim_service_usb_out.pairs;
    }
    /* E374: without buses (all but a send effect) the division is a shift, not libgcc's routine every call */
    const uint32_t room = buses ? (x.bytes - AFTER_QUEUE) / ((2u + buses) * sizeof(q31)) : (x.bytes - AFTER_QUEUE) >> 3;
    q31 *xl = (q31 *)(x.base + AFTER_QUEUE);
    for (uint32_t done = 0; done < frames;) {
        const uint32_t n = frames - done < room ? frames - done : room;
        q31 *xr = xl + n;
        q31 *at = xr + n;
        if (buses) {
#pragma GCC unroll 1
            for (unsigned b = 0; b < LENDS; b++) {
                q31 *const f = lend_from(b, sends, usb_on);
                *lend_to(b) = f ? at : 0;
                if (f) {
                    copy_words(at, f + done, n);
                    at += n;
                }
            }
        }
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
            if (buses) {
#pragma GCC unroll 1
                for (unsigned b = 0; b < LENDS; b++) {
                    q31 *const f = lend_from(b, sends, usb_on);
                    if (f) {
                        copy_words(f + done, *lend_to(b), n);
                    }
                }
            }
        } else { /* dead: bypassed (an effect's input passed, a source silent) */
            for (uint32_t i = 0; i < n; i++) {
                out_l[done + i] = in_l ? in_l[done + i] : 0;
                out_r[done + i] = in_r ? in_r[done + i] : 0;
            }
        }
        done += n;
    }
    if (buses) {
        jim_service_usb_out_lent.lent = 0;
        jim_service_sends_lent.lent = 0;
    }
    end(&x);
}

/* E285: the multitrack's process() while a mixer mixes its tracks, in place over the live sound. Its tracks are lent
 * in the call's exchange, after the two sides of the sound: the tracks service's state it reads
 * (jim_service_tracks_lent) points there for the call. After it the core copies them to its own buffers, which the
 * mixer reads; any sample is a valid sample, so there is nothing in them to check but where they lie and how long
 * they are, which are the core's. A dead multitrack's tracks are silent, the live sound passed. As many frames a call
 * as the exchange holds of all of it (a chunk of eight tracks whole). */
void jim_isolated_multitrack(const jim_module *m, void *state, q31 *l, q31 *r, uint32_t frames, q31 *const *tracks,
                             uint32_t count)
{
    rec_t *r_ = find(m);
    exchange_t x = begin(r_, 1);
    count = count < JIM_TRACKS_MAX ? count : JIM_TRACKS_MAX;
    /* issue #124: the USB out's streams too, after the tracks, while it is the chosen sender (as jim_isolated_process) */
    const int usb_on = r_ && r_->usb_out && jim_service_usb_out.lent;
    unsigned streams = 0;
    if (usb_on) {
#pragma GCC unroll 1
        for (unsigned b = 2u * JIM_SENDS; b < LENDS; b++) {
            streams += lend_from(b, 0, usb_on) != 0;
        }
    }
    if (streams) {
        jim_service_usb_out_lent.lent = 1;
        jim_service_usb_out_lent.pairs = jim_service_usb_out.pairs;
    }
    const uint32_t room = (x.bytes - AFTER_QUEUE) / ((2u + count + streams) * sizeof(q31));
    q31 *xl = (q31 *)(x.base + AFTER_QUEUE);
    jim_tracks_status *lent = &jim_service_tracks_lent;
    for (uint32_t done = 0; done < frames && room;) {
        const uint32_t n = frames - done < room ? frames - done : room;
        q31 *xr = xl + n;
        copy_words(xl, l + done, n);
        copy_words(xr, r + done, n);
        for (uint32_t t = 0; t < count; t++) {
            lent->track[t] = xr + (t + 1u) * n;
        }
        q31 *at = xr + (count + 1u) * n;
        if (streams) {
#pragma GCC unroll 1
            for (unsigned b = 2u * JIM_SENDS; b < LENDS; b++) {
                q31 *const f = lend_from(b, 0, usb_on);
                *lend_to(b) = f ? at : 0;
                if (f) {
                    copy_words(at, f + done, n);
                    at += n;
                }
            }
        }
        lent->count = lent->lent = (uint8_t)count;
        x.queue->silent = 0;
        lent->silent = n == frames ? &x.queue->silent : 0;
        const uintptr_t a[6] = { P(state), P(xl), P(xr), P(xl), P(xr), n };
        if (r_ && run(r_, FN(m->process), a, 6, 1, 0) == 0) {
            copy_words(l + done, xl, n);
            copy_words(r + done, xr, n);
            const uint32_t silent = *jim_service_tracks.silent = x.queue->silent; /* the core clears those (audio.c) */
            for (uint32_t t = 0; t < count; t++) {
                if (!(silent >> t & 1u)) {
                    copy_words(tracks[t] + done, xr + (t + 1u) * n, n);
                }
            }
            if (streams) {
#pragma GCC unroll 1
                for (unsigned b = 2u * JIM_SENDS; b < LENDS; b++) {
                    q31 *const f = lend_from(b, 0, usb_on);
                    if (f) {
                        copy_words(f + done, *lend_to(b), n);
                    }
                }
            }
        } else { /* dead: no tape, the live sound as it came */
            for (uint32_t t = 0; t < count; t++) {
                for (uint32_t i = 0; i < n; i++) {
                    tracks[t][done + i] = 0;
                }
            }
        }
        lent->lent = 0;
        done += n;
    }
    if (streams) {
        jim_service_usb_out_lent.lent = 0;
    }
    end(&x);
}

JIM_COLD void jim_isolated_init(const jim_module *m, void *state, const jim_module_config *config)
{
    rec_t *r = find(m);
    if (r) {
        r->sends = config && config->sends;
        r->usb_out = config && config->usb_out;
    }
    exchange_t x = begin(r, 0);
    const uintptr_t a[2] = { P(state), P(config) };
    init_now = !x.audio;
    (void)(r ? run(r, FN(m->init), a, 2, x.audio, 0) : -1);
    init_now = 0;
    end(&x);
}

void jim_isolated_event(const jim_module *m, void *state, const jim_event *event)
{
    rec_t *r = find(m);
    exchange_t x = begin(r, 0);
    const uintptr_t a[2] = { P(state), P(event) };
    (void)(r ? run(r, FN(m->handle_event), a, 2, x.audio, 0) : -1);
    end(&x);
}

static void one(const jim_module *m, const void *fn, void *state)
{
    rec_t *r = find(m);
    exchange_t x = begin(r, 0);
    const uintptr_t a[1] = { P(state) };
    if (!x.audio && x.bytes >= AFTER_QUEUE + 1024u + ASK_BYTES) { /* E270: this call may ask (asks_carried) */
        asks_now = (ask_queue *)(void *)(x.base + x.bytes - ASK_BYTES);
        asks_now->count = 0;
        asks_of = x.queue;
    }
    (void)(r ? run(r, fn, a, 1, x.audio, 0) : -1);
    end(&x);
    asks_carried(m);
}

JIM_COLD void jim_isolated_idle(const jim_module *m, void *state)
{
    one(m, FN(m->idle), state);
}

JIM_COLD void jim_isolated_background(const jim_module *m, void *state)
{
    one(m, FN(m->background), state);
}

/* ---- drawing (E234): the UI kit's own code, in the module's user mode, writing only its draw window ----
 *
 * The window (the platform's: user-writable only during a drawing call; on the host a static buffer) holds all the
 * call may write: the canvas handed to the module, its list (jim_list) and the list's words, the kit's record
 * (jim_ui_work_use) and the path filler's working state and cells (jim_path_work_use). Nothing the kit does then
 * writes anywhere else, and it calls no module code and no hardware. Once the call is back (the window no longer
 * writable), the core checks the list in place (jim_list_check: every call's kind and length, every clip, fill and
 * image clamped to the module's area, every text ending in its call, every path's words, every image readable) and
 * adds it to the frame's list, or plays it into a strip's canvas. A module that leaves a list the library could not
 * have written is dead, as one that faulted. The worst a module can draw is anything inside its own area, for a
 * frame. */

typedef struct {
    jim_canvas canvas; /* the module's: the core's canvas's bounds, its list below */
    jim_list list;
} draw_head;

#define WINDOW_HEAD ((sizeof(draw_head) + 31u) & ~31u)

static uint8_t *draw_window(uint32_t *bytes)
{
#if !defined(__bfin__)
    if (!ops) {
        *bytes = (uint32_t)sizeof host_window;
        return host_window;
    }
#endif
    *bytes = 0;
    return ops && ops->draw_window ? ops->draw_window(bytes) : 0;
}

static void drawing(rec_t *r, const void *fn, uintptr_t *a, uint32_t n, const jim_canvas *c, jim_rect allowed)
{
    uint32_t bytes = 0;
    uint8_t *const w = draw_window(&bytes);
    const uint32_t ui_bytes = (jim_ui_work_bytes() + 31u) & ~31u;
    if (r->dead || !fn || !w || bytes < WINDOW_HEAD + ui_bytes + LIST_WORDS * 2u + jim_path_work_bytes()) {
        return;
    }
    draw_head *h = (draw_head *)(void *)w;
    uint8_t *const ui = w + WINDOW_HEAD;
    uint16_t *const words = (uint16_t *)(void *)(ui + ui_bytes);
    uint8_t *const work = (uint8_t *)(words + LIST_WORDS);
    h->canvas = jim_list_canvas(&h->list, words, LIST_WORDS, c->width, c->height);
    h->canvas.x0 = c->x0;
    h->canvas.y0 = c->y0;
    (void)jim_list_clip_to(&h->list, allowed); /* it begins with its area (jim_list_check) */
    jim_ui_work_use(ui);
    (void)jim_path_work_use(work, bytes - (uint32_t)(work - w));
    a[1] = P(&h->canvas);
    jim_isolate_end e;
    const uint32_t status = start(r, fn, a, n, 0, JIM_ISOLATE_DRAW, &e);
    (void)jim_path_work_use(0, 0);
    jim_ui_work_use(0);
    if (ended(r, status, &e, 0) != 0) {
        return;
    }
    const int overflow = h->list.overflow != 0;
    uint32_t used = h->list.used; /* the module's: read once */
    used = used < LIST_WORDS ? used : LIST_WORDS;
    const int bad = c->list ? jim_list_join(c->list, words, used, allowed, jim_isolate_readable) == -1
                            : jim_list_check(&h->list, words, LIST_WORDS, allowed, jim_isolate_readable) != 0;
    if (bad) {
        r->end = (jim_isolate_end){ .status = JIM_ISOLATE_FAULT, .cause = JIM_ISOLATE_BAD_LIST };
        r->dead = 1;
        return;
    }
    jim_ui_work_merge(ui);
    if (c->list) {
        if (overflow) {
            c->list->overflow = 1; /* not all it drew: the unit draws the frame strip by strip instead */
        }
    } else {
        jim_list_play(&h->list, c);
    }
}

JIM_COLD void jim_isolated_draw(const jim_module *m, const void *state, const struct jim_canvas *c)
{
    rec_t *r = find(m);
    exchange_t x = begin(r, 0);
    uintptr_t a[2] = { P(state), P(c) };
    const jim_rect all = { c->x0, c->y0, c->x0 + c->width, c->y0 + c->height };
    if (r) {
        drawing(r, FN(m->draw), a, 2, c, all);
    }
    end(&x);
}

JIM_COLD void jim_isolated_visual(const jim_module *m, const void *state, const struct jim_canvas *c, int x0, int y0,
                                  int x1, int y1)
{
    rec_t *r = find(m);
    exchange_t x = begin(r, 0);
    uintptr_t a[6] = { P(state), P(c), (uintptr_t)(uint32_t)x0, (uintptr_t)(uint32_t)y0, (uintptr_t)(uint32_t)x1,
                       (uintptr_t)(uint32_t)y1 };
    /* Its area is the picture's strip: the rect it is given, the page's margin around it and the gap down to the
     * blocks (jim_ui_blocks), where nothing else draws. E276: the bundled set's pictures run isolated now, and a line's
     * width or a ring on the rect's edge reaches a few pixels past it; clipped at the rect itself they were cut. */
    x0 -= JIM_UI_MARGIN, y0 -= JIM_UI_MARGIN, x1 += JIM_UI_MARGIN, y1 += JIM_UI_BLOCK_GAP;
    jim_rect in = { x0 > c->x0 ? x0 : c->x0, y0 > c->y0 ? y0 : c->y0, x1, y1 };
    in.x1 = in.x1 < c->x0 + c->width ? in.x1 : c->x0 + c->width;
    in.y1 = in.y1 < c->y0 + c->height ? in.y1 : c->y0 + c->height;
    if (r) {
        drawing(r, FN(m->visual), a, 6, c, in);
    }
    end(&x);
}

JIM_COLD int jim_isolated_show(const jim_module *m, const void *state, uint32_t param, char *text, uint32_t max)
{
    rec_t *r = find(m);
    exchange_t x = begin(r, 0);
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
    end(&x);
    const int shown = (int)v;
    return shown < -2 ? -2 : shown > 1000 ? 1000 : shown;
}

JIM_COLD int jim_isolated_animating(const jim_module *m, const void *state)
{
    rec_t *r = find(m);
    exchange_t x = begin(r, 0);
    const uintptr_t a[1] = { P(state) };
    uint32_t v = 0;
    if (!r || run(r, FN(m->animating), a, 1, x.audio, &v) != 0) {
        v = 0;
    }
    end(&x);
    return v != 0;
}

JIM_COLD uint32_t jim_isolated_save(const jim_module *m, const void *state, void *out, uint32_t max)
{
    rec_t *r = find(m);
    exchange_t x = begin(r, 0);
    uint8_t *b = x.base + AFTER_QUEUE;
    const uint32_t cap = x.bytes - AFTER_QUEUE;
    const uint32_t room = max < cap ? max : cap;
    const uintptr_t a[3] = { P(state), P(b), room };
    uint32_t n = 0;
    if (!r || run(r, FN(m->save), a, 3, x.audio, &n) != 0 || n > room) {
        n = 0;
    }
    copy_bytes(out, b, n);
    end(&x);
    return n;
}

int jim_isolated_load(const jim_module *m, void *state, const void *in, uint32_t bytes, uint16_t version)
{
    rec_t *r = find(m);
    exchange_t x = begin(r, 0);
    const uintptr_t a[4] = { P(state), P(in), bytes, version };
    uint32_t v = (uint32_t)-1;
    if (!r || run(r, FN(m->load), a, 4, x.audio, &v) != 0) {
        v = (uint32_t)-1;
    }
    end(&x);
    return (int)v;
}

uint32_t jim_isolated_word(const jim_module *m, const void *fn, const void *state)
{
    rec_t *r = find(m);
    exchange_t x = begin(r, 0);
    const uintptr_t a[1] = { P(state) };
    uint32_t v = 0;
    if (!r || run(r, fn, a, 1, x.audio, &v) != 0) {
        v = 0;
    }
    end(&x);
    return v;
}

JIM_COLD uint32_t jim_isolated_setting(const jim_module *m, const void *state, uint32_t index)
{
    rec_t *r = find(m);
    exchange_t x = begin(r, 0);
    const uintptr_t a[2] = { P(state), index };
    uint32_t v = 0;
    if (!r || run(r, FN(m->setting), a, 2, x.audio, &v) != 0) {
        v = 0;
    }
    end(&x);
    return v;
}

uint32_t jim_isolated_notes(const jim_module *m, void *state, uint32_t frames, jim_event *out, uint32_t max)
{
    rec_t *r = find(m);
    exchange_t x = begin(r, 1);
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
    end(&x);
    return n;
}

q15 jim_isolated_modulate(const jim_module *m, void *state, uint32_t frames)
{
    rec_t *r = find(m);
    exchange_t x = begin(r, 1);
    const uintptr_t a[2] = { P(state), frames };
    uint32_t v = 0;
    if (!r || run(r, FN(m->modulate), a, 2, x.audio, &v) != 0) {
        v = 0;
    }
    end(&x);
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
    for (unsigned i = 0; i < JIM_ISOLATE_PAGES; i++) {
        if (r->page[i].base && in_range(p, bytes, r->page[i].base, r->page[i].bytes)) {
            return 1;
        }
    }
    return in_range(p, bytes, r->block, r->block_bytes) || in_range(p, bytes, r->lent, r->lent_bytes);
}

JIM_COLD int jim_isolate_owns(const jim_module *m, const void *p, uint32_t bytes)
{
    const rec_t *r = find(m);
    if (!ops) {
        return p != 0; /* nothing isolates here: its memory is the core's */
    }
    return r && p && mine(r, p, bytes);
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

/* A names table the library gives modules (exports.list's data: jim/dsp/groove.h): the core's own constants, read
 * as they are. E250: the metronome's groove choices are jim_groove_names, not a copy in its file. Only tables listed
 * here: any other address in the core is refused, whatever it holds. */
static int library_names(const char *const *list)
{
    return list == jim_groove_names;
}

/* A list of strings (null-terminated, at most `most`), each the module's; or one of the library's. */
static int mine_strings(const rec_t *r, const char *const *list, uint32_t most)
{
    if (!list || library_names(list)) {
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
                          FN(m->bulk_used),  FN(m->notes),          FN(m->modulate),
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
#if !defined(__bfin__)
    if (!ops) { /* the host (E276: the simulator's bundled set runs "isolated" now): a pointer doesn't fit the call's
                 * 32-bit result, and a host library has no block to check it against: asked directly */
        return r && !r->dead && m->controls ? m->controls(state) : 0;
    }
#endif
    exchange_t x = begin(r, 0);
    const uintptr_t a[1] = { P(state) };
    uint32_t v = 0;
    if (!r || run(r, FN(m->controls), a, 1, x.audio, &v) != 0) {
        v = 0;
    }
    end(&x);
    const jim_controls *c = (const jim_controls *)(uintptr_t)v;
    if (c && r && mine(r, c, sizeof *c) &&
        mine_controls(r, c->params, c->taps, JIM_TAP_COUNT, c->help, c->key_help)) {
        return c;
    }
    return 0; /* null, or not its own: the descriptor's */
}

/* ---- the loader's ---- */

static void clear(void *p, uint32_t bytes)
{
    uint8_t *b = p;
    for (uint32_t i = 0; i < bytes; i++) {
        b[i] = 0;
    }
}

JIM_COLD int jim_isolate_open(const jim_module *m, const void *block, uint32_t block_bytes, const char **why)
{
    /* Every kind runs isolated (E285: the tape, the mixer and the recorder, on the tracks and album services; E288:
     * a utility): a module declares "privileged" only for what no service gives yet, and says why (docs/modules.md). */
    const char *no = 0;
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
        r->domain = ops->open();
        no = r->domain ? 0 : "too many isolated modules";
    }
    if (no) {
        if (why) {
            *why = no;
        }
        return -1;
    }
    r->open = 1;
    if (recs_top <= slot) {
        recs_top = slot + 1u;
    }
    if (by_top <= slot) { /* before the slot: a search that sees the module there reaches it */
        by_top = slot + 1u;
    }
    by_module[slot] = m;
    jim_isolated_count++;
    return 0;
}

JIM_COLD static int disown(rec_t *r, void *p);

/* Its domain back once every state and bulk of it is free (a state freed late must never land in another module's
 * memory). */
JIM_COLD static void release(rec_t *r)
{
    for (unsigned i = 0; i < JIM_ISOLATE_PAGES; i++) {
        if (r->page[i].base) {
            return;
        }
    }
    if (r->lent) {
        return; /* E285: what it was lent is still its place's: taken back when that is freed (jim_isolate_unlend) */
    }
    if (r->closing && r->open) {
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
        unsigned top = by_top;
        while (top && !by_module[top - 1u]) {
            top--;
        }
        by_top = top; /* after the slot: lowered only past slots already empty */
        jim_isolated_count--;
        if (r->statics) { /* E254: nothing runs its code any more */
            (void)disown(r, r->statics);
            r->statics = 0;
        }
        release(r);
    }
}

/* E252: `bytes` of its own memory, zeroed: from a page it has, else from a new one. `least`: what it can do with (a
 * state: all of it; a bulk: anything). *got what it has. */
JIM_COLD static void *own(rec_t *r, uint32_t bytes, uint32_t align, uint32_t least, uint32_t flags, uint32_t *got)
{
    void *p = 0;
    uint32_t n = (bytes + 31u) & ~31u;
    *got = 0;
    for (unsigned i = 0; i < JIM_ISOLATE_PAGES && !p; i++) {
        p = r->page[i].base ? jim_arena_alloc(&r->page[i].a, n, align) : 0;
    }
    for (unsigned i = 0; i < JIM_ISOLATE_PAGES && !p && ops->take; i++) {
        if (r->page[i].base) {
            continue;
        }
        uint32_t size = 0;
        uint8_t *base = ops->take(r->domain, n, flags, &size);
        if (base && size < least) {
            ops->give(r->domain, base);
            base = 0;
        }
        if (!base) {
            break;
        }
        r->page[i].base = base;
        r->page[i].bytes = size;
        jim_arena_init(&r->page[i].a, r->page[i].blocks, JIM_ARENA_BLOCKS, base, size);
        n = n < size ? n : size & ~31u;
        p = jim_arena_alloc(&r->page[i].a, n, align);
    }
    for (unsigned i = 0; i < JIM_ISOLATE_PAGES && !p && least < n; i++) { /* a bulk: the largest piece left in its pages */
        const uint32_t largest = r->page[i].base ? jim_arena_largest(&r->page[i].a) & ~31u : 0u;
        if (largest >= least && largest >= 32u) {
            n = largest;
            p = jim_arena_alloc(&r->page[i].a, n, align);
        }
    }
    if (p) {
        if (ops->wipe) {
            ops->wipe(r->domain, p, n);
        } else {
            clear(p, n);
        }
        *got = n;
    }
    return p;
}

JIM_COLD void *jim_isolate_state(const jim_module *m, uint32_t bytes, uint32_t align)
{
    rec_t *r = find(m);
    uint32_t got = 0;
    return r && ops && !r->closing && bytes ? own(r, bytes, align, (bytes + 31u) & ~31u, 0, &got) : 0;
}

JIM_COLD void *jim_isolate_bulk(const jim_module *m, uint32_t want, uint32_t *got)
{
    rec_t *r = find(m);
    *got = 0;
    if (!r || !ops || r->closing || !want) {
        return 0;
    }
    return own(r, want, 32u, 32u, 0, got);
}

/* `p` of `r`'s own memory given back: 1, or 0 if it isn't its. */
JIM_COLD static int disown(rec_t *r, void *p)
{
    for (unsigned k = 0; r->open && k < JIM_ISOLATE_PAGES; k++) {
        if (!r->page[k].base || !jim_arena_owns(&r->page[k].a, p)) {
            continue;
        }
        jim_arena_free(&r->page[k].a, p);
        if (jim_arena_largest(&r->page[k].a) >= r->page[k].a.size) { /* nothing of it in use: the page back */
            if (ops && ops->give) {
                ops->give(r->domain, r->page[k].base);
            }
            r->page[k].base = 0;
            r->page[k].bytes = 0;
        }
        return 1;
    }
    return 0;
}

JIM_COLD int jim_isolate_free(void *p)
{
    for (unsigned i = 0; p && i < recs_top; i++) {
        if (disown(&recs[i], p)) {
            release(&recs[i]);
            return 1;
        }
    }
    return 0;
}

/* E285: lending. A role's big share (the multitrack's, the album's) is the core's memory, given to whatever module
 * holds the role. An isolated one may write it while its calls run, and only then: the platform's `lend` (the unit:
 * whole 4 MB pages inside it, writable in user mode for that module's calls alone). One piece a module. */
JIM_COLD void *jim_isolate_lend(const jim_module *m, void *base, uint32_t bytes, uint32_t *got)
{
    rec_t *r = find(m);
    *got = 0;
    if (!r || !ops || r->closing || r->lent || !base || !bytes || !ops->lend) {
        return 0;
    }
    uint32_t n = 0;
    uint8_t *p = ops->lend(r->domain, base, bytes, &n);
    if (!p || !n) {
        return 0;
    }
    r->lent = p;
    r->lent_bytes = n;
    r->lent_base = base;
    *got = n;
    return p;
}

JIM_COLD void *jim_isolate_unlend(void *p)
{
    for (unsigned i = 0; p && i < recs_top; i++) {
        rec_t *r = &recs[i];
        if (r->open && r->lent == (uint8_t *)p) {
            void *base = r->lent_base;
            if (ops && ops->lend) {
                uint32_t n = 0;
                (void)ops->lend(r->domain, 0, 0, &n);
            }
            r->lent = r->lent_base = 0;
            r->lent_bytes = 0;
            release(r);
            return base;
        }
    }
    return p;
}

JIM_COLD void *jim_isolate_statics(const jim_module *m, uint32_t bytes)
{
    rec_t *r = find(m);
    uint32_t got = 0;
    if (!r || !ops || r->closing || r->statics || !bytes) {
        return 0;
    }
    r->statics = own(r, bytes, 32u, (bytes + 31u) & ~31u, JIM_ISOLATE_TAKE_RUN, &got);
    return r->statics;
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
    if ((e->cause & ~0x1Fu) == JIM_ISOLATE_BUS_ERROR) {
        return "caused a bus error"; /* E251: a hardware error from its call (PRM rev 2.2 pp. 4-71 to 4-73) */
    }
    switch (e->cause) { /* EXCAUSE (Blackfin; PRM rev 2.2 Table 4-13) */
    case JIM_ISOLATE_BAD_LIST: return "drew what the library can't have";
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

JIM_COLD static void describe(const jim_isolate_end *e, char *out, uint32_t max)
{
    char n[12];
    jim_str_copy(out, (int)max, why(e));
    if (e->cause == JIM_ISOLATE_BAD_LIST) {
        return; /* found after the call, in its list: no address, no place in its code */
    }
    const int bus = (e->cause & ~0x1Fu) == JIM_ISOLATE_BUS_ERROR;
    if (e->status == JIM_ISOLATE_FAULT && e->cause != 0x2Eu && e->cause != 0x21u && !bus) {
        jim_str_append(out, (int)max, " (");
        jim_hex(n, e->addr, 8);
        jim_str_append(out, (int)max, n);
        jim_str_append(out, (int)max, ")");
    }
    jim_str_append(out, (int)max, bus ? " near " : " at "); /* a bus error is registered some cycles late */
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

/* Main loop only; its texts off the stack (the main loop's worst case: issue #34). */
static struct {
    char text[128], line[64], reason[64], id[65];
} said MAIN_LOOP_DATA;

JIM_COLD const char *jim_isolate_service(void)
{
    while (recs_top && !recs[recs_top - 1u].open) {
        recs_top--;
    }
    for (unsigned i = 0; i < recs_top; i++) {
        rec_t *r = &recs[i];
        if (!r->open || r->closing) {
            release(r);
            continue;
        }
        if (!r->dead || r->reported) {
            continue;
        }
        r->reported = 1;
        describe(&r->end, said.reason, sizeof said.reason);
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
