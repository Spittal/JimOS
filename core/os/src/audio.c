/*
 * The core's sound (jim/os.h, E48; the slot graph, ADR 0008). Units: three channels (synth, drum, input), the tape and
 * the master. A channel is its source (place 0) then its insert effects (places 1..n), in place; the active channels
 * are summed; the tape hears that and adds its playback; the master's effects (places 1..n) follow.
 *
 * Events and changes to the graph go from the main loop to the audio path through one lock-free single-producer,
 * single-consumer queue, so the audio path applies them in the order they were made, between blocks, and never sees a
 * half-changed chain. The main loop keeps its own view of the graph, changed when it queues a change; the audio path's
 * copy follows when it drains the queue.
 */
#include "audio.h"
#include "jim/store.h"

#include "arena.h"
#include "jim/hal.h"

#define CHUNK 64u /* frames a pass: the working buffers are this long (ADR 0008: 1 KB of L1) */
#define QUEUE 64u /* a power of two */
#define PLACES (1u + JIM_CHAIN_MAX)
#define CATALOGUE 16u
#define PENDING 8u /* removals waiting for the audio path to let go */

#if defined(__bfin__)
#define MAIN_LOOP_DATA __attribute__((section(".sdram"))) /* main loop only: SDRAM, not L1 (not loaded, so set at use) */
#else
#define MAIN_LOOP_DATA
#endif

typedef struct {
    const jim_module *module;
    void *state;
    uint8_t bypassed; /* over budget (the guard, below): its sound passes through, its process isn't called */
} place_t;

/* The audio path's graph. */
static place_t graph[JIM_UNITS][PLACES];
static uint8_t lengths[JIM_UNITS];
/* The main loop's view: what it has queued (the same, once the audio path has drained the queue), with the values the
 * screen shows for each place's parameters and the memory each place's module was given. */
static struct jim_view_place {
    const jim_module *module;
    void *state, *bulk;
    uint8_t values[JIM_PARAM_COUNT];
    uint8_t bypassed;
    uint32_t added; /* when it was inserted (a count): the guard bypasses the newest first */
} view[JIM_UNITS][PLACES];
static uint8_t view_lengths[JIM_UNITS];
/* ADR 0009: each place's big memory's size, and the library sample loaded into it (its name, and a checksum of what
 * the module said it uses, so saving knows whether it changed). */
static struct {
    uint32_t bulk_bytes, sample_sum;
    char sample[JIM_STORE_NAME_MAX + 1u];
} records[JIM_UNITS][PLACES] MAIN_LOOP_DATA;
/* The instruments a channel may hold (the Presets lane's browser). */
#define INSTRUMENTS 16u
static const jim_module *instruments[JIM_UNITS][INSTRUMENTS] MAIN_LOOP_DATA;
static unsigned instrument_count[JIM_UNITS] MAIN_LOOP_DATA;

enum { CMD_EVENT, CMD_SET, CMD_INSERT, CMD_REMOVE, CMD_SWAP, CMD_BYPASS };
static struct {
    uint8_t command, unit, place;
    jim_event event;
    const jim_module *module;
    void *state;
} queue[QUEUE];
static volatile uint32_t head, tail; /* head: written by the producer only; tail: by the consumer only */

static const q31 *in_left, *in_right; /* E80: this block's input, if the platform has one */
static uint32_t in_frames;
static volatile int monitor; /* the mic key: the input channel is heard (and so recorded) */

/* fast_more: the platform's other fast memory (ADR 0009). The arenas' records are main-loop data: SDRAM. */
static jim_arena fast_arena MAIN_LOOP_DATA, fast_more MAIN_LOOP_DATA, slow_arena MAIN_LOOP_DATA;
/* ADR 0009: the sample library, for modules' main-loop code (jim/store.h) */
static const jim_samples library = { jim_samples_count, jim_samples_name, jim_samples_read };
static void *idle_scratch; /* E101 */
static uint32_t idle_scratch_bytes;
static const jim_module *catalogue[CATALOGUE];
static unsigned catalogue_count;
static struct {
    void *state, *bulk;
    uint32_t mark;
} pending[PENDING];

/* CPU (ADR 0008): cycles per place, summed over a window of a second of audio, then published for the main loop. */
static uint32_t cycles_now[JIM_UNITS][PLACES], cycles_last[JIM_UNITS][PLACES];
static uint32_t window_frames;
static volatile uint32_t window_done; /* frames in the published window */
#define WINDOW_FRAMES JIM_SAMPLE_RATE

/* The guard (ADR 0008 stage 1): a block that took more than GUARD_SHARE tenths of its real time, GUARD_BLOCKS blocks
 * in a row, is an overload; the main loop then bypasses the newest effect still running, so the sound goes on
 * unprocessed rather than breaking up. And an effect isn't added while the audio already takes more than
 * INSERT_LIMIT per mille. */
#define GUARD_SHARE 9u
#define GUARD_BLOCKS 4u
#define INSERT_LIMIT 800u
static volatile uint32_t overloads; /* counted by the audio path */
static volatile uint32_t overloads_at_bypass; /* the count when the audio path applied the last bypass */
static uint32_t over_run;

JIM_COLD uint32_t jim_audio_mark(void)
{
    return head;
}

JIM_COLD int jim_audio_reached(uint32_t mark)
{
    return (int32_t)(tail - mark) >= 0;
}

JIM_COLD void jim_audio_monitor(int on)
{
    monitor = on;
}

void jim_os_audio_in(const q31 *left, const q31 *right, uint32_t frames)
{
    in_left = left;
    in_right = right;
    in_frames = left && right ? frames : 0u;
}

/* ---- the main loop's side ----
 * JIM_COLD: this half of the file runs from the main loop only, so on the unit it lives in SDRAM (E95); the audio path
 * (apply, run, channel, jim_os_audio) stays in L1. */

JIM_COLD static int queue_full(void)
{
    return head - tail >= QUEUE;
}

JIM_COLD static int push(uint8_t command, unsigned unit, unsigned place, const jim_event *event, const jim_module *module,
                void *state)
{
    const uint32_t h = head;
    if (h - tail >= QUEUE) {
        return -1; /* full: dropped */
    }
    const uint32_t i = h & (QUEUE - 1u);
    queue[i].command = command;
    queue[i].unit = (uint8_t)unit;
    queue[i].place = (uint8_t)place;
    if (event) {
        queue[i].event = *event;
    }
    queue[i].module = module;
    queue[i].state = state;
    __asm__ volatile("" ::: "memory");
    head = h + 1u;
    return 0;
}

/* A name the screen can show: present, not empty, at most JIM_NAME_MAX characters. */
JIM_COLD static int named(const char *name)
{
    if (!name || !name[0]) {
        return 0;
    }
    for (unsigned n = 0; name[n]; n++) {
        if (n >= JIM_NAME_MAX) {
            return 0;
        }
    }
    return 1;
}

/* Why the host refuses `e`, or null (ADR 0007: names are required, the owner, 2026-12-01). */
JIM_COLD static const char *refusal(const jim_module *e)
{
    if (!e || e->abi_version != JIM_MODULE_ABI_VERSION) {
        return "refused: not this module ABI version";
    }
    if (!e->state_align || (e->state_align & (e->state_align - 1u))) {
        return "refused: state alignment";
    }
    if (!e->id || !e->id[0] || !named(e->name)) {
        return "refused: no id, or no name (12 characters at most)";
    }
    if (!e->process || !e->init || !e->handle_event) {
        return "refused: a callback missing";
    }
    for (unsigned p = 0; p < JIM_ENCODERS; p++) {
        if (!named(e->params[p].name)) {
            return "refused: each encoder's parameter needs a name (12 characters at most)";
        }
    }
    for (unsigned p = JIM_ENCODERS; p < JIM_PARAM_COUNT; p++) {
        if (e->params[p].name && !named(e->params[p].name)) {
            return "refused: a shift parameter's name is empty or over 12 characters";
        }
    }
    for (unsigned t = 0; t < JIM_TAP_COUNT; t++) {
        if (e->taps[t] && !named(e->taps[t])) {
            return "refused: a tap's name is empty or over 12 characters";
        }
    }
    if (e->kind == JIM_MODULE_SYNTH && (e->keys & (0xFFu << JIM_MKEY_S1))) {
        return "refused: the number keys are the shell's sound keys"; /* ADR 0009 */
    }
    return 0;
}

JIM_COLD static unsigned slot_unit(jim_slot slot)
{
    return slot == JIM_SLOT_SYNTH ? JIM_UNIT_SYNTH : slot == JIM_SLOT_DRUM ? JIM_UNIT_DRUM
           : slot == JIM_SLOT_INPUT ? JIM_UNIT_INPUT : JIM_UNIT_TAPE;
}

JIM_COLD static int is_channel(unsigned unit)
{
    return unit == JIM_UNIT_SYNTH || unit == JIM_UNIT_DRUM || unit == JIM_UNIT_INPUT;
}

JIM_COLD static void starting_values(unsigned unit, unsigned place, const jim_module *e)
{
    for (unsigned p = 0; p < JIM_PARAM_COUNT; p++) {
        view[unit][place].values[p] = (uint8_t)((e->params[p].initial * JIM_OS_VALUE_MAX + Q15_MAX / 2) / Q15_MAX);
    }
}

JIM_COLD static void record(unsigned unit, unsigned place, uint32_t bulk_bytes, const char *sample, uint32_t loaded);

JIM_COLD void jim_os_set_module(jim_slot slot, const jim_module *e, void *s, uint32_t size, void *bulk, uint32_t bulk_bytes)
{
    if ((unsigned)slot >= JIM_SLOTS) {
        return;
    }
    const unsigned unit = slot_unit(slot);
    const uint32_t want = slot == JIM_SLOT_TAPE ? JIM_MODULE_TAPE : slot == JIM_SLOT_INPUT ? JIM_MODULE_INPUT
                                                                                            : JIM_MODULE_SYNTH;
    const char *why = refusal(e);
    if (!why && (size < e->state_size || ((uintptr_t)s & (e->state_align - 1u)) != 0)) {
        why = "refused: state size or alignment";
    }
    if (!why && e->kind != want) { /* the drum slot: a synth */
        why = "refused: not a module of this slot's kind";
    }
    if (why) {
        jim_hal_log(JIM_LOG_ERROR, "module", why);
        return;
    }
    jim_hal_clear(s, (e->state_size + 31u) & ~31u);
    if (!e->bulk_size) {
        bulk = 0;
        bulk_bytes = 0;
    }
    bulk_bytes = bulk && bulk_bytes > e->bulk_size ? e->bulk_size : bulk ? bulk_bytes : 0u;
    /* `bulk` comes zeroed from the platform: tens of MB, which on the unit only memory DMA may clear (E40, E63) */
    const jim_module_config config = { .max_frames = JIM_OS_AUDIO_MAX, .bulk = bulk, .bulk_bytes = bulk_bytes,
                                       .idle_scratch = idle_scratch, .idle_scratch_bytes = idle_scratch_bytes,
                                       .samples = &library };
    e->init(s, &config);
    view[unit][0].module = e;
    view[unit][0].state = s;
    view[unit][0].bulk = bulk; /* the platform's: unalloc never frees it (ADR 0009: jim_os_slot_bulk reports it) */
    starting_values(unit, 0, e);
    record(unit, 0, bulk_bytes, 0, 0);
    if (push(CMD_SET, unit, 0, 0, e, s) != 0) {
        jim_hal_log(JIM_LOG_ERROR, "module", "set: the queue is full");
    }
}

JIM_COLD void jim_os_set_engine(const jim_module *e, void *s, uint32_t size)
{
    jim_os_set_module(JIM_SLOT_SYNTH, e, s, size, 0, 0);
}

JIM_COLD void jim_os_idle_scratch(void *p, uint32_t bytes)
{
    idle_scratch = p;
    idle_scratch_bytes = p ? bytes : 0u;
}

JIM_COLD void jim_os_memory_fast_more(void *fast, uint32_t bytes)
{
    jim_arena_init(&fast_more, fast, bytes);
}

JIM_COLD void jim_os_memory(void *fast, uint32_t fast_bytes, void *slow, uint32_t slow_bytes)
{
    /* first of all (the platform calls this before anything else): main-loop data in SDRAM isn't zeroed at start */
    jim_arena_init(&fast_more, 0, 0);
    for (unsigned u = 0; u < JIM_UNITS; u++) {
        instrument_count[u] = 0;
        for (unsigned p = 0; p < PLACES; p++) {
            records[u][p].bulk_bytes = records[u][p].sample_sum = 0;
            records[u][p].sample[0] = 0;
        }
    }
    jim_arena_init(&fast_arena, fast, fast_bytes);
    jim_arena_init(&slow_arena, slow, slow_bytes);
}

JIM_COLD int jim_os_catalogue_add(const jim_module *module)
{
    if (catalogue_count >= CATALOGUE || refusal(module)) {
        return -1;
    }
    catalogue[catalogue_count++] = module;
    return 0;
}

JIM_COLD unsigned jim_audio_catalogue(const jim_module *const **list)
{
    *list = catalogue;
    return catalogue_count;
}

JIM_COLD static void collect(void) /* frees what removed modules held, once the audio path has let go */
{
    for (unsigned i = 0; i < PENDING; i++) {
        if ((pending[i].state || pending[i].bulk) && jim_audio_reached(pending[i].mark)) {
            jim_arena_free(&fast_arena, pending[i].state);
            jim_arena_free(&slow_arena, pending[i].state);
            jim_arena_free(&slow_arena, pending[i].bulk);
            pending[i].state = pending[i].bulk = 0;
        }
    }
}

JIM_COLD void jim_audio_collect(void)
{
    collect();
}

JIM_COLD static void *alloc(uint32_t bytes, uint32_t align, int fast_first)
{
    void *p = fast_first ? jim_arena_alloc(&fast_arena, bytes, align) : 0;
    p = p || !fast_first ? p : jim_arena_alloc(&fast_more, bytes, align);
    p = p ? p : jim_arena_alloc(&slow_arena, bytes, align);
    if (p) {
        jim_hal_clear(p, (bytes + 31u) & ~31u);
    }
    return p;
}

JIM_COLD static void unalloc(void *p)
{
    jim_arena_free(&fast_arena, p); /* each ignores what isn't its own (the platform's memory too) */
    jim_arena_free(&fast_more, p);
    jim_arena_free(&slow_arena, p);
}


/* A FNV-1a checksum over `bytes` at `p`: whether a place's sample changed since it was loaded. Main loop. */
JIM_COLD static uint32_t sum_of(const void *p, uint32_t bytes)
{
    const uint8_t *b = p;
    uint32_t h = 0x811C9DC5u;
    for (uint32_t i = 0; b && i < bytes; i++) {
        h = (h ^ b[i]) * 0x01000193u;
    }
    return h;
}

JIM_COLD static uint32_t used_now(unsigned unit, unsigned place)
{
    const jim_module *e = view[unit][place].module;
    const uint32_t used = e && e->bulk_used && view[unit][place].bulk ? e->bulk_used(view[unit][place].state) : 0u;
    return used < records[unit][place].bulk_bytes ? used : records[unit][place].bulk_bytes;
}

/* init, then the library's sample into bulk (ADR 0009: before load), then load: a state before it joins the audio
 * graph. With a sample and no saved state the host calls load(state, NULL, sample_bytes, 0) (the Sampler lane). */
JIM_COLD static void prepare(const jim_module *e, void *state, void *bulk, uint32_t bulk_bytes, const void *data,
                             uint32_t bytes, uint16_t version, const char *sample, uint32_t *sample_bytes)
{
    const jim_module_config config = { .max_frames = JIM_OS_AUDIO_MAX, .bulk = bulk, .bulk_bytes = bulk_bytes,
                                       .idle_scratch = idle_scratch, .idle_scratch_bytes = idle_scratch_bytes,
                                       .samples = &library };
    e->init(state, &config);
    int32_t got = -1;
    if (sample && sample[0] && bulk) {
        got = jim_samples_read_named(sample, bulk, bulk_bytes);
        if (got < 0) {
            jim_hal_log(JIM_LOG_WARN, "module", "its sample isn't in the library");
        }
    }
    *sample_bytes = got > 0 ? (uint32_t)got : 0u;
    if (e->load && bytes && e->load(state, data, bytes, version) != 0) {
        jim_hal_log(JIM_LOG_WARN, "module", "it refused its saved state: its values only");
    } else if (e->load && !bytes && got > 0) {
        e->load(state, 0, (uint32_t)got, 0);
    }
}

/* A place's values: what the screen shows and the PARAM events, from q15 (JIM_OS_NO_VALUE: the shown value kept). */
JIM_COLD static void send_values(unsigned unit, unsigned place, const int16_t *values)
{
    const jim_module *e = view[unit][place].module;
    for (unsigned p = 0; e && p < JIM_PARAM_COUNT; p++) { /* endless controls have no value; unnamed ones aren't used */
        if (!e->params[p].name || (e->endless & (1u << p))) {
            continue;
        }
        q15 v = (q15)(view[unit][place].values[p] * Q15_MAX / JIM_OS_VALUE_MAX);
        if (values && values[p] != JIM_OS_NO_VALUE) {
            v = values[p] < 0 ? 0 : values[p];
            view[unit][place].values[p] = (uint8_t)((v * JIM_OS_VALUE_MAX + Q15_MAX / 2) / Q15_MAX);
        }
        const jim_event ev = { 0, JIM_EVENT_PARAM, 0, 0, (uint8_t)p, v };
        push(CMD_EVENT, unit, place, &ev, 0, 0);
    }
}

JIM_COLD static void record(unsigned unit, unsigned place, uint32_t bulk_bytes, const char *sample, uint32_t loaded)
{
    records[unit][place].bulk_bytes = bulk_bytes;
    jim_str_copy(records[unit][place].sample, sizeof records[unit][place].sample, loaded && sample ? sample : "");
    records[unit][place].sample_sum = loaded ? sum_of(view[unit][place].bulk, used_now(unit, place)) : 0u;
}

JIM_COLD int jim_os_insert(jim_unit unit, unsigned place, const jim_module *e)
{
    return jim_os_insert_loaded(unit, place, e, 0, 0, 0, 0, 0);
}

JIM_COLD int jim_os_insert_loaded(jim_unit unit, unsigned place, const jim_module *e, const int16_t *values,
                                  const void *data, uint32_t bytes, uint16_t version, const char *sample)
{
    collect();
    const char *why = refusal(e);
    if (!why && e->kind != JIM_MODULE_EFFECT) {
        why = "refused: only an effect goes in a chain";
    }
    if (!why && !is_channel(unit) && unit != JIM_UNIT_MASTER) {
        why = "refused: only a channel or the master has a chain";
    }
    if (!why && view_lengths[unit] >= JIM_CHAIN_MAX) {
        why = "refused: the chain is full";
    }
    if (!why && (place < 1u || place > view_lengths[unit] + 1u)) {
        why = "refused: no such place in the chain";
    }
    if (!why && head - tail + 1u + JIM_PARAM_COUNT > QUEUE) {
        why = "refused: busy, try again";
    }
    if (!why && jim_os_cpu_total() > INSERT_LIMIT) {
        why = "refused: over budget"; /* the guard: no room left in the audio time */
    }
    void *state = 0, *bulk = 0;
    if (!why) {
        state = alloc(e->state_size, e->state_align, 1);
        why = state ? 0 : "refused: no memory for its state";
    }
    if (!why && e->bulk_size) {
        bulk = alloc(e->bulk_size, 32u, 0); /* none: the module runs without, as the ABI allows */
    }
    if (why) {
        unalloc(state);
        jim_hal_log(JIM_LOG_ERROR, "module", why);
        return -1;
    }
    uint32_t loaded;
    prepare(e, state, bulk, bulk ? e->bulk_size : 0u, data, bytes, version, sample, &loaded);
    for (unsigned i = view_lengths[unit]; i >= place; i--) { /* make room in the view */
        view[unit][i + 1u] = view[unit][i];
        records[unit][i + 1u] = records[unit][i];
    }
    view_lengths[unit]++;
    view[unit][place].module = e;
    view[unit][place].state = state;
    view[unit][place].bulk = bulk;
    view[unit][place].bypassed = 0;
    static uint32_t inserts;
    view[unit][place].added = ++inserts;
    starting_values(unit, place, e);
    record(unit, place, bulk ? e->bulk_size : 0u, sample, loaded);
    push(CMD_INSERT, unit, place, 0, e, state);
    send_values(unit, place, values); /* it starts where its screen does */
    char line[48];
    jim_str_copy(line, sizeof line, "added ");
    jim_str_append(line, sizeof line, e->name);
    jim_hal_log(JIM_LOG_INFO, "module", line);
    return 0;
}

JIM_COLD int jim_os_remove(jim_unit unit, unsigned place)
{
    collect();
    if ((unsigned)unit >= JIM_UNITS || place < 1u || place > view_lengths[unit] || queue_full()) {
        return -1;
    }
    unsigned slot = PENDING;
    for (unsigned i = 0; i < PENDING && slot == PENDING; i++) {
        slot = !pending[i].state && !pending[i].bulk ? i : PENDING;
    }
    if (slot == PENDING) {
        return -1; /* too many removals still in flight: try again in a moment */
    }
    push(CMD_REMOVE, unit, place, 0, 0, 0);
    pending[slot].state = view[unit][place].state;
    pending[slot].bulk = view[unit][place].bulk;
    pending[slot].mark = head;
    for (unsigned i = place; i < view_lengths[unit]; i++) {
        view[unit][i] = view[unit][i + 1u];
        records[unit][i] = records[unit][i + 1u];
    }
    view[unit][view_lengths[unit]].module = 0;
    view_lengths[unit]--;
    for (unsigned u = 0; u < JIM_UNITS; u++) { /* room again, maybe: the bypassed get another go (the guard) */
        for (unsigned p = 1; p <= view_lengths[u]; p++) {
            if (view[u][p].bypassed && !queue_full()) {
                const jim_event on = { 0, JIM_EVENT_PARAM, 0, 0, 0, 0 };
                push(CMD_BYPASS, u, p, &on, 0, 0);
                view[u][p].bypassed = 0;
            }
        }
    }
    return 0;
}

JIM_COLD int jim_os_bypassed(jim_unit unit, unsigned place)
{
    return (unsigned)unit < JIM_UNITS && place >= 1u && place <= view_lengths[unit] && view[unit][place].bypassed;
}

JIM_COLD const jim_module *jim_audio_guard(void)
{
    static uint32_t seen, mark;
    static int waiting;
    if (waiting) {
        if (!jim_audio_reached(mark)) {
            return 0; /* the last bypass hasn't reached the audio path: its overloads don't count */
        }
        waiting = 0;
        seen = overloads_at_bypass; /* overloads after the bypass took effect count */
    }
    if (overloads == seen || queue_full()) {
        return 0;
    }
    seen = overloads;
    unsigned best_u = 0, best_p = 0;
    for (unsigned u = 0; u < JIM_UNITS; u++) {
        for (unsigned p = 1; p <= view_lengths[u]; p++) {
            if (!view[u][p].bypassed && (!best_p || view[u][p].added > view[best_u][best_p].added)) {
                best_u = u;
                best_p = p;
            }
        }
    }
    if (!best_p) {
        return 0; /* nothing to bypass: the sources alone are too much */
    }
    const jim_event off = { 0, JIM_EVENT_PARAM, 1, 0, 0, 0 };
    push(CMD_BYPASS, best_u, best_p, &off, 0, 0);
    view[best_u][best_p].bypassed = 1;
    mark = jim_audio_mark();
    waiting = 1;
    char line[48];
    jim_str_copy(line, sizeof line, "over budget: bypassed ");
    jim_str_append(line, sizeof line, view[best_u][best_p].module->name);
    jim_hal_log(JIM_LOG_WARN, "audio", line);
    return view[best_u][best_p].module;
}

JIM_COLD int jim_os_move(jim_unit unit, unsigned place, int delta)
{
    if ((unsigned)unit >= JIM_UNITS || (delta != -1 && delta != 1) || place < 1u || place > view_lengths[unit]) {
        return -1;
    }
    const unsigned other = delta < 0 ? place - 1u : place + 1u;
    if (other < 1u || other > view_lengths[unit] || queue_full()) {
        return -1;
    }
    const unsigned first = place < other ? place : other;
    push(CMD_SWAP, unit, first, 0, 0, 0); /* the audio path swaps `first` and the one after it */
    const struct jim_view_place t = view[unit][first];
    view[unit][first] = view[unit][first + 1u];
    view[unit][first + 1u] = t;
    char held[sizeof records[0][0]];
    uint8_t *a = (uint8_t *)&records[unit][first], *b = (uint8_t *)&records[unit][first + 1u];
    for (unsigned i = 0; i < sizeof held; i++) { /* the records follow their places */
        held[i] = (char)a[i];
        a[i] = b[i];
        b[i] = (uint8_t)held[i];
    }
    return 0;
}

JIM_COLD int jim_os_set_source(jim_unit channel, const jim_module *e, const int16_t *values, const void *data,
                               uint32_t bytes, uint16_t version, const char *sample)
{
    collect();
    const char *why = refusal(e);
    if (!why && e->kind != JIM_MODULE_SYNTH) {
        why = "refused: a channel's source is a synth";
    }
    if (!why && channel != JIM_UNIT_SYNTH && channel != JIM_UNIT_DRUM) {
        why = "refused: only the synth and drum channels change their source";
    }
    if (!why && (e->state_align > 32u || head - tail + 2u + JIM_PARAM_COUNT > QUEUE)) {
        why = e->state_align > 32u ? "refused: state alignment over 32" : "refused: busy, try again";
    }
    unsigned slot = PENDING;
    for (unsigned i = 0; !why && i < PENDING && slot == PENDING; i++) {
        slot = !pending[i].state && !pending[i].bulk ? i : PENDING;
    }
    if (!why && slot == PENDING) {
        why = "refused: busy, try again"; /* too many changes still in flight */
    }
    void *state = 0, *bulk = 0;
    if (!why) {
        state = alloc(e->state_size, e->state_align, 1);
        why = state ? 0 : "refused: no memory for its state";
    }
    if (!why && e->bulk_size) {
        bulk = alloc(e->bulk_size, 32u, 0); /* none: the module runs without, as the ABI allows */
    }
    if (why) {
        unalloc(state);
        jim_hal_log(JIM_LOG_ERROR, "module", why);
        return -1;
    }
    uint32_t loaded;
    prepare(e, state, bulk, bulk ? e->bulk_size : 0u, data, bytes, version, sample, &loaded);
    if (view[channel][0].module) { /* the old source: its notes stop now; its memory goes once the audio has let go */
        const jim_event stop = { 0, JIM_EVENT_STOP, 0, 0, 0, 0 };
        push(CMD_EVENT, channel, 0, &stop, 0, 0);
        pending[slot].state = view[channel][0].state; /* the platform's own memory is never freed (unalloc) */
        pending[slot].bulk = view[channel][0].bulk;
    }
    push(CMD_SET, channel, 0, 0, e, state);
    pending[slot].mark = head;
    view[channel][0].module = e;
    view[channel][0].state = state;
    view[channel][0].bulk = bulk;
    starting_values(channel, 0, e);
    record(channel, 0, bulk ? e->bulk_size : 0u, sample, loaded);
    send_values(channel, 0, values);
    char line[48];
    jim_str_copy(line, sizeof line, "source: ");
    jim_str_append(line, sizeof line, e->name);
    jim_hal_log(JIM_LOG_INFO, "module", line);
    return 0;
}

JIM_COLD void jim_os_set_values(jim_unit unit, unsigned place, const int16_t values[JIM_PARAM_COUNT])
{
    if ((unsigned)unit < JIM_UNITS && place < PLACES && view[unit][place].module &&
        head - tail + JIM_PARAM_COUNT <= QUEUE) {
        send_values(unit, place, values);
    }
}

JIM_COLD int jim_os_instrument_add(jim_unit channel, const jim_module *e)
{
    if ((channel != JIM_UNIT_SYNTH && channel != JIM_UNIT_DRUM) || refusal(e) || e->kind != JIM_MODULE_SYNTH ||
        instrument_count[channel] >= INSTRUMENTS) {
        return -1;
    }
    instruments[channel][instrument_count[channel]++] = e;
    return 0;
}

JIM_COLD unsigned jim_os_instruments(jim_unit channel, const jim_module *const **list)
{
    if ((unsigned)channel >= JIM_UNITS) {
        return 0;
    }
    *list = instruments[channel];
    return instrument_count[channel];
}

JIM_COLD const void *jim_os_slot_bulk(jim_unit unit, unsigned place, uint32_t *bytes)
{
    const int there = (unsigned)unit < JIM_UNITS && place < PLACES && view[unit][place].module;
    if (bytes) {
        *bytes = there ? records[unit][place].bulk_bytes : 0u;
    }
    return there ? view[unit][place].bulk : 0;
}

JIM_COLD const char *jim_os_slot_sample(jim_unit unit, unsigned place)
{
    return (unsigned)unit < JIM_UNITS && place < PLACES ? records[unit][place].sample : "";
}

JIM_COLD int jim_os_slot_sample_changed(jim_unit unit, unsigned place)
{
    if ((unsigned)unit >= JIM_UNITS || place >= PLACES || !view[unit][place].module) {
        return 0;
    }
    const uint32_t used = used_now(unit, place);
    return used && (!records[unit][place].sample[0] ||
                    sum_of(view[unit][place].bulk, used) != records[unit][place].sample_sum);
}

JIM_COLD void jim_os_slot_sample_saved(jim_unit unit, unsigned place, const char *name)
{
    if ((unsigned)unit < JIM_UNITS && place < PLACES && view[unit][place].module) {
        jim_str_copy(records[unit][place].sample, sizeof records[unit][place].sample, name ? name : "");
        records[unit][place].sample_sum = sum_of(view[unit][place].bulk, used_now(unit, place));
    }
}

JIM_COLD unsigned jim_os_chain_length(jim_unit unit)
{
    return (unsigned)unit < JIM_UNITS ? view_lengths[unit] : 0u;
}

JIM_COLD const jim_module *jim_os_slot_module(jim_unit unit, unsigned place)
{
    return (unsigned)unit < JIM_UNITS && place < PLACES ? view[unit][place].module : 0;
}

JIM_COLD uint8_t *jim_audio_values(jim_unit unit, unsigned place)
{
    return (unsigned)unit < JIM_UNITS && place < PLACES && view[unit][place].module ? view[unit][place].values : 0;
}

JIM_COLD const jim_module *jim_audio_module(jim_slot slot)
{
    return (unsigned)slot < JIM_SLOTS ? view[slot_unit(slot)][0].module : 0;
}

/* A place's state for its module's draw (reading) or idle (ABI 3), from the main loop. The view's, which is the audio
 * path's once the queue is drained: until then the module may not have handled its latest events (E90). */
JIM_COLD const void *jim_audio_slot_state(jim_unit unit, unsigned place)
{
    return (unsigned)unit < JIM_UNITS && place < PLACES && view[unit][place].module ? view[unit][place].state : 0;
}

JIM_COLD void *jim_audio_slot_state_idle(jim_unit unit, unsigned place)
{
    return (unsigned)unit < JIM_UNITS && place < PLACES && view[unit][place].module ? view[unit][place].state : 0;
}

JIM_COLD int jim_audio_send(jim_slot slot, const jim_event *event)
{
    return (unsigned)slot < JIM_SLOTS ? push(CMD_EVENT, slot_unit(slot), 0, event, 0, 0) : -1;
}

JIM_COLD int jim_audio_send_to(jim_unit unit, unsigned place, const jim_event *event)
{
    return (unsigned)unit < JIM_UNITS && place < PLACES ? push(CMD_EVENT, unit, place, event, 0, 0) : -1;
}

JIM_COLD uint32_t jim_os_cpu(jim_unit unit, unsigned place)
{
    const uint32_t hz = jim_hal_cycles_hz(), frames = window_done;
    if ((unsigned)unit >= JIM_UNITS || place >= PLACES || !hz || !frames) {
        return 0;
    }
    /* per mille of the window's audio time: cycles / (frames * hz / rate) * 1000, kept in 32 bits */
    const uint32_t per_frame = hz / JIM_SAMPLE_RATE; /* 9070 at 400 MHz */
    const uint32_t budget = per_frame * frames;       /* 4e8 a second: fits */
    return budget >= 1000u ? cycles_last[unit][place] / (budget / 1000u) : 0u;
}

JIM_COLD uint32_t jim_os_cpu_total(void)
{
    uint32_t total = 0;
    for (unsigned u = 0; u < JIM_UNITS; u++) {
        for (unsigned p = 0; p < PLACES; p++) {
            total += jim_os_cpu((jim_unit)u, p);
        }
    }
    return total;
}

/* ---- the audio path ---- */

static void apply(uint32_t t)
{
    const unsigned i = t & (QUEUE - 1u), unit = queue[i].unit, place = queue[i].place;
    if (unit >= JIM_UNITS || place >= PLACES) {
        return;
    }
    switch (queue[i].command) {
    case CMD_EVENT:
        if (graph[unit][place].module) {
            graph[unit][place].module->handle_event(graph[unit][place].state, &queue[i].event);
        }
        break;
    case CMD_SET:
        graph[unit][0].module = queue[i].module;
        graph[unit][0].state = queue[i].state;
        break;
    case CMD_INSERT:
        if (lengths[unit] < JIM_CHAIN_MAX && place >= 1u && place <= lengths[unit] + 1u) {
            for (unsigned p = lengths[unit]; p >= place; p--) {
                graph[unit][p + 1u] = graph[unit][p];
                cycles_now[unit][p + 1u] = cycles_now[unit][p];
            }
            lengths[unit]++;
            graph[unit][place].module = queue[i].module;
            graph[unit][place].state = queue[i].state;
            graph[unit][place].bypassed = 0;
            cycles_now[unit][place] = 0;
        }
        break;
    case CMD_REMOVE:
        if (place >= 1u && place <= lengths[unit]) {
            for (unsigned p = place; p < lengths[unit]; p++) {
                graph[unit][p] = graph[unit][p + 1u];
                cycles_now[unit][p] = cycles_now[unit][p + 1u];
            }
            graph[unit][lengths[unit]].module = 0;
            cycles_now[unit][lengths[unit]] = 0;
            lengths[unit]--;
        }
        break;
    case CMD_SWAP:
        if (place >= 1u && place < lengths[unit]) {
            const place_t swapped = graph[unit][place];
            graph[unit][place] = graph[unit][place + 1u];
            graph[unit][place + 1u] = swapped;
            const uint32_t c = cycles_now[unit][place];
            cycles_now[unit][place] = cycles_now[unit][place + 1u];
            cycles_now[unit][place + 1u] = c;
        }
        break;
    case CMD_BYPASS:
        if (place >= 1u && place <= lengths[unit]) {
            graph[unit][place].bypassed = queue[i].event.note;
            over_run = 0;
            overloads_at_bypass = overloads;
        }
        break;
    default:
        break;
    }
}

/* One place's process, timed. */
static void run(unsigned unit, unsigned place, const q31 *il, const q31 *ir, q31 *ol, q31 *or_, uint32_t n)
{
    const uint32_t t0 = jim_hal_cycles();
    graph[unit][place].module->process(graph[unit][place].state, il, ir, ol, or_, n);
    cycles_now[unit][place] += jim_hal_cycles() - t0;
}

/* A channel into `l`/`r` (n frames, at `done` frames into the block): its source, then its inserts; 0 if silent. */
static int channel(unsigned unit, q31 *l, q31 *r, uint32_t n, uint32_t done)
{
    if (unit == JIM_UNIT_INPUT) {
        if (!monitor || in_frames < done + n) {
            return 0;
        }
        if (graph[unit][0].module) {
            run(unit, 0, in_left + done, in_right + done, l, r, n);
        } else {
            for (uint32_t i = 0; i < n; i++) { /* no input module: the input as it comes */
                l[i] = in_left[done + i];
                r[i] = in_right[done + i];
            }
        }
    } else if (graph[unit][0].module) {
        run(unit, 0, 0, 0, l, r, n);
    } else {
        return 0;
    }
    for (unsigned p = 1; p <= lengths[unit]; p++) {
        if (!graph[unit][p].bypassed) {
            run(unit, p, l, r, l, r, n);
        }
    }
    return 1;
}

void jim_os_audio(q31 *left, q31 *right, uint32_t frames)
{
    const uint32_t start = jim_hal_cycles();
    for (uint32_t t = tail; t != head; t++) {
        apply(t);
        __asm__ volatile("" ::: "memory");
        tail = t + 1u;
    }
    static q31 tmp_left[CHUNK], tmp_right[CHUNK];
    uint32_t done = 0;
    while (done < frames) {
        const uint32_t n = frames - done < CHUNK ? frames - done : CHUNK;
        q31 *l = left + done, *r = right + done;
        int heard = 0;
        for (unsigned unit = JIM_UNIT_SYNTH; unit <= JIM_UNIT_INPUT; unit++) {
            if (!heard) {
                heard = channel(unit, l, r, n, done); /* the first channel heard renders in place */
            } else if (channel(unit, tmp_left, tmp_right, n, done)) {
                for (uint32_t i = 0; i < n; i++) { /* the others are added, with saturation */
                    l[i] = q31_add_sat(l[i], tmp_left[i]);
                    r[i] = q31_add_sat(r[i], tmp_right[i]);
                }
            }
        }
        if (!heard) {
            for (uint32_t i = 0; i < n; i++) {
                l[i] = r[i] = 0;
            }
        }
        if (graph[JIM_UNIT_TAPE][0].module) { /* the tape hears the channels, in place (ADR 0007) */
            run(JIM_UNIT_TAPE, 0, l, r, l, r, n);
        }
        for (unsigned p = 1; p <= lengths[JIM_UNIT_MASTER]; p++) {
            if (!graph[JIM_UNIT_MASTER][p].bypassed) {
                run(JIM_UNIT_MASTER, p, l, r, l, r, n);
            }
        }
        done += n;
    }
    /* the guard: this block's share of its real time (cycles a frame: the clock over the sample rate) */
    const uint32_t per_frame = jim_hal_cycles_hz() / JIM_SAMPLE_RATE;
    if (per_frame && jim_hal_cycles() - start > frames * per_frame / 10u * GUARD_SHARE) {
        if (++over_run >= GUARD_BLOCKS) {
            over_run = 0;
            overloads = overloads + 1u;
        }
    } else {
        over_run = 0;
    }
    window_frames += frames;
    if (window_frames >= WINDOW_FRAMES) { /* publish the window's cycles (ADR 0008) */
        for (unsigned u = 0; u < JIM_UNITS; u++) {
            for (unsigned p = 0; p < PLACES; p++) {
                cycles_last[u][p] = cycles_now[u][p];
                cycles_now[u][p] = 0;
            }
        }
        window_done = window_frames;
        window_frames = 0;
    }
}
