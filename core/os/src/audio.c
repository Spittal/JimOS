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
#include "albumname.h"
#include "log.h"
#include "services.h"
#include "modules.h"
#include "song.h"
#include "jim/store.h"

#include "arena.h"
#include "memory.h"
#include "clock.h"
#include "state.h"
#include "jim/hal.h"

#define CHUNK 64u /* frames a pass: the working buffers are this long (ADR 0008: 1 KB of L1) */
/* The main loop's commands to the audio path; a power of two. 64 on the unit, where the audio path drains it while the
 * main loop waits for room (room_for). Where the audio is rendered between the main loop's passes instead (the
 * simulator) nothing drains it meanwhile, and the places filled at start plus a session's first commands need more
 * (E280). */
#if defined(__bfin__)
#define QUEUE 64u
#else
#define QUEUE 128u
#endif
#define PLACES JIM_PLACES
#define CATALOGUE 48u /* every installed module but the instruments (E344: the default set and two loaded filled 32) */
#define INSTALLED 64u /* config.installed: every module given, each once */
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
    uint16_t values[JIM_PARAM_COUNT];
    uint8_t bypassed; /* the guard's */
    uint8_t off;      /* the player's (jim_os_set_off): the audio path's bypassed is either */
    uint32_t added; /* when it was inserted (a count): the guard bypasses the newest first */
} view[JIM_UNITS][PLACES] MAIN_LOOP_DATA; /* main loop only: SDRAM (cleared once, at the first jim_os_memory) */
static int view_ready; /* L1 .bss, zeroed at start: whether `view` has been cleared */
static uint32_t inserts; /* the count `added` takes: an effect inserted, the master put (E332) */

/* E332: the first place of a unit the guard may bypass: an effect's (1), and for the master its place 0 too (the
 * master, decision 5 of 2026-12-10: "the same overload protection (bypass) as effects"), when it has a process(). */
static unsigned guarded_first(unsigned unit)
{
    return unit == JIM_UNIT_MASTER ? 0u : 1u;
}
static uint8_t view_lengths[JIM_UNITS];
/* ADR 0009: each place's big memory's size, and the library sample loaded into it (its name, and a checksum of what
 * the module said it uses, so saving knows whether it changed). */
static struct {
    uint32_t bulk_bytes, sample_sum;
    char sample[JIM_SAMPLE_PATH_MAX + 1u]; /* its path on the drive (E139) */
} records[JIM_UNITS][PLACES] MAIN_LOOP_DATA;
JIM_COLD static int put_finish(unsigned unit, unsigned place, const jim_module *e, void *state, void *bulk,
                               uint32_t bulk_bytes, const int16_t *values, const char *sample, uint32_t loaded);
JIM_COLD static int put_or_free(unsigned unit, unsigned place, const jim_module *e, void *state, void *bulk,
                                uint32_t bulk_bytes, const int16_t *values, const char *sample, uint32_t loaded);
JIM_COLD static void load_step(void);
JIM_COLD static void unstage(void);
/* E139: the source whose sample is still being read (one at a time): prepared, not yet in the graph or the view. */
#define STAGED_STATE_MAX 1024u /* a saved state carried meanwhile (a sound's, at most JIM_STATE_MAX) */
static struct {
    unsigned unit, place;
    const jim_module *e;
    void *state, *bulk;
    uint32_t bulk_bytes, got, bytes;
    uint16_t version, pieces;
    uint8_t has_values;
    int16_t values[JIM_PARAM_COUNT];
    _Alignas(8) uint8_t data[STAGED_STATE_MAX]; /* load() reads it as its own struct: aligned (SOUND22's crash) */
    char sample[JIM_SAMPLE_PATH_MAX + 1u];
} staged MAIN_LOOP_DATA;
static uint8_t staged_on;

/* The instruments a channel may hold (the Presets lane's browser). */
#define INSTRUMENTS 16u
static const jim_module *instruments[JIM_UNITS][INSTRUMENTS] MAIN_LOOP_DATA;
static unsigned instrument_count[JIM_UNITS] MAIN_LOOP_DATA;

enum { CMD_EVENT, CMD_SET, CMD_INSERT, CMD_REMOVE, CMD_SWAP, CMD_BYPASS, CMD_ROUTE, CMD_LOAD, CMD_MOVE, CMD_RETARGET };
/* Loads into a live state (a multitrack's, a mixer's: live_loadable): the bytes wait here until the audio path has used
 * them. */
#define LIVE_LOADS 4u
static struct {
    _Alignas(8) uint8_t data[JIM_STATE_LIVE_MAX]; /* load() reads it as its own struct */
    uint32_t bytes, mark;
    uint16_t version;
    uint8_t busy;
} live_loads[LIVE_LOADS] MAIN_LOOP_DATA;

static struct {
    uint8_t command, unit, place;
    jim_event event;
    const jim_module *module;
    void *state;
} queue[QUEUE];
static volatile uint32_t head, tail; /* head: written by the producer only; tail: by the consumer only */

static const q31 *in_left, *in_right; /* E80: this block's input, if the platform has one */
/* ADR 0009: the tempo. The counter is the audio path's; the state's tempo and rate set it (ADR 0012). */
static jim_clock_counter clock_counter;
/* ADR 0012: the core's state. `work` is the audio path's, changed only by jim_state_reduce; what modules read is the
 * transport service's state (E257: jim_service_transport, services.c), published from it before each chunk under its
 * serial. The actions posted: the main loop's in a ring (one writer, one reader: the audio path interrupts it), the
 * audio path's in a list it drains itself. */
static jim_state_work work;
/* E246: the input channel's state, the core's own, published with it (under its serial: jim_audio_input); modules
 * read the input service's (jim_service_input), written at the same moment. */
static jim_input_state shared_input;
static uint32_t input_level; /* the input channel's peak, held (level_of), Q31 */
static uint32_t output_level; /* the master's, the same way, once a module may read it (output_metered) */
static volatile uint8_t output_metered;
static volatile uint8_t levels_metered; /* E356: the levels service's, once a module may read it */
/* An input's TAKE for the main loop (jim_audio_take): the id, then the count moved on (the audio path's writes). */
static volatile int32_t take_id;
static volatile uint32_t take_count;
/* A SET_SAFE_AREA for the main loop (jim_audio_safe_area), the same way. */
static volatile int32_t safe_value;
static volatile uint32_t safe_count;
/* E212: a radio tune or seek for the main loop (jim_audio_radio_request), the same way: its type and value. */
static volatile int32_t radio_value;
static volatile uint8_t radio_type;
static volatile uint32_t radio_count;
/* E278: a time for the real-time clock, for the main loop (jim_audio_time_set), the same way. */
static volatile int32_t clock_value;
static volatile uint32_t clock_count;
#define ACTIONS 16u
/* In big memory (SDRAM on the unit): the audio path reads them only when one was posted (L1 has no room: E141) */
static jim_action main_actions[ACTIONS] MAIN_LOOP_DATA;
static volatile uint32_t actions_head, actions_tail; /* head: the main loop's; tail: the audio path's */
static jim_action audio_actions[ACTIONS] MAIN_LOOP_DATA;
static uint32_t audio_action_count;
static volatile uint8_t in_audio; /* jim_os_audio running: a post is the audio path's */
static void *audio_scratch; /* config.audio_scratch */
static uint32_t audio_scratch_bytes;
/* E357: the send buses, a chunk each side (1 KB): taken from the modules' fast memory (big if none) when a send
 * effect is first put, and kept (L1 bank A has no room for them); null until then. */
typedef q31 send_buses_t[JIM_SENDS][2][CHUNK];
static send_buses_t *send_bus;

/* The send buses, taken now if they haven't been (main loop: put); 0, or -1 if there is no memory for them. */
JIM_COLD static int make_send_buses(void)
{
    if (!send_bus) {
        send_bus = jim_mem_state(-1, (uint32_t)sizeof(send_buses_t), 32u);
    }
    return send_bus ? 0 : -1;
}

/* The multitrack's tracks (ADR 0009; E285: the tracks service's, services.c's jim_service_tracks): chunk-long mono
 * buffers, allocated with the first module that declares the capability. */
#define TRACKS_MAX JIM_TRACKS_MAX
static q31 *tracks[TRACKS_MAX];
static uint8_t track_count;
/* E281: whether a unit's source hears the platform's input in process(): an instrument whose manifest declares the
 * capability "input" (a sampler). The main loop's to write, when it sets the source; the audio path reads it (a byte: a source set a
 * block later than this is harmless, a synth ignores an input and a sampler takes none). */
static uint8_t hears[JIM_UNITS];
JIM_COLD static int hears_input(const jim_module *e)
{
    return e && (e->kind == JIM_MODULE_SYNTH || e->kind == JIM_MODULE_DRUM) &&
           (jim_os_module_declared(e) & JIM_MODFILE_CAP_INPUT) != 0;
}
static uint8_t flush[JIM_UNITS]; /* a note effect turned off: its last notes go to the source at the next chunk */
/* ADR 0009, modulation (the audio path's): each modulator's target (unit, place, parameter), the target's base value
 * (what the player set: the last PARAM it was sent) and what was last sent. Once a chunk each modulator's offset is
 * added to the base, saturated, and sent when it changed. The channels' and the master's: index 0-2, 3. */
typedef struct {
    uint8_t unit, place, to; /* `to`: the parameter + 1; 0: no target (zeroed at start: none) */
    q15 base, last;
} route_t;
static route_t routes[4][JIM_MODS_MAX];
/* The main loop's copy of the targets, following places as the audio path's do (follow_places): what a sound saves
 * (jim_os_route_of). `to` as above. */
static struct {
    uint8_t unit, place, to;
} view_routes[4][JIM_MODS_MAX] MAIN_LOOP_DATA;
static uint8_t modulators_in; /* how many modulators the graph holds: none, no pass */
static uint32_t in_frames;

/* Module memory by role (memory.h, docs/memory.md). A role's source whose state landed outside its fast share (it was
 * held by the one before, being let go) is moved into it once it is free: the audio path copies it between chunks
 * (CMD_MOVE), the main loop leaves the module alone meanwhile (no idle, no background) and then frees the old copy. */
static struct {
    void *from, *to;
    const jim_module *e;
    uint32_t mark;
    uint8_t on;
} moving[JIM_MEM_ROLES] MAIN_LOOP_DATA;
static const jim_module *unmovable[JIM_MEM_ROLES] MAIN_LOOP_DATA; /* a pointer into its own state: stays put */
/* A module waiting for its role's big share, held by the one before until the audio path lets it go: put then. */
static struct {
    unsigned unit, place;
    const jim_module *e;
    uint8_t has_values;
    int16_t values[JIM_PARAM_COUNT];
    uint32_t bytes;
    uint16_t version;
    _Alignas(8) uint8_t data[STAGED_STATE_MAX];
    char sample[JIM_SAMPLE_PATH_MAX + 1u];
} held_for MAIN_LOOP_DATA;
static uint8_t held_for_on;
static jim_motion motion; /* M7: the unit's motion, for modules given it (E272: "motion"; follow_motion) */
/* ADR 0010, M7: the album. Its recording lives in storage (streamed as it grows); the recorder's memory is a
 * ring over it (the album service's state, E285: services.c's jim_service_album, read by the recorder a few times a
 * block): filled behind the head while recording (streamed out), ahead of the playhead otherwise (read in).
 * album_load: a recording to read back at start (its length and overview first). */
#define album_window jim_service_album
static struct {
    const jim_module *module;
    void *state;
    uint32_t length; /* frames of the recording in storage (0: none) */
    int pending;     /* its length and overview still to read at start */
    /* the stream out while recording, and its end */
    int stream, tried, ending, written, full;
    uint32_t sent, kept; /* sent: taken by storage; kept: what it holds once full */
    /* E362: the recorder's name in the WAV, a LIST/INFO chunk after the audio: what the file in storage holds, and
     * the chunk being written at a save's end (its bytes, how many are taken) */
    char wav_name[JIM_ALBUM_NAME_MAX + 1u], saving_name[JIM_ALBUM_NAME_MAX + 1u];
    uint32_t tail_bytes, tail_at;
    int tail_set;
    /* and the name in the recorder's saved state beside it (state_known: the recorder told it since it was put) */
    char state_name[JIM_ALBUM_NAME_MAX + 1u];
    int state_known;
} album_load MAIN_LOOP_DATA; /* not loaded: set when the recorder is put (below), nothing before */
static void *idle_scratch; /* E101 */
static uint32_t idle_scratch_bytes;
static const jim_module *catalogue[CATALOGUE] MAIN_LOOP_DATA; /* main loop only; catalogue_count guards it */
static unsigned catalogue_count;
static struct {
    void *state, *bulk;
    uint32_t mark;
} pending[PENDING] MAIN_LOOP_DATA; /* main loop only; cleared by jim_os_memory, which comes first */

/* CPU (ADR 0008): cycles per place, summed over a window of a second of audio, then published for the main loop. */
#if defined(__bfin__)
#define L1_BANK_A __attribute__((section(".l1a_bss"))) /* op1.ld: bank A's .bss (bank A2, the core's, is full) */
#else
#define L1_BANK_A
#endif
static uint32_t cycles_now[JIM_UNITS][PLACES] L1_BANK_A; /* the audio path's, every run: L1 */
static uint32_t cycles_last[JIM_UNITS][PLACES] MAIN_LOOP_DATA; /* written once a window; read after window_done */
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

int jim_audio_in_path(void)
{
    return in_audio;
}

static int post_from(const jim_action *a, uint8_t from)
{
    jim_action x = *a;
    x.from = from;
    if (in_audio) {
        if (audio_action_count >= ACTIONS) {
            return -1;
        }
        audio_actions[audio_action_count++] = x;
        return 0;
    }
    const uint32_t h = actions_head;
    if (h - actions_tail >= ACTIONS) {
        return -1;
    }
    main_actions[h & (ACTIONS - 1u)] = x;
    __asm__ volatile("" ::: "memory"); /* written before the audio path can see it */
    actions_head = h + 1u;
    return 0;
}

/* A service's request (services.c; ADR 0020), from the main loop or the audio path (a module's event): an action,
 * the reducer's to decide; `from` who asked (the transport's changed_by: a module's `who`, 0 the core). */
int jim_audio_request_from(uint8_t type, int32_t value, uint8_t from)
{
    const jim_action a = { type, 0, 0, value };
    return type && type < JIM_ACTION_HOST_COUNT ? post_from(&a, from) : -1;
}

int jim_audio_request(uint8_t type, int32_t value)
{
    return jim_audio_request_from(type, value, 0);
}

JIM_COLD int jim_audio_post(uint8_t type, int32_t value)
{
    const jim_action a = { type, 0, 0, value };
    return type && type < JIM_ACTION_HOST_COUNT ? post_from(&a, 0) : -1;
}

/* E283: a whole row of a channel's expression, left here by the main loop for the reducer
 * (JIM_ACTION_HOST_EXPRESSION_ALL): a sound loaded. Written again before the reducer took it: the later row wins, and
 * its own action follows. */
static volatile q15 style_staged[JIM_EXPRESSION_CHANNELS][JIM_EXPRESSION_MAX] MAIN_LOOP_DATA;

/* E292: the synth channel's shapes staged likewise: a module's request (JIM_SHAPES_ASKED), a sound's
 * (JIM_SHAPES_SOUND). The reducer checks what it takes: a shape half written when the audio path came by is refused
 * there, and its own action follows. */
static jim_play_shapes shapes_staged[JIM_SHAPES_STAGED] MAIN_LOOP_DATA;

/* E283: a channel's whole expression asked for at once (a sound loaded; main loop): `count` values, the rest of the
 * row as it is; E292: for the synth channel its shapes too (`shapes`; null: as they are). 0, or -1 (the actions'
 * queue full: again next pass). */
JIM_COLD int jim_audio_expression_all(unsigned channel, const q15 *values, unsigned count, const jim_play_shapes *shapes)
{
    if (channel >= JIM_EXPRESSION_CHANNELS) {
        return -1;
    }
    for (unsigned i = 0; i < JIM_EXPRESSION_MAX; i++) {
        style_staged[channel][i] = i < count ? values[i] : jim_service_expression[channel].setting[i];
    }
    if (channel == 0) {
        shapes_staged[JIM_SHAPES_SOUND] = shapes ? *shapes : jim_service_play_shapes;
    }
    __asm__ volatile("" ::: "memory");
    return jim_audio_post(JIM_ACTION_HOST_EXPRESSION_ALL, (int32_t)channel);
}

JIM_COLD int jim_audio_play_curve(const jim_curve *curve)
{
    shapes_staged[JIM_SHAPES_ASKED].curve = *curve;
    __asm__ volatile("" ::: "memory");
    return jim_audio_post(JIM_ACTION_HOST_PLAY_CURVE, 0);
}

JIM_COLD int jim_audio_play_tuning(const jim_tuning *tuning)
{
    shapes_staged[JIM_SHAPES_ASKED].tuning = *tuning;
    __asm__ volatile("" ::: "memory");
    return jim_audio_post(JIM_ACTION_HOST_PLAY_TUNING, 0);
}

JIM_COLD void jim_audio_state(jim_transport_status *out)
{
    uint32_t before;
    do {
        before = jim_service_transport.serial;
        __asm__ volatile("" ::: "memory");
        *out = jim_service_transport;
        __asm__ volatile("" ::: "memory");
    } while ((before & 1u) || before != jim_service_transport.serial);
}

JIM_COLD void jim_audio_input(jim_input_state *out)
{
    uint32_t before;
    do {
        before = jim_service_transport.serial;
        __asm__ volatile("" ::: "memory");
        *out = shared_input;
        __asm__ volatile("" ::: "memory");
    } while ((before & 1u) || before != jim_service_transport.serial);
}

JIM_COLD void jim_audio_meter_output(void)
{
    output_metered = 1;
}

JIM_COLD void jim_audio_meter_levels(void)
{
    levels_metered = 1;
}

/* The input service's state as the reducer has it: each field whole, written between chunks, so process() reads fields
 * that hold still and agree. */
static void publish_input(void)
{
    shared_input = work.input;
    jim_service_input.route = work.input.route;
    jim_service_input.monitor = work.input.monitor;
    jim_service_input.gain_half_db = work.input.gain_half_db;
    jim_service_input.gain_applied = work.input.gain_applied;
}

/* E356: the levels service's peak of `n` samples, 0-32767: the largest and the smallest, so a sample costs two
 * compares (no absolute value); the smallest's complement, so -1.0 reads full scale and nothing overflows. */
__attribute__((noinline)) static uint32_t peak_of(const q31 *x, uint32_t n)
{
    q31 hi = 0, lo = 0;
    for (uint32_t i = 0; i < n; i++) { /* a load and two compares: three cycles a sample (E356) */
        const q31 v = x[i];
        hi = v > hi ? v : hi;
        lo = v < lo ? v : lo;
    }
    lo = ~lo;
    return (uint32_t)(hi > lo ? hi : lo) >> 16;
}

/* E356: each track's peak, the multitrack's as it gave them for the mixer (the tracks service's `lent`), and the
 * chunk counted. What is no longer lent reads 0. */
__attribute__((noinline)) static void levels_of_tracks(uint32_t n)
{
    const uint32_t lent = jim_service_tracks.lent, before = jim_service_levels.tracks;
#pragma GCC unroll 1 /* a loop, not peeled sixteen times: L1 code is short */
    for (uint32_t t = 0; t < lent; t++) {
        jim_service_levels.track[t] = (uint16_t)peak_of(tracks[t], n);
    }
#pragma GCC unroll 1
    for (uint32_t t = lent; t < before; t++) {
        jim_service_levels.track[t] = 0;
    }
    jim_service_levels.tracks = (uint8_t)lent;
    jim_service_levels.chunks = jim_service_levels.chunks + 1u;
}

/* E246: a level for a service's state: this chunk's peak (the larger channel's), held and falling by 1/128 a 64-frame
 * chunk (to a third in 0.2 s). Q31; `l` null: silence. E388: the peak as peak_of takes it, the largest and the
 * smallest of both channels (four compares a frame; a magnitude a sample and two compares were eight), the same
 * number: the largest magnitude is the largest sample's or the smallest's complement. */
__attribute__((noinline)) static uint32_t level_of(uint32_t held, const q31 *l, const q31 *r, uint32_t n)
{
    q31 hi = 0, lo = 0;
    for (uint32_t i = 0; l && i < n; i++) {
        const q31 a = l[i], b = r[i];
        hi = a > hi ? a : hi;
        lo = a < lo ? a : lo;
        hi = b > hi ? b : hi;
        lo = b < lo ? b : lo;
    }
    lo = ~lo;
    const uint32_t peak = (uint32_t)(hi > lo ? hi : lo);
    held -= ((held >> 10) * n) >> 3;
    return peak > held ? peak : held;
}

JIM_COLD int jim_audio_safe_area(int32_t *value)
{
    static uint32_t seen;
    uint32_t count;
    int32_t got;
    do {
        count = safe_count;
        __asm__ volatile("" ::: "memory");
        got = safe_value;
        __asm__ volatile("" ::: "memory");
    } while (count != safe_count);
    if (count == seen) {
        return 0;
    }
    seen = count;
    *value = got;
    return 1;
}

JIM_COLD int jim_audio_time_set(int32_t *value)
{
    static uint32_t seen;
    uint32_t count;
    int32_t got;
    do {
        count = clock_count;
        __asm__ volatile("" ::: "memory");
        got = clock_value;
        __asm__ volatile("" ::: "memory");
    } while (count != clock_count);
    if (count == seen) {
        return 0;
    }
    seen = count;
    *value = got;
    return 1;
}

JIM_COLD int jim_audio_radio_request(uint8_t *type, int32_t *value)
{
    static uint32_t seen;
    uint32_t count;
    int32_t got;
    uint8_t got_type;
    do {
        count = radio_count;
        __asm__ volatile("" ::: "memory");
        got = radio_value;
        got_type = radio_type;
        __asm__ volatile("" ::: "memory");
    } while (count != radio_count);
    if (count == seen) {
        return 0;
    }
    seen = count;
    *type = got_type;
    *value = got;
    return 1;
}

JIM_COLD int jim_audio_take(int32_t *id)
{
    static uint32_t seen;
    uint32_t count;
    int32_t got;
    do {
        count = take_count;
        __asm__ volatile("" ::: "memory");
        got = take_id;
        __asm__ volatile("" ::: "memory");
    } while (count != take_count);
    if (count == seen) {
        return 0;
    }
    seen = count;
    *id = got;
    return 1;
}

/* The expressions the reducer changed, published: the instruments read them in this chunk (one load and a compare of
 * `serial` each when nothing changed). Off the audio path's usual way: only after a change. */
JIM_COLD static __attribute__((noinline)) void publish_style(void)
{
    for (unsigned c = 0; c < JIM_EXPRESSION_CHANNELS; c++) {
        if (!(work.style_changed & (1u << c))) {
            continue;
        }
        jim_expression_status *out = &jim_service_expression[c];
        out->channel = (uint8_t)c;
        out->count = (uint8_t)jim_state_style_count(c);
        for (unsigned i = 0; i < JIM_EXPRESSION_MAX; i++) {
            out->setting[i] = work.style[c][i];
        }
        if (c == 0) { /* E352: the tempo a synced setting follows (the clock's at the last chunk) */
            out->frames_per_tick_q16 = jim_service_transport.clock.frames_per_tick_q16;
            out->beats_per_bar = jim_service_transport.clock.beats_per_bar;
        }
        if (c == 0 && (work.style_changed & JIM_STYLE_CHANGED_SHAPES)) { /* E292: its curve or tuning changed */
            const uint16_t shapes = (uint16_t)(out->shapes + 1u);
            out->curve = work.shapes ? &work.shapes->curve : 0;
            out->tuning = work.shapes ? &work.shapes->tuning : 0;
            out->shapes = shapes ? shapes : 1u;
        }
        const uint32_t serial = out->serial + 1u;
        __asm__ volatile("" ::: "memory");
        out->serial = serial ? serial : 1u; /* never 0: a reader that has seen nothing sees this */
    }
    work.style_changed = 0;
}

/* Before a chunk: the main loop's actions, then the audio path's, in the order posted; a LOCATE moves the clock; then
 * the state published, the clock's ticks in it. */
static void reduce_and_publish(void)
{
    for (uint32_t t = actions_tail; t != actions_head; t++) {
        jim_state_reduce(&work, &main_actions[t & (ACTIONS - 1u)]);
        __asm__ volatile("" ::: "memory");
        actions_tail = t + 1u;
    }
    for (uint32_t i = 0; i < audio_action_count; i++) {
        jim_state_reduce(&work, &audio_actions[i]);
    }
    audio_action_count = 0;
    if (work.locate) { /* the song moved (the tape's head): the clock there, beat 1 the song's start */
        work.locate = 0;
        jim_clock_locate(&clock_counter, work.locate_frames);
    }
    if (work.take) { /* a sample asked for: the main loop's to read and load */
        work.take = 0;
        take_id = work.take_id;
        __asm__ volatile("" ::: "memory");
        take_count = take_count + 1u;
    }
    if (work.safe) { /* the screen's safe area asked for: the main loop's to apply */
        work.safe = 0;
        safe_value = work.safe_value;
        __asm__ volatile("" ::: "memory");
        safe_count = safe_count + 1u;
    }
    if (work.style[0][JIM_VOICE_BEND_GLIDE] >= JIM_VOICE_BEND_SYNC) { /* E352: synced: the tempo kept current */
        const uint32_t now = jim_service_transport.clock.frames_per_tick_q16;
        const uint32_t was = jim_service_expression[0].frames_per_tick_q16;
        const uint32_t moved = now > was ? now - was : was - now;
        if (moved > (now >> 10) || jim_service_transport.clock.beats_per_bar != jim_service_expression[0].beats_per_bar) {
            work.style_changed |= 1u; /* a change of more than 0.1 %: a clock that wavers doesn't churn the voices */
        }
    }
    if (work.style_changed) { /* E283: an expression's setting changed */
        publish_style();
    }
    if (work.radio) { /* E212: the radio tuned or seeking: the main loop's to hand to the platform */
        radio_type = work.radio;
        radio_value = work.radio_value;
        work.radio = 0;
        __asm__ volatile("" ::: "memory");
        radio_count = radio_count + 1u;
    }
    if (work.clock) { /* E278: the clock's new time: the main loop's to hand to the platform */
        work.clock = 0;
        clock_value = work.clock_value;
        __asm__ volatile("" ::: "memory");
        clock_count = clock_count + 1u;
    }
    clock_counter.beats_per_bar = work.state.clock.beats_per_bar;
    clock_counter.running = work.state.clock.running;
    const jim_clock *c = jim_clock_publish(&clock_counter);
    const uint32_t serial = jim_service_transport.serial;
    jim_service_transport.serial = serial + 1u; /* odd: being written */
    __asm__ volatile("" ::: "memory");
    jim_service_transport.clock = *c;
    jim_service_transport.rate_q16 = work.state.rate_q16;
    jim_service_transport.grid_q16 = clock_counter.rate.grid_q16;
    jim_service_transport.tempo_x100 = work.state.tempo_x100;
    jim_service_transport.armed = work.state.armed;
    jim_service_transport.recording = work.state.recording;
    publish_input();
    jim_service_transport.changed_by = work.state.changed_by;
    jim_service_transport.groove = work.state.groove; /* 20 bytes, once a chunk (ADR 0014) */
    __asm__ volatile("" ::: "memory");
    jim_service_transport.serial = serial + 2u;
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

/* Why the host refuses `e`, or null. What a type doesn't need may be absent (ADR 0020, section 4; E324): a control
 * without a name is unused (no block, no help line, no event, and its encoder does nothing), and a type with no audio
 * (a note effect, a modulator, a utility, an expression) needs no process(); a master module's is optional (E300).
 * What is given must be right: a name is 1 to JIM_NAME_MAX characters. */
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
    const int page = e->kind == JIM_MODULE_UTILITY || e->kind == JIM_MODULE_SYNTH_EXPRESSION ||
                     e->kind == JIM_MODULE_DRUM_EXPRESSION || e->kind == JIM_MODULE_MASTER;
    /* its page is what it must have (an expression's: E283) */
    if (page && (!e->init || !e->handle_event || (!e->draw && e->kind != JIM_MODULE_UTILITY && !e->params[0].name))) {
        return "refused: a page needs init and handle_event, and draw or named parameters";
    }
    if (!e->init || !e->handle_event) {
        return "refused: a callback missing";
    }
    if (e->kind == JIM_MODULE_NOTE) { /* its work is notes(), a modulator's modulate(): the audio path calls those, */
        if (!e->notes) {              /* and never their process() */
            return "refused: a note effect needs notes";
        }
    } else if (e->kind == JIM_MODULE_MODULATOR) {
        if (!e->modulate) {
            return "refused: a modulator needs modulate";
        }
    } else if (!page && !e->process) {
        return "refused: its type needs process";
    }
    for (unsigned p = 0; p < JIM_PARAM_COUNT; p++) {
        if (e->params[p].name && !named(e->params[p].name)) {
            return "refused: a parameter's name is empty or over 12 characters";
        }
    }
    for (unsigned t = 0; t < JIM_TAP_COUNT; t++) {
        if (e->taps[t] && !named(e->taps[t])) {
            return "refused: a tap's name is empty or over 12 characters";
        }
    }
    if ((e->kind == JIM_MODULE_SYNTH || e->kind == JIM_MODULE_DRUM) && (e->keys & (0xFFu << JIM_MKEY_S1))) {
        return "refused: the number keys are the shell's sound keys"; /* ADR 0009 */
    }
    return 0;
}

JIM_COLD static unsigned slot_unit(jim_slot slot)
{
    static const uint8_t units[JIM_SLOTS] = { [JIM_SLOT_SYNTH] = JIM_UNIT_SYNTH, [JIM_SLOT_TAPE] = JIM_UNIT_TAPE,
                                              [JIM_SLOT_DRUM] = JIM_UNIT_DRUM, [JIM_SLOT_INPUT] = JIM_UNIT_INPUT,
                                              [JIM_SLOT_MIXER] = JIM_UNIT_MIXER,
                                              [JIM_SLOT_RECORDER] = JIM_UNIT_RECORDER,
                                              [JIM_SLOT_CLOCK] = JIM_UNIT_CLOCK };
    return units[slot];
}

/* The kind a place takes: a unit's place 0 its slot's (the master's: a master module, E300), the note
 * place a note effect, the expression place the channel's expression (E283), a modulator's a modulator, the rest
 * effects; 0: none (the note and expression places outside synth and drum). */
JIM_COLD static uint32_t want_kind(unsigned unit, unsigned place)
{
    static const uint8_t sources[JIM_UNITS] = { JIM_MODULE_SYNTH, JIM_MODULE_DRUM,     JIM_MODULE_INPUT,
                                                JIM_MODULE_TAPE,  JIM_MODULE_MASTER, JIM_MODULE_MIXER,
                                                JIM_MODULE_RECORDER, JIM_MODULE_CLOCK };
    if (unit >= JIM_UNITS || place >= PLACES) {
        return 0;
    }
    if (place == 0) {
        return sources[unit];
    }
    if (unit == JIM_UNIT_MASTER && place >= JIM_SEND_PLACE && place < JIM_SEND_PLACE + JIM_SENDS) {
        return JIM_MODULE_EFFECT; /* E357: the master's send effects */
    }
    if (place == JIM_NOTE_PLACE) {
        return unit == JIM_UNIT_SYNTH || unit == JIM_UNIT_DRUM ? JIM_MODULE_NOTE : 0u;
    }
    if (place == JIM_STYLE_PLACE) {
        return unit == JIM_UNIT_SYNTH ? JIM_MODULE_SYNTH_EXPRESSION
               : unit == JIM_UNIT_DRUM ? JIM_MODULE_DRUM_EXPRESSION : 0u;
    }
    if (place >= JIM_MOD_PLACE) {
        return unit <= JIM_UNIT_INPUT || unit == JIM_UNIT_MASTER ? JIM_MODULE_MODULATOR : 0u;
    }
    return unit <= JIM_UNIT_INPUT || unit == JIM_UNIT_MASTER ? JIM_MODULE_EFFECT : 0u;
}

/* The clock follows the state's tempo and rate (ADR 0012): the divisions here, never on the audio path. Main loop. */
JIM_COLD static void follow_clock(void)
{
    jim_transport_status now;
    jim_audio_state(&now);
    jim_clock_follow(&clock_counter, now.tempo_x100, now.rate_q16);
}

/* What a module at `unit` is given at init (ADR 0007, 0009). */
JIM_COLD static jim_module_config config_for(unsigned unit, const jim_module *e, void *bulk, uint32_t bulk_bytes)
{
    if (unit == JIM_UNIT_TAPE) {
        jim_song_reset(); /* E302: a multitrack starting: what the last one asked of the song is dropped */
    }
    const jim_module_config config = {
        .max_frames = JIM_OS_AUDIO_MAX, .bulk = bulk, .bulk_bytes = bulk_bytes,
        .idle_scratch = idle_scratch, .idle_scratch_bytes = idle_scratch_bytes,
        .audio_scratch = audio_scratch, .audio_scratch_bytes = audio_scratch_bytes,
        .log = jim_log_given(e), /* ADR 0020: the log service, if it declared "log" */
    };
    jim_module_config c = config;
    jim_services_config(e, &c); /* ADR 0020: the services it declared */
    jim_isolate_config(e, &c); /* ADR 0019: an isolated module asks and logs through its call's queue */
    return c;
}

JIM_COLD static int is_channel(unsigned unit)
{
    return unit == JIM_UNIT_SYNTH || unit == JIM_UNIT_DRUM || unit == JIM_UNIT_INPUT;
}

JIM_COLD static void starting_values(unsigned unit, unsigned place, const jim_module *e)
{
    for (unsigned p = 0; p < JIM_PARAM_COUNT; p++) {
        /* on a whole step (the shown 0..100): a fresh module sounds as it always has; fine turns go between */
        const int steps = JIM_OS_VALUE_MAX / JIM_OS_VALUE_STEP;
        view[unit][place].values[p] = (uint16_t)((e->params[p].initial * steps + Q15_MAX / 2) / Q15_MAX *
                                                 JIM_OS_VALUE_STEP);
    }
}

JIM_COLD static void record(unsigned unit, unsigned place, uint32_t bulk_bytes, const char *sample, uint32_t loaded);
JIM_COLD static int put(unsigned unit, unsigned place, const jim_module *e, const int16_t *values, const void *data,
                        uint32_t bytes, uint16_t version, const char *sample);
JIM_COLD static int make_tracks(const jim_module *e);

/* The main loop's data in SDRAM cleared and the clock started, once, by whichever comes first: jim_os_memory, or a
 * slot set by a platform (or a test) that has no arenas. */
JIM_COLD static void ready(void)
{
    if (!view_ready) {
        view_ready = 1;
        jim_hal_clear(view, sizeof view);
        jim_clock_init(&clock_counter, JIM_CLOCK_BPM_START, 4);
        jim_state_init(&work);
        work.style_staged = style_staged;
        jim_state_shapes_initial(&jim_service_play_shapes); /* E292: the synth channel's curve and tuning */
        work.shapes = &jim_service_play_shapes;
        work.shapes_staged = shapes_staged;
        work.midi_out = &jim_service_midi_out; /* E313: where the midi service's messages wait for the main loop */
        publish_input();
        input_level = 0;
        jim_service_input.peak = 0;
        in_audio = 1; /* published as the audio path does, nothing else running yet */
        reduce_and_publish();
        in_audio = 0;
    }
}

JIM_COLD void jim_os_set_module(jim_slot slot, const jim_module *e, void *s, uint32_t size, void *bulk, uint32_t bulk_bytes)
{
    ready();
    if ((unsigned)slot >= JIM_SLOTS) {
        return;
    }
    const unsigned unit = slot_unit(slot);
    const uint32_t want = want_kind(unit, 0);
    const char *why = refusal(e);
    if (!why && (size < e->state_size || ((uintptr_t)s & (e->state_align - 1u)) != 0)) {
        why = "refused: state size or alignment";
    }
    if (!why && e->kind != want) {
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
    if (!make_tracks(e)) {
        jim_hal_log(JIM_LOG_ERROR, "module", "refused: no memory for the tracks");
        return;
    }
    const jim_module_config config = config_for(unit, e, bulk, bulk_bytes);
    jim_module_call_init(e, s, &config);
    view[unit][0].module = e;
    hears[unit] = (uint8_t)hears_input(e);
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

JIM_COLD void jim_os_audio_scratch(void *p, uint32_t bytes)
{
    audio_scratch = p;
    audio_scratch_bytes = p ? bytes : 0u;
}

JIM_COLD void jim_os_idle_scratch(void *p, uint32_t bytes)
{
    idle_scratch = p;
    idle_scratch_bytes = p ? bytes : 0u;
}

JIM_COLD void *jim_audio_idle_scratch(uint32_t *bytes)
{
    *bytes = idle_scratch_bytes;
    return idle_scratch;
}

JIM_COLD void jim_os_memory_fast_more(void *fast, uint32_t bytes)
{
    jim_mem_add_fast(fast, bytes);
}

JIM_COLD void jim_os_memory_big_more(void *big, uint32_t bytes)
{
    jim_mem_add_big(big, bytes);
}

JIM_COLD void jim_os_memory(void *fast, uint32_t fast_bytes, void *slow, uint32_t slow_bytes)
{
    /* first of all (the platform calls this before anything else): main-loop data in SDRAM isn't zeroed at start */
    jim_mem_reset();
    send_bus = 0; /* E357: it was in the memory forgotten */
    ready();
    held_for_on = 0;
    for (unsigned r = 0; r < JIM_MEM_ROLES; r++) {
        moving[r].on = 0;
        unmovable[r] = 0;
    }
    staged_on = 0; /* E139: a source still loading belonged to the old memory */
    for (unsigned u = 0; u < JIM_UNITS; u++) {
        instrument_count[u] = 0;
        for (unsigned p = 0; p < PLACES; p++) {
            records[u][p].bulk_bytes = records[u][p].sample_sum = 0;
            records[u][p].sample[0] = 0;
        }
    }
    for (unsigned r = 0; r < 4u; r++) {
        for (unsigned k = 0; k < JIM_MODS_MAX; k++) {
            view_routes[r][k].to = 0;
        }
    }
    for (unsigned k = 0; k < LIVE_LOADS; k++) {
        live_loads[k].busy = 0;
    }
    for (unsigned i = 0; i < PENDING; i++) { /* frees waiting for the old arenas would land in the new ones */
        pending[i].state = pending[i].bulk = 0;
    }
    jim_mem_add_fast(fast, fast_bytes);
    jim_mem_add_big(slow, slow_bytes);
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
    static const jim_module *effects[CATALOGUE] MAIN_LOOP_DATA; /* the effects list's "add"; filled before read */
    *list = effects;
    return jim_audio_catalogue_of(JIM_MODULE_EFFECT, effects, CATALOGUE);
}

/* ABI 7 amendment: what is installed (config.installed): the instruments, the catalogue, the modules in the fixed
 * places, each once. Filled at each call; main loop. */
JIM_COLD unsigned jim_audio_installed(const jim_module *const **list)
{
    static const jim_module *all[INSTALLED] MAIN_LOOP_DATA;
    unsigned n = 0;
    *list = all;
    for (unsigned u = 0; u < (unsigned)JIM_UNITS * (INSTRUMENTS + 1u) + catalogue_count; u++) {
        const jim_module *m = 0;
        if (u < (unsigned)JIM_UNITS * INSTRUMENTS) { /* the channels' instruments first */
            const unsigned unit = u / INSTRUMENTS, i = u % INSTRUMENTS;
            m = i < instrument_count[unit] ? instruments[unit][i] : 0;
        } else if (u < (unsigned)JIM_UNITS * (INSTRUMENTS + 1u)) { /* each unit's place 0: the tape, the mixer... */
            m = view[u - (unsigned)JIM_UNITS * INSTRUMENTS][0].module;
        } else if (u - (unsigned)JIM_UNITS * (INSTRUMENTS + 1u) < catalogue_count) {
            m = catalogue[u - (unsigned)JIM_UNITS * (INSTRUMENTS + 1u)];
        }
        unsigned k = 0;
        while (m && k < n && all[k] != m) {
            k++;
        }
        if (m && k == n && n < INSTALLED) {
            all[n++] = m;
        }
    }
    return n;
}

JIM_COLD void jim_audio_utility_config(jim_module_config *config)
{
    const jim_module_config c = {
        .idle_scratch = idle_scratch, .idle_scratch_bytes = idle_scratch_bytes,
    };
    *config = c;
}

JIM_COLD unsigned jim_audio_catalogue_of(uint32_t kind, const jim_module **out, unsigned max)
{
    unsigned n = 0;
    for (unsigned i = 0; i < catalogue_count && n < max; i++) {
        if (catalogue[i]->kind == kind) {
            out[n++] = catalogue[i];
        }
    }
    return n;
}

/* E204: room for `n` more events in the queue. The audio path drains it a block at a time (2.9 ms on the unit), so a
 * burst of puts (a setup restored at start, a sound loaded) waits for it here rather than being refused: the owner's
 * setup of 2026-12-08 lost seven modules at every start, "refused: busy, try again", the queue (64) full within the
 * restore's one pass. Main loop only. Bounded by spins, not time (about 25 ms on the unit): where the audio isn't
 * rendered beside the main loop (the simulator renders between passes) the queue can't drain while it waits, and it
 * gives up as before. */
#define ROOM_SPINS 2000000u
JIM_COLD static int room_for(uint32_t n)
{
    for (uint32_t spins = 0; head - tail + n > QUEUE; spins++) {
        if (spins >= ROOM_SPINS) {
            return 0;
        }
    }
    return 1;
}

JIM_COLD static void unalloc(void *p);

JIM_COLD static void collect(void) /* frees what removed modules held, once the audio path has let go */
{
    for (unsigned i = 0; i < PENDING; i++) {
        if ((pending[i].state || pending[i].bulk) && jim_audio_reached(pending[i].mark)) {
            /* every pool's, the synth's fast memory too (E140: it leaked); an isolated module's own pages (E267: they
             * leaked: a module placed a thirteenth time was refused, "no memory for its state") */
            unalloc(pending[i].state);
            unalloc(pending[i].bulk);
            pending[i].state = pending[i].bulk = 0;
        }
    }
}

JIM_COLD const jim_motion *jim_audio_motion(void)
{
    return &motion;
}

/* M7: the unit's motion, asked for only while a placed module was given it (asking keeps the platform reading). */
JIM_COLD static void follow_motion(void)
{
    /* E395: the search below (152 places against the list of modules given the motion) was 13 % of the main loop's
     * time at rest on the unit. Not at all when no open module was given it, and 250 times a second at most: the
     * accelerometer has a new value far less often. */
    static uint32_t looked;
    const uint32_t hz = jim_hal_cycles_hz(), cycles = jim_hal_cycles();
    if (!jim_services_motion_any() || (hz && cycles - looked < hz / 250u)) {
        return;
    }
    looked = cycles;
    int wanted = 0;
    for (unsigned u = 0; u < JIM_UNITS && !wanted; u++) {
        for (unsigned p = 0; p < PLACES && !wanted; p++) {
            wanted = view[u][p].module && jim_services_motion(view[u][p].module);
        }
    }
    int16_t mg[3];
    if (!wanted || jim_hal_motion(mg)) {
        return;
    }
    if (!motion.readings || mg[0] != motion.x_mg || mg[1] != motion.y_mg || mg[2] != motion.z_mg) {
        motion.x_mg = mg[0];
        motion.y_mg = mg[1];
        motion.z_mg = mg[2];
        motion.readings = (uint16_t)(motion.readings + 1u);
        motion.readings = motion.readings ? motion.readings : 1u; /* 0 means none yet */
    }
}

/* M7: the input's gain, applied when the state's changes (the input service's set_gain; and once at start), what the
 * hardware gave posted back (ADR 0012). */
JIM_COLD static void follow_input_gain(void)
{
    static int32_t applied_for = -1000;
    jim_input_state now;
    jim_audio_input(&now);
    if (now.gain_half_db != applied_for) {
        applied_for = now.gain_half_db;
        const int r = jim_hal_input_gain(applied_for);
        jim_audio_post(JIM_ACTION_HOST_GAIN_APPLIED, r < 0 ? 0 : r);
    }
}

JIM_COLD static void settle_fast(void);
JIM_COLD static void settle_waiting(void);
JIM_COLD static int is_moving(unsigned unit, unsigned place);

/* E146: freed big memory cleared a pass at a time: 128 KB is about 1.1 ms of memory DMA on the unit (E152: 114 MB/s,
 * yielding to the video), so a freed 1 MB is clean within 8 passes. */
#define SWEEP_BYTES (128u << 10)

JIM_COLD void jim_audio_collect(void)
{
    collect();
    settle_waiting();
    settle_fast();
    jim_os_pass_mark("collect");
    jim_mem_sweep(SWEEP_BYTES); /* E146: freed memory cleared ahead, a slice a pass */
    jim_os_pass_mark("sweep");
    load_step(); /* E139: a library sample into a new source, a piece a pass */
    jim_os_pass_mark("load");
    follow_motion();
    follow_input_gain();
    follow_clock(); /* ADR 0012: the tempo and rate asked for (the divisions here, never on the audio path) */
    for (unsigned u = 0; u < JIM_UNITS; u++) { /* every pass, screen shown or not: a recorder writing to storage */
        for (unsigned p = 0; p < PLACES; p++) {
            const jim_module *e = view[u][p].module;
            if (e && e->background && !is_moving(u, p)) {
                jim_module_call_background(e, view[u][p].state);
            }
        }
    }
    jim_os_pass_mark("background");
    jim_services_asked(); /* E270: what they asked of the storage, from here: not from inside their calls */
}


/* Where a state went, for the log: its process reads it every frame, so slow memory costs (E110). */
JIM_COLD static const char *where(const void *state)
{
    return jim_mem_is_fast(state) ? " (state fast)" : " (state slow)";
}

JIM_COLD static void unalloc(void *p)
{
    p = jim_isolate_unlend(p); /* E285: a role's share lent to an isolated module: the core's allocation back */
    if (!jim_isolate_free(p)) { /* an isolated module's own memory (ADR 0019) */
        jim_mem_free(p); /* ignores what isn't its own (the platform's memory too) */
    }
}

/* ADR 0019: an isolated module's state and bulk come from its own memory (it may write nothing else); every other
 * module's by role (ADR 0013). */
JIM_COLD static void *state_for(const jim_module *e, int role, uint32_t bytes, uint32_t align)
{
    return jim_isolate_has_memory(e) ? jim_isolate_state(e, bytes, align) : jim_mem_state(role, bytes, align);
}

/* E285: a role's big share (the multitrack's, the album's) is the core's whoever holds the role: an isolated module
 * there is lent it (what the platform can lend of it), rather than given tens of MB of its own. */
JIM_COLD static void *bulk_for(const jim_module *e, int role, uint32_t want, uint32_t *got)
{
    if (!jim_isolate_has_memory(e)) {
        return jim_mem_bulk(role, want, got);
    }
    if (jim_mem_share_big(role) && !jim_mem_share_busy_big(role)) {
        uint32_t all = 0;
        void *base = jim_mem_bulk(role, want, &all);
        void *lent = base ? jim_isolate_lend(e, base, all, got) : 0;
        if (lent) {
            return lent;
        }
        jim_mem_free(base);
    }
    return jim_isolate_bulk(e, want, got);
}


/* A FNV-1a checksum over `bytes` at `p`: whether a place's sample changed since it was loaded. Main loop. */
JIM_COLD static uint32_t sum_of(const void *p, uint32_t bytes)
{
    /* a word at a time (big memory is 32-byte aligned): a 12 s sample is 256 K steps, not 1 M (the setup's saves,
     * live.c, ask whether a recording changed); only ever compared with itself in this run */
    const uint8_t *b = p;
    uint32_t h = 0x811C9DC5u;
    if (!b) {
        return h;
    }
    uint32_t i = 0;
    if (((uintptr_t)b & 3u) == 0u) {
        const uint32_t *w = (const uint32_t *)p;
        for (; i + 4u <= bytes; i += 4u) {
            h = (h ^ w[i / 4u]) * 0x01000193u;
        }
    }
    for (; i < bytes; i++) {
        h = (h ^ b[i]) * 0x01000193u;
    }
    return h;
}

JIM_COLD static uint32_t used_now(unsigned unit, unsigned place)
{
    const jim_module *e = view[unit][place].module;
    const uint32_t used = e && e->bulk_used && view[unit][place].bulk ? jim_module_call_bulk_used(e, view[unit][place].state) : 0u;
    return used < records[unit][place].bulk_bytes ? used : records[unit][place].bulk_bytes;
}

/* The staged source given up: never in the graph, so its memory goes now. */
JIM_COLD static void unstage(void)
{
    if (staged_on) {
        unalloc(staged.state);
        unalloc(staged.bulk);
        staged_on = 0;
        jim_hal_log(JIM_LOG_INFO, "module", "a sample still loading was replaced");
    }
}

/* E139: a library sample is read into a new source's memory a piece a pass (64 KB: about 8 ms of the unit's NAND by
 * DMA, E136), so a long one never stalls the main loop; until it is whole the old source plays on (jim_audio_loading).
 * Up to one piece, a short sample, is read at once. */
#define LOAD_PIECE 65536u

/* Up to `max` bytes of `sample` from byte `at` into bulk: bytes, -1 (not a sample), -2 (not ready). */
JIM_COLD static int32_t sample_piece(const char *sample, uint8_t *bulk, uint32_t at, uint32_t max)
{
    return jim_samples_read(sample, at / 2u, bulk + at, max & ~1u);
}

/* init: a state before it joins the audio graph (album's recording, the Mix lane's, read back once storage is ready). */
JIM_COLD static void prepare_init(unsigned unit, const jim_module *e, void *state, void *bulk, uint32_t bulk_bytes,
                                  uint32_t bytes)
{
    const jim_module_config config = config_for(unit, e, bulk, bulk_bytes);
    jim_module_call_init(e, state, &config);
    if (config.album && unit == JIM_UNIT_RECORDER && e->load && bulk && !bytes) { /* album: its recording back: */
        album_load.module = e;                                       /* jim_audio_album, once storage is ready */
        album_load.state = state;
        album_load.length = 0;
        album_load.pending = 1;
        album_load.stream = -1;
        album_load.tried = album_load.ending = album_load.full = 0;
        album_load.written = 1;
        album_load.sent = 0;
        album_load.wav_name[0] = 0; /* E362: read with the recording's state */
        album_load.state_known = 0;
        album_window.saved = album_window.first = album_window.end = 0;
        jim_services_album_untold(); /* E362: until this recorder tells its name, the WAV's stays */
    }
}

/* Then load: its saved state, or (with a sample and no saved state) load(state, NULL, sample_bytes, 0) (the Sampler
 * lane). `got`: the sample's bytes in bulk, or -1 for none. */
JIM_COLD static void prepare_load(const jim_module *e, void *state, const void *data, uint32_t bytes, uint16_t version,
                                  int32_t got, const char *sample, uint32_t *sample_bytes)
{
    if (sample && sample[0] && got <= 0) {
        jim_hal_log(JIM_LOG_WARN, "module", "its sample isn't in the library");
    }
    *sample_bytes = got > 0 ? (uint32_t)got : 0u;
    /* ABI 7 amendment: load() gets its saved state 8-byte aligned, as it may read it as its own struct (the unit faults
     * on a misaligned 32-bit read: SOUND22 crashed at start restoring a sampler's sound). A sound's state sits in its
     * file wherever the chunk fell: copied here when it isn't aligned. */
    static _Alignas(8) uint8_t aligned[STAGED_STATE_MAX] MAIN_LOOP_DATA;
    if (data && bytes && ((uintptr_t)data & 7u) != 0u) {
        if (bytes > sizeof aligned) {
            jim_hal_log(JIM_LOG_WARN, "module", "its saved state is too big: its values only");
            bytes = 0;
        } else {
            for (uint32_t k = 0; k < bytes; k++) {
                aligned[k] = ((const uint8_t *)data)[k];
            }
            data = aligned;
        }
    }
    if (e->load && bytes && jim_module_call_load(e, state, data, bytes, version) != 0) {
        jim_hal_log(JIM_LOG_WARN, "module", "it refused its saved state: its values only");
    } else if (e->load && !bytes && got > 0) {
        jim_module_call_load(e, state, 0, (uint32_t)got, 0);
    }
}

/* init, the library's sample into bulk whole (ADR 0009: before load), then load. */
JIM_COLD static void prepare(unsigned unit, const jim_module *e, void *state, void *bulk, uint32_t bulk_bytes,
                             const void *data, uint32_t bytes, uint16_t version, const char *sample,
                             uint32_t *sample_bytes)
{
    prepare_init(unit, e, state, bulk, bulk_bytes, bytes);
    int32_t got = -1;
    if (sample && sample[0] && bulk) {
        for (uint32_t at = 0;;) {
            const int32_t n = sample_piece(sample, bulk, at, bulk_bytes - at < LOAD_PIECE ? bulk_bytes - at : LOAD_PIECE);
            if (n <= 0) {
                got = at ? (int32_t)at : n == 0 ? 0 : -1;
                break;
            }
            at += (uint32_t)n;
            got = (int32_t)at;
            if ((uint32_t)n < LOAD_PIECE || at >= bulk_bytes) {
                break;
            }
        }
    }
    prepare_load(e, state, data, bytes, version, got, sample, sample_bytes);
}

/* A shown value (0..JIM_OS_VALUE_MAX) as sent: a choice's i * Q15_MAX / (n - 1) (ADR 0009), else scaled. */
JIM_COLD q15 jim_audio_value_q15(const char *const *choices, int value)
{
    unsigned n = 0;
    while (choices && choices[n]) {
        n++;
    }
    if (n >= 2u) {
        const int i = (value * (int)(n - 1u) + JIM_OS_VALUE_MAX / 2) / JIM_OS_VALUE_MAX;
        return (q15)(i * Q15_MAX / (int)(n - 1u));
    }
    return (q15)(value * Q15_MAX / JIM_OS_VALUE_MAX);
}

/* A place's values: what the screen shows and the PARAM events, from q15 (JIM_OS_NO_VALUE: the shown value kept). */
JIM_COLD static void send_values(unsigned unit, unsigned place, const int16_t *values)
{
    const jim_module *e = view[unit][place].module;
    for (unsigned p = 0; e && p < JIM_PARAM_COUNT; p++) { /* endless controls have no value; unnamed ones aren't used */
        if (!e->params[p].name || (e->endless & (1u << p))) {
            continue;
        }
        q15 v = jim_audio_value_q15(e->choices[p], view[unit][place].values[p]);
        if (values && values[p] != JIM_OS_NO_VALUE) { /* a preset's value exactly, a choice's snapped */
            const q15 given = values[p] < 0 ? 0 : values[p];
            view[unit][place].values[p] = (uint16_t)((given * JIM_OS_VALUE_MAX + Q15_MAX / 2) / Q15_MAX);
            v = e->choices[p] ? jim_audio_value_q15(e->choices[p], view[unit][place].values[p]) : given;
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

/* The main loop's targets follow a chain's change as the audio path's do (follow_places, below). */
JIM_COLD static void view_follow(unsigned unit, unsigned place, unsigned other, int how)
{
    for (unsigned r = 0; r < 4u; r++) {
        for (unsigned k = 0; k < JIM_MODS_MAX; k++) {
            uint8_t *at = &view_routes[r][k].place;
            if (!view_routes[r][k].to || view_routes[r][k].unit != unit || *at == 0 || *at > JIM_CHAIN_MAX) {
                continue;
            }
            if (how > 0 && *at >= place) {
                (*at)++;
            } else if (how < 0 && *at == place) {
                view_routes[r][k].to = 0;
            } else if (how < 0 && *at > place) {
                (*at)--;
            } else if (how == 0 && (*at == place || *at == other)) {
                *at = *at == place ? (uint8_t)other : (uint8_t)place;
            }
        }
    }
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
    if (!why && !room_for(1u + JIM_PARAM_COUNT)) {
        why = "refused: busy, try again";
    }
    if (!why && jim_os_cpu_total() > INSERT_LIMIT) {
        why = "refused: over budget"; /* the guard: no room left in the audio time */
    }
    void *state = 0, *bulk = 0;
    uint32_t bulk_bytes = 0;
    if (!why && e->bulk_size) {
        bulk = bulk_for(e, -1, e->bulk_size, &bulk_bytes); /* none: the module runs without, as the ABI allows */
    }
    if (!why) {
        state = state_for(e, -1, e->state_size, e->state_align);
        why = state ? 0 : "refused: no memory for its state";
    }
    if (why) {
        unalloc(bulk);
        unalloc(state);
        jim_hal_log(JIM_LOG_ERROR, "module", why);
        return -1;
    }
    uint32_t loaded;
    prepare(unit, e, state, bulk, bulk_bytes, data, bytes, version, sample, &loaded);
    for (unsigned i = view_lengths[unit]; i >= place; i--) { /* make room in the view */
        view[unit][i + 1u] = view[unit][i];
        records[unit][i + 1u] = records[unit][i];
    }
    view_lengths[unit]++;
    view[unit][place].module = e;
    view[unit][place].state = state;
    view[unit][place].bulk = bulk;
    view[unit][place].bypassed = 0;
    view[unit][place].off = 0;
    view[unit][place].added = ++inserts;
    starting_values(unit, place, e);
    record(unit, place, bulk_bytes, sample, loaded);
    push(CMD_INSERT, unit, place, 0, e, state);
    view_follow(unit, place, 0, +1);
    send_values(unit, place, values); /* it starts where its screen does */
    char line[64];
    jim_str_copy(line, sizeof line, "added ");
    jim_str_append(line, sizeof line, e->name);
    jim_str_append(line, sizeof line, where(state));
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
    view_follow(unit, place, 0, -1);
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
        for (unsigned p = guarded_first(u); p <= view_lengths[u]; p++) {
            if (view[u][p].bypassed && !queue_full()) {
                const jim_event on = { 0, JIM_EVENT_PARAM, view[u][p].off, 0, 0, 0 }; /* the player's off stays off */
                push(CMD_BYPASS, u, p, &on, 0, 0);
                view[u][p].bypassed = 0;
            }
        }
    }
    return 0;
}

JIM_COLD int jim_os_bypassed(jim_unit unit, unsigned place)
{
    return (unsigned)unit < JIM_UNITS && place >= guarded_first(unit) && place <= view_lengths[unit] &&
           view[unit][place].bypassed;
}

/* An effect's place (1..length) or a modulator's that holds one: what the player may turn off. */
JIM_COLD static int switchable(unsigned unit, unsigned place)
{
    return unit < JIM_UNITS && ((place >= 1u && place <= view_lengths[unit]) ||
                                (place >= JIM_MOD_PLACE && place < PLACES && view[unit][place].module));
}

JIM_COLD int jim_os_set_off(jim_unit unit, unsigned place, int off)
{
    if (!switchable((unsigned)unit, place) || queue_full()) {
        return -1;
    }
    off = off != 0;
    if (view[unit][place].off != off) {
        view[unit][place].off = (uint8_t)off;
        const jim_event ev = { 0, JIM_EVENT_PARAM, (uint8_t)(off || view[unit][place].bypassed), 0, 0, 0 };
        push(CMD_BYPASS, unit, place, &ev, 0, 0);
        char line[48];
        jim_str_copy(line, sizeof line, off ? "off: " : "on: ");
        jim_str_append(line, sizeof line, view[unit][place].module->name);
        jim_hal_log(JIM_LOG_INFO, "module", line);
    }
    return 0;
}

JIM_COLD int jim_os_is_off(jim_unit unit, unsigned place)
{
    return switchable((unsigned)unit, place) && view[unit][place].off;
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
    int found = 0;
    for (unsigned u = 0; u < JIM_UNITS; u++) {
        for (unsigned p = guarded_first(u); p <= view_lengths[u]; p++) {
            const struct jim_view_place *v = &view[u][p];
            if (v->module && (p || v->module->process) && !v->bypassed && !v->off &&
                (!found || v->added > view[best_u][best_p].added)) {
                best_u = u;
                best_p = p;
                found = 1;
            }
        }
    }
    if (!found) {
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
    view_follow(unit, first, first + 1u, 0);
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

/* The multitrack's tracks (the tracks service, E285): chunk-long mono buffers, one per track the multitrack declares
 * (fast memory first), made when a module that declares the capability is put (`e`: the multitrack itself, or one that
 * reads them). 1 if there are as many as the multitrack declares (none is fine). */
JIM_COLD static int make_tracks(const jim_module *e)
{
    if (!e || !(jim_os_module_capabilities(e) & JIM_MODFILE_CAP_TRACKS)) {
        return 1;
    }
    const jim_module *tape = e->kind == JIM_MODULE_TAPE ? e : view[JIM_UNIT_TAPE][0].module;
    const unsigned want = tape && (jim_os_module_capabilities(tape) & JIM_MODFILE_CAP_TRACKS)
                              ? (tape->tracks < TRACKS_MAX ? tape->tracks : TRACKS_MAX) : 0u;
    for (unsigned i = track_count; i < want; i++) {
        tracks[i] = jim_mem_state(-1, CHUNK * sizeof(q31), 32u); /* the shared fast memory first */
        if (!tracks[i]) {
            return 0;
        }
        jim_service_tracks.track[i] = tracks[i];
        track_count = (uint8_t)(i + 1u); /* only ever grows: the audio path may be reading them */
    }
    if (e == tape) { /* known to a mixer loaded before the first chunk (the audio path writes the same) */
        jim_service_tracks.count = (uint8_t)(want < track_count ? want : track_count);
    }
    return 1;
}

/* E285: whether load() may be given `m`'s live state from the audio path: what a multitrack and a mixer are (jim/module.h,
 * JIM_MODULE_TAPE): the song's setup, kept across restarts, in modules too big or too much the song's to put again. */
JIM_COLD int jim_os_live_loadable(const jim_module *m)
{
    return m && m->load && (m->kind == JIM_MODULE_TAPE || m->kind == JIM_MODULE_MIXER);
}

JIM_COLD int jim_os_set_source(jim_unit unit, const jim_module *e, const int16_t *values, const void *data,
                               uint32_t bytes, uint16_t version, const char *sample)
{
    return put((unsigned)unit, 0, e, values, data, bytes, version, sample);
}

JIM_COLD int jim_os_put(jim_unit unit, unsigned place, const jim_module *e)
{
    return put((unsigned)unit, place, e, 0, 0, 0, 0, 0);
}

/* A module whose role's big share is still held: kept here, the one before let go now, and put once the share is back
 * (settle_waiting). The place is empty meanwhile: a pass or two. */
JIM_COLD static int wait_for_share(unsigned unit, unsigned place, const jim_module *e, const int16_t *values,
                                   const void *data, uint32_t bytes, uint16_t version, const char *sample)
{
    if (bytes > sizeof held_for.data) {
        jim_hal_log(JIM_LOG_ERROR, "module", "refused: its saved state is too big");
        return -1;
    }
    if (view[unit][place].module && put_finish(unit, place, 0, 0, 0, 0, 0, 0, 0) != 0) {
        jim_hal_log(JIM_LOG_ERROR, "module", "refused: busy, try again");
        return -1;
    }
    held_for.unit = unit;
    held_for.place = place;
    held_for.e = e;
    held_for.has_values = values != 0;
    for (unsigned p = 0; p < JIM_PARAM_COUNT; p++) {
        held_for.values[p] = values ? values[p] : 0;
    }
    for (uint32_t k = 0; k < bytes; k++) {
        held_for.data[k] = ((const uint8_t *)data)[k];
    }
    held_for.bytes = bytes;
    held_for.version = version;
    jim_str_copy(held_for.sample, sizeof held_for.sample, sample ? sample : "");
    held_for_on = 1;
    jim_hal_log(JIM_LOG_INFO, "memory", "its role's share is held: the one before goes first");
    return 0;
}

JIM_COLD static void settle_waiting(void)
{
    if (!held_for_on || jim_mem_share_busy_big(jim_mem_role(held_for.unit, held_for.place))) {
        return;
    }
    held_for_on = 0;
    (void)put(held_for.unit, held_for.place, held_for.e, held_for.has_values ? held_for.values : 0,
              held_for.bytes ? held_for.data : 0, held_for.bytes, held_for.version, held_for.sample);
}

/* Whether a state holds a pointer into itself (it couldn't be copied elsewhere): a word whose value is inside it. */
JIM_COLD static int points_into_itself(const void *state, uint32_t bytes)
{
    const uintptr_t lo = (uintptr_t)state, hi = lo + bytes;
    const uintptr_t *w = state;
    for (uint32_t k = 0; k < bytes / sizeof(uintptr_t); k++) {
        if (w[k] >= lo && w[k] < hi) {
            return 1;
        }
    }
    return 0;
}

/* A role's module whose state is outside its fast share, once the share is free: copied into it by the audio path
 * (CMD_MOVE); the copy left freed once the audio path has moved (the next pass). */
JIM_COLD static void settle_fast(void)
{
    for (unsigned u = 0; u < JIM_UNITS; u++) {
        const int r = jim_mem_role(u, 0);
        if (r < 0) {
            continue;
        }
        const jim_module *e = view[u][0].module;
        void *s = view[u][0].state;
        if (moving[r].on) {
            if (jim_audio_reached(moving[r].mark)) {
                moving[r].on = 0;
                if (s == moving[r].from && e == moving[r].e) {
                    view[u][0].state = moving[r].to;
                    char line[64];
                    jim_str_copy(line, sizeof line, "moved to its fast share: ");
                    jim_str_append(line, sizeof line, e->name);
                    jim_hal_log(JIM_LOG_INFO, "memory", line);
                }
                unalloc(moving[r].from);
            }
            continue;
        }
        if (!e || !s || unmovable[r] == e || jim_isolate_is(e) || e->state_size > jim_mem_share_fast(r) || jim_mem_in_share_fast(r, s) ||
            jim_mem_share_busy_fast(r) || queue_full() || (staged_on && staged.unit == u && staged.place == 0u) ||
            (held_for_on && held_for.unit == u && held_for.place == 0u)) {
            continue;
        }
        if (points_into_itself(s, e->state_size)) {
            unmovable[r] = e;
            char line[64];
            jim_str_copy(line, sizeof line, "stays in slow memory (a pointer into its state): ");
            jim_str_append(line, sizeof line, e->name);
            jim_hal_log(JIM_LOG_WARN, "memory", line);
            continue;
        }
        void *to = jim_mem_state(r, e->state_size, e->state_align);
        if (!jim_mem_in_share_fast(r, to)) {
            unalloc(to); /* (not the share after all) */
            continue;
        }
        if (push(CMD_MOVE, u, 0, 0, e, to) != 0) {
            unalloc(to);
            continue;
        }
        moving[r].from = s;
        moving[r].to = to;
        moving[r].e = e;
        moving[r].mark = head;
        moving[r].on = 1;
    }
}

/* Set while jim_audio_replace takes a module away with nothing to take its place (its file gone, ADR 0018): a channel's
 * source or the tape may be emptied then, and only then (zero modules is a JimOS that runs: the owner, 2026-12-08). */
static uint8_t emptying MAIN_LOOP_DATA;

/* A module put at a place (a source, the note place, a modulator's), or the place emptied (e null): the old one's notes
 * stopped and its memory freed once the audio path has let go. */
JIM_COLD static int put(unsigned unit, unsigned place, const jim_module *e, const int16_t *values, const void *data,
                        uint32_t bytes, uint16_t version, const char *sample)
{
    collect();
    if (staged_on && staged.unit == unit && staged.place == place) {
        unstage(); /* a newer one for the place: the one still loading goes */
    }
    if (held_for_on && held_for.unit == unit && held_for.place == place) {
        held_for_on = 0; /* a newer one for the place: it waits instead, or goes now */
    }
    const uint32_t want = want_kind(unit, place);
    const char *why = e ? refusal(e) : 0;
    if (!want || (place > 0 && place <= JIM_CHAIN_MAX)) {
        why = "refused: no such place";
    } else if (!why && e && e->kind != want) {
        why = "refused: not a module of this place's kind";
    } else if (!e && place == 0 && !emptying &&
               (unit == JIM_UNIT_SYNTH || unit == JIM_UNIT_DRUM || unit == JIM_UNIT_TAPE)) {
        why = "refused: the channel keeps its source";
    }
    if (!why && e && (e->state_align > 32u || !room_for(4u + JIM_PARAM_COUNT))) {
        why = e->state_align > 32u ? "refused: state alignment over 32" : "refused: busy, try again";
    }
    unsigned slot = PENDING;
    for (unsigned i = 0; !why && i < PENDING && slot == PENDING; i++) {
        slot = !pending[i].state && !pending[i].bulk ? i : PENDING;
    }
    if (!why && slot == PENDING) {
        why = "refused: busy, try again"; /* too many changes still in flight */
    }
    if (!why && e && !make_tracks(e)) {
        why = "refused: no memory for the tracks";
    }
    if (!why && e && unit == JIM_UNIT_MASTER && place >= JIM_SEND_PLACE && place < JIM_SEND_PLACE + JIM_SENDS &&
        make_send_buses() != 0) {
        why = "refused: no memory for the send buses";
    }
    const int role = jim_mem_role(unit, place);
    if (!why && e && e->bulk_size && jim_mem_share_big(role) && jim_mem_share_busy_big(role)) {
        /* its role's big share is still held (the one before, here or being let go): that one goes first, and this
         * one follows once the audio path has let go (jim_audio_collect) */
        return wait_for_share(unit, place, e, values, data, bytes, version, sample);
    }
    void *state = 0, *bulk = 0;
    uint32_t bulk_bytes = 0;
    if (!why && e && e->bulk_size) {
        /* the big memory first (first fit: a block freed for it is used by it, not split by a state that would fit
         * elsewhere); a role's share, all of it the module asked up to the share; none: the module runs without, as
         * the ABI allows */
        bulk = bulk_for(e, role, e->bulk_size, &bulk_bytes);
        if (bulk_bytes < e->bulk_size) {
            jim_hal_log(JIM_LOG_WARN, "memory", bulk ? "less big memory than it asked" : "no big memory for it");
        }
    }
    if (!why && e) {
        state = state_for(e, role, e->state_size, e->state_align);
        why = state ? 0 : "refused: no memory for its state";
    }
    if (why) {
        unalloc(bulk);
        unalloc(state);
        jim_hal_log(JIM_LOG_ERROR, "module", why);
        return -1;
    }
    bulk_bytes = bulk ? bulk_bytes : 0u;
    if (e && sample && sample[0] && bulk && bytes <= sizeof staged.data) { /* E139: a piece now, the rest a pass at a time */
        prepare_init(unit, e, state, bulk, bulk_bytes, bytes);
        const uint32_t first = bulk_bytes < LOAD_PIECE ? bulk_bytes : LOAD_PIECE;
        const int32_t got = sample_piece(sample, bulk, 0, first);
        if (got == -2 || (got > 0 && (uint32_t)got == (first & ~1u) && (uint32_t)got < bulk_bytes)) {
            staged.unit = unit;
            staged.place = place;
            staged.e = e;
            staged.state = state;
            staged.bulk = bulk;
            staged.bulk_bytes = bulk_bytes;
            staged.got = got > 0 ? (uint32_t)got : 0u;
            staged.pieces = 1;
            staged.has_values = values != 0;
            for (unsigned p = 0; p < JIM_PARAM_COUNT; p++) {
                staged.values[p] = values ? values[p] : 0;
            }
            for (uint32_t k = 0; k < bytes; k++) {
                staged.data[k] = ((const uint8_t *)data)[k];
            }
            staged.bytes = bytes;
            staged.version = version;
            jim_str_copy(staged.sample, sizeof staged.sample, sample);
            staged_on = 1;
            jim_hal_log(JIM_LOG_INFO, "module", "its sample loading");
            return 0;
        }
        uint32_t loaded;
        prepare_load(e, state, data, bytes, version, got, sample, &loaded);
        return put_or_free(unit, place, e, state, bulk, bulk_bytes, values, sample, loaded);
    }
    uint32_t loaded = 0;
    if (e) {
        prepare(unit, e, state, bulk, bulk_bytes, data, bytes, version, sample, &loaded);
    }
    return put_or_free(unit, place, e, state, bulk, bulk_bytes, values, sample, loaded);
}

JIM_COLD static int put_or_free(unsigned unit, unsigned place, const jim_module *e, void *state, void *bulk,
                                uint32_t bulk_bytes, const int16_t *values, const char *sample, uint32_t loaded)
{
    if (put_finish(unit, place, e, state, bulk, bulk_bytes, values, sample, loaded) != 0) {
        unalloc(state);
        unalloc(bulk);
        jim_hal_log(JIM_LOG_ERROR, "module", "refused: busy, try again");
        return -1;
    }
    return 0;
}

/* E139: every pass, the staged source's sample a piece further; whole (or ended, or failed), the source goes in. */
JIM_COLD static void load_step(void)
{
    if (!staged_on) {
        return;
    }
    if (staged.got < staged.bulk_bytes) {
        const uint32_t left = staged.bulk_bytes - staged.got, want = (left < LOAD_PIECE ? left : LOAD_PIECE) & ~1u;
        const int32_t n = want ? sample_piece(staged.sample, staged.bulk, staged.got, want) : 0;
        if (n == -2) {
            return; /* the storage isn't ready: next pass */
        }
        if (n > 0) {
            staged.got += (uint32_t)n;
            staged.pieces++;
        }
        if (n > 0 && (uint32_t)n == want && staged.got < staged.bulk_bytes) {
            return; /* more to come */
        }
    }
    char line[64], num[12];
    jim_str_copy(line, sizeof line, "its sample read: bytes ");
    jim_decimal(num, (int32_t)staged.got);
    jim_str_append(line, sizeof line, num);
    jim_str_append(line, sizeof line, " in pieces ");
    jim_decimal(num, staged.pieces);
    jim_str_append(line, sizeof line, num);
    jim_hal_log(JIM_LOG_INFO, "module", line);
    uint32_t loaded;
    prepare_load(staged.e, staged.state, staged.bytes ? staged.data : 0, staged.bytes, staged.version,
                 staged.got ? (int32_t)staged.got : -1, staged.sample, &loaded);
    if (put_finish(staged.unit, staged.place, staged.e, staged.state, staged.bulk, staged.bulk_bytes,
                   staged.has_values ? staged.values : 0, staged.sample, loaded) == 0) {
        staged_on = 0; /* else: no room in flight this pass, again next (its sample read, so loaded again: cheap) */
    }
}

JIM_COLD int jim_audio_settling(void)
{
    return staged_on || held_for_on;
}

JIM_COLD int jim_audio_loading(jim_unit unit, const char **sample)
{
    if (!staged_on || staged.unit != (unsigned)unit) {
        return -1;
    }
    if (sample) {
        *sample = staged.sample;
    }
    const uint32_t total = staged.bulk_bytes ? staged.bulk_bytes / 100u : 0u;
    return total ? (int)(staged.got / total) : 0;
}

/* The rest of a put, its module prepared: the old one stopped and let go, the new one into the audio graph and the
 * view. 0, or -1 (no room in flight: the caller tries again). */
JIM_COLD static int put_finish(unsigned unit, unsigned place, const jim_module *e, void *state, void *bulk,
                               uint32_t bulk_bytes, const int16_t *values, const char *sample, uint32_t loaded)
{
    unsigned slot = PENDING;
    for (unsigned i = 0; i < PENDING && slot == PENDING; i++) {
        slot = !pending[i].state && !pending[i].bulk ? i : PENDING;
    }
    if (slot == PENDING || !room_for(4u + JIM_PARAM_COUNT)) {
        return -1;
    }
    if (view[unit][place].module) { /* the old one: its notes stop now; its memory goes once the audio has let go */
        const jim_event stop = { 0, JIM_EVENT_STOP, 0, 0, 0, 0 };
        push(CMD_EVENT, unit, place, &stop, 0, 0);
        if (place == JIM_NOTE_PLACE && unit <= JIM_UNIT_DRUM) {
            const jim_event off = { 0, JIM_EVENT_PARAM, 1, 0, 0, 0 };
            push(CMD_BYPASS, unit, place, &off, 0, 0); /* its last notes to the source */
        }
        const int r = jim_mem_role(unit, place);
        if (r >= 0 && moving[r].on && view[unit][place].state == moving[r].from) {
            view[unit][place].state = moving[r].to; /* the move lands first (the queue's order): the copy goes; the old
                                                     * one is freed when the move is done (settle_fast) */
        }
        pending[slot].state = view[unit][place].state; /* the platform's own memory is never freed (unalloc) */
        pending[slot].bulk = view[unit][place].bulk;
    }
    push(CMD_SET, unit, place, 0, e, state);
    if (place >= JIM_MOD_PLACE) {
        const jim_event none = { 0, JIM_EVENT_PARAM, 0, 0, 0, 0 };
        push(CMD_ROUTE, unit, place, &none, 0, 0); /* a new modulator starts without a target */
        const int r = unit <= JIM_UNIT_INPUT ? (int)unit : unit == JIM_UNIT_MASTER ? 3 : -1;
        if (r >= 0) {
            view_routes[r][place - JIM_MOD_PLACE].to = 0;
        }
    }
    pending[slot].mark = head;
    view[unit][place].module = e;
    if (place == 0) {
        hears[unit] = (uint8_t)hears_input(e);
    }
    view[unit][place].state = state;
    view[unit][place].bulk = bulk;
    view[unit][place].bypassed = 0;
    view[unit][place].off = 0;
    view[unit][place].added = ++inserts; /* E332: the master is the guard's as an effect is */
    if (e) {
        starting_values(unit, place, e);
        record(unit, place, bulk_bytes, sample, loaded);
        send_values(unit, place, values);
    }
    char line[64];
    jim_str_copy(line, sizeof line, place == 0 ? "source: " : "put: ");
    jim_str_append(line, sizeof line, e ? e->name : "none");
    jim_str_append(line, sizeof line, e ? where(state) : "");
    jim_hal_log(JIM_LOG_INFO, "module", line);
    return 0;
}

JIM_COLD static int route_index(unsigned unit)
{
    return unit <= JIM_UNIT_INPUT ? (int)unit : unit == JIM_UNIT_MASTER ? 3 : -1;
}

JIM_COLD int jim_os_route(jim_unit unit, unsigned mod, jim_unit target, unsigned place, int param)
{
    const int r = route_index((unsigned)unit);
    if (r < 0 || mod >= JIM_MODS_MAX || queue_full() ||
        (param >= 0 && ((unsigned)target >= JIM_UNITS || place >= JIM_NOTE_PLACE || param >= (int)JIM_PARAM_COUNT ||
                        !view[target][place].module))) {
        return -1;
    }
    /* the base: the value the target's screen shows now */
    const jim_module *t = param >= 0 ? view[target][place].module : 0;
    const q15 base = t ? jim_audio_value_q15(t->choices[param], view[target][place].values[param]) : 0;
    const jim_event ev = { 0, JIM_EVENT_PARAM, (uint8_t)target, (uint8_t)place, (uint8_t)(param >= 0 ? param + 1 : 0),
                           base };
    if (push(CMD_ROUTE, unit, JIM_MOD_PLACE + mod, &ev, 0, 0) != 0) {
        return -1;
    }
    view_routes[r][mod].unit = (uint8_t)target;
    view_routes[r][mod].place = (uint8_t)place;
    view_routes[r][mod].to = (uint8_t)(param >= 0 ? param + 1 : 0);
    return 0;
}

JIM_COLD int jim_os_load_live(jim_unit unit, unsigned place, const void *data, uint32_t bytes, uint16_t version)
{
    const jim_module *m = (unsigned)unit < JIM_UNITS && place < PLACES ? view[unit][place].module : 0;
    if (!jim_os_live_loadable(m) || bytes > JIM_STATE_LIVE_MAX || queue_full()) {
        return -1;
    }
    unsigned k = LIVE_LOADS;
    for (unsigned i = 0; i < LIVE_LOADS && k == LIVE_LOADS; i++) {
        if (live_loads[i].busy && jim_audio_reached(live_loads[i].mark)) {
            live_loads[i].busy = 0; /* used: free again */
        }
        k = !live_loads[i].busy ? i : k;
    }
    if (k == LIVE_LOADS) {
        return -1; /* busy: again later */
    }
    const uint8_t *b = data;
    for (uint32_t i = 0; i < bytes; i++) {
        live_loads[k].data[i] = b[i];
    }
    live_loads[k].bytes = bytes;
    live_loads[k].version = version;
    live_loads[k].busy = 1;
    const jim_event ev = { 0, JIM_EVENT_PARAM, (uint8_t)k, 0, 0, 0 };
    if (push(CMD_LOAD, unit, place, &ev, 0, 0) != 0) {
        live_loads[k].busy = 0;
        return -1;
    }
    live_loads[k].mark = jim_audio_mark();
    return 0;
}

JIM_COLD int jim_os_route_of(jim_unit unit, unsigned mod, jim_unit *target, unsigned *place, int *param)
{
    const int r = route_index((unsigned)unit);
    if (r < 0 || mod >= JIM_MODS_MAX || !view_routes[r][mod].to) {
        return -1;
    }
    *target = (jim_unit)view_routes[r][mod].unit;
    *place = view_routes[r][mod].place;
    *param = view_routes[r][mod].to - 1;
    return 0;
}

JIM_COLD int jim_os_put_loaded(jim_unit unit, unsigned place, const jim_module *e, const int16_t *values,
                               const void *data, uint32_t bytes, uint16_t version)
{
    return put((unsigned)unit, place, e, values, data, bytes, version, 0);
}

JIM_COLD int jim_os_note_on(jim_unit channel, int on)
{
    if (want_kind((unsigned)channel, JIM_NOTE_PLACE) != JIM_MODULE_NOTE || !view[channel][JIM_NOTE_PLACE].module ||
        head - tail + 2u > QUEUE) {
        return -1;
    }
    if ((!on) == view[channel][JIM_NOTE_PLACE].bypassed) {
        return 0;
    }
    if (!on) {
        const jim_event stop = { 0, JIM_EVENT_STOP, 0, 0, 0, 0 };
        push(CMD_EVENT, channel, JIM_NOTE_PLACE, &stop, 0, 0);
    }
    const jim_event ev = { 0, JIM_EVENT_PARAM, (uint8_t)(on ? 0 : 1), 0, 0, 0 };
    push(CMD_BYPASS, channel, JIM_NOTE_PLACE, &ev, 0, 0);
    view[channel][JIM_NOTE_PLACE].bypassed = (uint8_t)!on;
    return 0;
}

JIM_COLD int jim_os_note_is_on(jim_unit channel)
{
    return want_kind((unsigned)channel, JIM_NOTE_PLACE) == JIM_MODULE_NOTE &&
           view[channel][JIM_NOTE_PLACE].module && !view[channel][JIM_NOTE_PLACE].bypassed;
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
    if ((channel != JIM_UNIT_SYNTH && channel != JIM_UNIT_DRUM) || refusal(e) || e->kind != want_kind(channel, 0) ||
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

JIM_COLD uint16_t *jim_audio_values(jim_unit unit, unsigned place)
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

JIM_COLD static int is_moving(unsigned unit, unsigned place)
{
    const int r = jim_mem_role(unit, place);
    return r >= 0 && moving[r].on;
}

JIM_COLD void *jim_audio_slot_state_idle(jim_unit unit, unsigned place)
{
    /* a state being moved: its main-loop work waits a pass, so nothing is written to the copy being left */
    return (unsigned)unit < JIM_UNITS && place < PLACES && view[unit][place].module && !is_moving(unit, place)
               ? view[unit][place].state
               : 0;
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

static int32_t pretend = -1; /* jim_os_cpu_pretend */

JIM_COLD void jim_os_cpu_pretend(int32_t per_mille)
{
    pretend = per_mille < 0 ? -1 : per_mille;
}

JIM_COLD int jim_os_cpu_metered(void)
{
    return pretend >= 0 || jim_hal_cycles_hz() != 0;
}

JIM_COLD uint32_t jim_os_cpu_total(void)
{
    if (pretend >= 0) {
        return (uint32_t)pretend;
    }
    uint32_t total = 0;
    for (unsigned u = 0; u < JIM_UNITS; u++) {
        for (unsigned p = 0; p < PLACES; p++) {
            total += jim_os_cpu((jim_unit)u, p);
        }
    }
    return total;
}

/* ---- ADR 0018: module files replacing modules (core/os/src/modules.c) ---- */

JIM_COLD const char *jim_audio_refusal(const jim_module *e)
{
    return refusal(e);
}

/* The module of that id in the lists the user picks from (the catalogue, the channels' instruments) or at a place. */
JIM_COLD const jim_module *jim_audio_find(const char *id)
{
    for (unsigned i = 0; i < catalogue_count; i++) {
        if (catalogue[i]->id && jim_str_equal(catalogue[i]->id, id)) {
            return catalogue[i];
        }
    }
    for (unsigned u = 0; u < JIM_UNITS; u++) {
        for (unsigned i = 0; i < instrument_count[u]; i++) {
            if (instruments[u][i]->id && jim_str_equal(instruments[u][i]->id, id)) {
                return instruments[u][i];
            }
        }
        for (unsigned p = 0; p < PLACES; p++) {
            const jim_module *m = view[u][p].module;
            if (m && m->id && jim_str_equal(m->id, id)) {
                return m;
            }
        }
    }
    return 0;
}

/* A new module in the lists it belongs to by kind: a synth the synth channel's instrument, a drum the drum channel's,
 * the rest the catalogue (effects, note effects, modulators, inputs, utilities...). 0, or -1 (full). */
JIM_COLD int jim_audio_add(const jim_module *e)
{
    if (e->kind == JIM_MODULE_SYNTH || e->kind == JIM_MODULE_DRUM) {
        return jim_os_instrument_add(e->kind == JIM_MODULE_DRUM ? JIM_UNIT_DRUM : JIM_UNIT_SYNTH, e);
    }
    return jim_os_catalogue_add(e);
}

/* Whether the core still holds `e` somewhere it can't swap it from this pass (a source loading its sample, a module
 * waiting for its role's share, a state being moved): try again later. */
JIM_COLD static int held_busy(const jim_module *e)
{
    if ((staged_on && staged.e == e) || (held_for_on && held_for.e == e)) {
        return 1;
    }
    for (unsigned r = 0; r < JIM_MEM_ROLES; r++) {
        if (moving[r].on && moving[r].e == e) {
            return 1;
        }
    }
    return 0;
}

static uint8_t saved_state[STAGED_STATE_MAX] MAIN_LOOP_DATA __attribute__((aligned(8)));

/* A place's module put again as `now` (another state): its values kept, its state handed over through save() and
 * load() (the new module may refuse it: then it starts from init), as loading a sound does. */
JIM_COLD static int put_again(unsigned u, unsigned p, const jim_module *old, const jim_module *now)
{
    int16_t values[JIM_PARAM_COUNT];
    for (unsigned k = 0; k < JIM_PARAM_COUNT; k++) {
        values[k] = (now->endless & (1u << k)) || !now->params[k].name
                        ? (int16_t)JIM_OS_NO_VALUE
                        : jim_audio_value_q15(now->choices[k], view[u][p].values[k]);
    }
    uint32_t bytes = old->save && view[u][p].state ? jim_module_call_save(old, view[u][p].state, saved_state, sizeof saved_state) : 0u;
    bytes = bytes > sizeof saved_state ? 0u : bytes;
    char sample[JIM_SAMPLE_PATH_MAX + 1u];
    jim_str_copy(sample, (int)sizeof sample, records[u][p].sample);
    const uint8_t off = view[u][p].off;
    int r;
    if (p == 0 && (u == JIM_UNIT_SYNTH || u == JIM_UNIT_DRUM)) {
        r = jim_os_set_source((jim_unit)u, now, values, bytes ? saved_state : 0, bytes, old->state_version, sample);
    } else if (p >= 1u && p <= JIM_CHAIN_MAX) {
        r = jim_os_remove((jim_unit)u, p);
        r = r ? r : jim_os_insert_loaded((jim_unit)u, p, now, values, bytes ? saved_state : 0, bytes,
                                         old->state_version, sample);
        if (!r && off) {
            jim_os_set_off((jim_unit)u, p, 1);
        }
    } else {
        r = jim_os_put_loaded((jim_unit)u, p, now, values, bytes ? saved_state : 0, bytes, old->state_version);
    }
    return r;
}

/* Where `old` is replaced by `now` (ADR 0018): in the lists, then at every place it is. A place whose state `now`
 * reads as `old` wrote it (the same size, alignment, state version and big memory) keeps it: the audio path
 * swaps the code between chunks (CMD_RETARGET). Any other is put again from `old`'s save() (put_again). `now` null:
 * `old` is forgotten (taken out of the lists; an effect, a note effect or a modulator removed; a channel's source
 * replaced by the first of its other instruments, or emptied if there is none; a place 0 emptied). 0, -2 busy (try
 * again next pass), or -1 (the queue full). Main loop. Afterwards the main loop holds no pointer to `old`; the audio
 * path lets go of it once jim_audio_reached(jim_audio_mark()) as taken after this. */
JIM_COLD int jim_audio_replace(const jim_module *old, const jim_module *now)
{
    if (!old || old == now || held_busy(old)) {
        return old && old != now ? -2 : -1;
    }
    unsigned places = 0;
    for (unsigned u = 0; u < JIM_UNITS; u++) {
        for (unsigned p = 0; p < PLACES; p++) {
            places += view[u][p].module == old;
        }
    }
    if (!room_for(places + 1u)) {
        return -1;
    }
    /* the lists */
    unsigned kept = 0;
    for (unsigned i = 0; i < catalogue_count; i++) {
        if (catalogue[i] != old || now) {
            catalogue[kept++] = catalogue[i] == old ? now : catalogue[i];
        }
    }
    catalogue_count = kept;
    for (unsigned u = 0; u < JIM_UNITS; u++) {
        kept = 0;
        for (unsigned i = 0; i < instrument_count[u]; i++) {
            if (instruments[u][i] != old || now) {
                instruments[u][kept++] = instruments[u][i] == old ? now : instruments[u][i];
            }
        }
        instrument_count[u] = kept;
    }
    for (unsigned r = 0; r < JIM_MEM_ROLES; r++) {
        unmovable[r] = unmovable[r] == old ? now : unmovable[r];
    }
    if (album_load.module == old) {
        album_load.module = now;
    }
    /* the places, last first (removing an effect moves those after it) */
    const int same = now && now->kind == old->kind && now->state_size == old->state_size &&
                     now->state_align == old->state_align && now->state_version == old->state_version &&
                     now->bulk_size == old->bulk_size && now->tracks == old->tracks &&
                     !jim_isolate_is(now) && !jim_isolate_is(old); /* ADR 0019: an isolated one's state is its own */
    int result = 0;
    for (unsigned u = 0; u < JIM_UNITS; u++) {
        for (unsigned p = PLACES; p-- > 0;) {
            if (view[u][p].module != old) {
                continue;
            }
            if (same) {
                view[u][p].module = now;
                push(CMD_RETARGET, u, p, 0, now, (void *)(uintptr_t)old);
            } else if (now) {
                result |= put_again(u, p, old, now);
            } else if (p >= 1u && p <= JIM_CHAIN_MAX) {
                result |= jim_os_remove((jim_unit)u, p);
            } else if (p == 0 && (u == JIM_UNIT_SYNTH || u == JIM_UNIT_DRUM) && instrument_count[u]) {
                result |= jim_os_set_source((jim_unit)u, instruments[u][0], 0, 0, 0, 0, 0); /* the list's first */
            } else { /* nothing else of its kind: the place emptied, a source or the tape too (ADR 0018) */
                emptying = 1;
                result |= jim_os_put((jim_unit)u, p, 0);
                emptying = 0;
            }
        }
    }
    jim_os_module_replaced(old, now);
    return result ? -1 : 0;
}

/* ---- the audio path ---- */

/* Targets follow their places in a chain (ADR 0009, as values do: E99): an insert at `place` moves those from it on
 * (+1); a removal of `place` drops its routes and moves those after it (-1); a swap (0) of `place` and `other`. */
static void follow_places(unsigned unit, unsigned place, unsigned other, int how)
{
    for (unsigned r = 0; r < 4u; r++) {
        for (unsigned k = 0; k < JIM_MODS_MAX; k++) {
            route_t *rt = &routes[r][k];
            if (!rt->to || rt->unit != unit || rt->place == 0 || rt->place > JIM_CHAIN_MAX) {
                continue;
            }
            if (how > 0 && rt->place >= place) {
                rt->place++;
            } else if (how < 0 && rt->place == place) {
                rt->to = 0; /* its target is gone */
            } else if (how < 0 && rt->place > place) {
                rt->place--;
            } else if (how == 0 && (rt->place == place || rt->place == other)) {
                rt->place = rt->place == place ? (uint8_t)other : (uint8_t)place;
            }
        }
    }
    (void)other;
}

/* An event a place handled: a parameter's new base for routes to it; a channel's notes to its modulators too
 * (ADR 0009: retrigger). */
static void heard(unsigned unit, unsigned place, const jim_event *ev)
{
    if (ev->type == JIM_EVENT_PARAM) {
        for (unsigned r = 0; r < 4u; r++) {
            for (unsigned k = 0; k < JIM_MODS_MAX; k++) {
                route_t *rt = &routes[r][k];
                if (rt->to == ev->param + 1u && rt->unit == unit && rt->place == place) {
                    rt->base = rt->last = ev->value;
                }
            }
        }
    } else if ((ev->type == JIM_EVENT_NOTE_ON || ev->type == JIM_EVENT_NOTE_OFF) && place == 0 &&
               unit <= JIM_UNIT_INPUT) {
        for (unsigned k = 0; k < JIM_MODS_MAX; k++) {
            const place_t *m = &graph[unit][JIM_MOD_PLACE + k];
            if (m->module) {
                jim_module_call_event(m->module, m->state, ev);
            }
        }
    }
}

/* Once a chunk: each modulator's offset onto its target's base, sent when it changed; the master's first. */
static void modulate(uint32_t n)
{
    if (!modulators_in) {
        return;
    }
    for (unsigned o = 0; o < 4u; o++) { /* no tables: audio.c's read-only data is in SDRAM (op1.ld) */
        const unsigned r = (o + 3u) & 3u, unit = r < 3u ? r : (unsigned)JIM_UNIT_MASTER; /* 3 (the master), 0, 1, 2 */
        for (unsigned k = 0; k < JIM_MODS_MAX; k++) {
            const place_t *m = &graph[unit][JIM_MOD_PLACE + k];
            route_t *rt = &routes[r][k];
            if (!m->module || !m->module->modulate) {
                continue;
            }
            q15 offset = 0; /* off (the player's): not run, and its target goes back to its base */
            if (!m->bypassed) {
                const uint32_t t0 = jim_hal_cycles();
                offset = jim_module_call_modulate(m->module, m->state, n);
                cycles_now[unit][JIM_MOD_PLACE + k] += jim_hal_cycles() - t0;
            }
            const place_t *t = rt->to ? &graph[rt->unit][rt->place] : 0;
            if (!t || !t->module) {
                continue;
            }
            int32_t v = (int32_t)rt->base + offset;
            v = v < 0 ? 0 : v > Q15_MAX ? Q15_MAX : v;
            if ((q15)v != rt->last) {
                rt->last = (q15)v;
                const jim_event ev = { 0, JIM_EVENT_PARAM, 0, 0, (uint8_t)(rt->to - 1u), (q15)v };
                jim_module_call_event(t->module, t->state, &ev);
            }
        }
    }
}

static void apply(uint32_t t)
{
    const unsigned i = t & (QUEUE - 1u), unit = queue[i].unit, place = queue[i].place;
    if (unit >= JIM_UNITS || place >= PLACES) {
        return;
    }
    switch (queue[i].command) {
    case CMD_EVENT:
        if (graph[unit][place].module) {
            jim_module_call_event(graph[unit][place].module, graph[unit][place].state, &queue[i].event);
        }
        heard(unit, place, &queue[i].event);
        break;
    case CMD_ROUTE: {
        const int r = unit <= JIM_UNIT_INPUT ? (int)unit : unit == JIM_UNIT_MASTER ? 3 : -1;
        if (r >= 0 && place >= JIM_MOD_PLACE) {
            route_t *rt = &routes[r][place - JIM_MOD_PLACE];
            rt->unit = queue[i].event.note;
            rt->place = queue[i].event.velocity;
            rt->to = queue[i].event.param;
            rt->base = rt->last = queue[i].event.value;
        }
        break;
    }
    case CMD_RETARGET: /* ADR 0018: a module file replaced, its state kept: the new code from this chunk on */
        if (graph[unit][place].module == (const jim_module *)queue[i].state) {
            graph[unit][place].module = queue[i].module;
        }
        break;
    case CMD_MOVE: /* the state copied to fast memory between chunks (memory.h): the module never sees it happen */
        if (graph[unit][place].module == queue[i].module && graph[unit][place].state && queue[i].state) {
            const uint32_t *from = graph[unit][place].state;
            uint32_t *to = queue[i].state;
            for (uint32_t w = 0, n = (queue[i].module->state_size + 3u) / 4u; w < n; w++) {
                to[w] = from[w];
            }
            graph[unit][place].state = queue[i].state;
        }
        break;
    case CMD_SET:
        if (place >= JIM_MOD_PLACE) {
            modulators_in = (uint8_t)(modulators_in - (graph[unit][place].module != 0) + (queue[i].module != 0));
        }
        graph[unit][place].module = queue[i].module;
        graph[unit][place].state = queue[i].state;
        graph[unit][place].bypassed = 0;
        flush[unit] = 0;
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
            follow_places(unit, place, lengths[unit], +1);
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
            follow_places(unit, place, lengths[unit], -1);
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
            follow_places(unit, place, place + 1u, 0);
        }
        break;
    case CMD_LOAD: { /* a multitrack's or a mixer's (E285): between process() calls, so process never sees half of it */
        const unsigned k = queue[i].event.note;
        const place_t *g = &graph[unit][place];
        if (k < LIVE_LOADS && g->module && g->module->load &&
            (g->module->kind == JIM_MODULE_TAPE || g->module->kind == JIM_MODULE_MIXER)) {
            (void)jim_module_call_load(g->module, g->state, live_loads[k].data, live_loads[k].bytes, live_loads[k].version);
        }
        break;
    }
    case CMD_BYPASS:
        if (unit == JIM_UNIT_MASTER && place >= JIM_SEND_PLACE && place < JIM_SEND_PLACE + JIM_SENDS) {
            graph[unit][place].bypassed = queue[i].event.note; /* E357: a send effect off (its bus then silent) */
        } else if (place == JIM_NOTE_PLACE) { /* the note effect on (0) or off (1): off, its last notes still go out */
            flush[unit] = graph[unit][place].module && queue[i].event.note && !graph[unit][place].bypassed;
            graph[unit][place].bypassed = queue[i].event.note;
        } else if ((place >= 1u && place <= lengths[unit]) || (unit == JIM_UNIT_MASTER && place == 0u)) {
            graph[unit][place].bypassed = queue[i].event.note; /* E332: the master's place 0 too, as an effect */
            over_run = 0;
            overloads_at_bypass = overloads;
        } else if (place >= JIM_MOD_PLACE) { /* a modulator off: not run, its target back to its base */
            graph[unit][place].bypassed = queue[i].event.note;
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
    jim_module_call_process(graph[unit][place].module, graph[unit][place].state, il, ir, ol, or_, n); /* modules.h */
    cycles_now[unit][place] += jim_hal_cycles() - t0;
}

/* A channel's source into `l`/`r` (n frames, `done` into the block), the note effect's notes delivered at their frames
 * (ADR 0009: the source's process split there). A source that declares the capability "input" hears `il`/`ir` (or
 * null): `hears` (E281). */
static void source(unsigned unit, const q31 *il, const q31 *ir, q31 *l, q31 *r, uint32_t n)
{
    const place_t *src = &graph[unit][0];
    if (!hears[unit]) {
        il = ir = 0;
    }
    uint32_t at = 0;
    place_t *np = unit <= JIM_UNIT_DRUM ? &graph[unit][JIM_NOTE_PLACE] : 0;
    if (np && np->module && (!np->bypassed || flush[unit])) {
        jim_event ev[JIM_NOTES_MAX];
        const uint32_t t0 = jim_hal_cycles();
        uint32_t k = jim_module_call_notes(np->module, np->state, flush[unit] ? 0u : n, ev, JIM_NOTES_MAX);
        cycles_now[unit][JIM_NOTE_PLACE] += jim_hal_cycles() - t0;
        k = k < JIM_NOTES_MAX ? k : JIM_NOTES_MAX;
        flush[unit] = 0;
        for (uint32_t i = 0; i < k; i++) {
            uint32_t f = ev[i].frame < n ? ev[i].frame : n;
            f = f < at ? at : f;
            if (f > at) {
                run(unit, 0, il ? il + at : 0, ir ? ir + at : 0, l + at, r + at, f - at);
                at = f;
            }
            jim_module_call_event(src->module, src->state, &ev[i]);
            heard(unit, 0, &ev[i]);
        }
    }
    if (at < n) {
        run(unit, 0, il ? il + at : 0, ir ? ir + at : 0, l + at, r + at, n - at);
    }
}

/* A channel into `l`/`r` (n frames): its source, then its inserts; 0 if silent and without effects. The input
 * channel's sound is `il`/`ir` (its source's output, or the platform's input), heard while monitored. A channel's
 * effects always run, over silence while its source isn't heard (E282, the owner, 2026-12-09: no module says whether
 * it has a tail; a delay's or a reverb's rings on). */
static int channel(unsigned unit, const q31 *il, const q31 *ir, q31 *l, q31 *r, uint32_t n)
{
    int heard = 1;
    if (unit == JIM_UNIT_INPUT) {
        heard = work.input.monitor && il;
        for (uint32_t i = 0; heard && i < n; i++) {
            l[i] = il[i];
            r[i] = ir[i];
        }
    } else if (graph[unit][0].module) {
        source(unit, il, ir, l, r, n);
    } else {
        heard = 0;
    }
    if (!heard) {
        if (!lengths[unit]) {
            return 0;
        }
        for (uint32_t i = 0; i < n; i++) { /* its effects run on silence */
            l[i] = r[i] = 0;
        }
    }
    for (unsigned p = 1; p <= lengths[unit]; p++) {
        if (!graph[unit][p].bypassed) {
            run(unit, p, l, r, l, r, n);
        }
    }
    return 1;
}

/* The chunk's sends begin (E357): each send whose effect is placed and running gets its bus, zeroed, lent to the
 * modules that send (the sends service) until sends_return; 1 if any. */
static int sends_begin(uint32_t n)
{
    int any = 0;
    for (unsigned k = 0; k < JIM_SENDS; k++) {
        const place_t *g = &graph[JIM_UNIT_MASTER][JIM_SEND_PLACE + k];
        const int on = g->module != 0 && !g->bypassed;
        q31 *bl = on ? (*send_bus)[k][0] : 0, *br = on ? (*send_bus)[k][1] : 0;
        jim_service_sends.bus[k][0] = bl;
        jim_service_sends.bus[k][1] = br;
        for (uint32_t i = 0; on && i < n; i++) {
            bl[i] = br[i] = 0;
        }
        any |= on;
    }
    jim_service_sends.lent = (uint8_t)any;
    return any;
}

/* The sends' returns (E357): each send effect over its bus, its sound added to the mix in `l`/`r`. */
static void sends_return(q31 *l, q31 *r, uint32_t n)
{
    jim_service_sends.lent = 0;
    for (unsigned k = 0; k < JIM_SENDS; k++) {
        q31 *bl = jim_service_sends.bus[k][0], *br = jim_service_sends.bus[k][1];
        if (!bl) {
            continue;
        }
        run(JIM_UNIT_MASTER, JIM_SEND_PLACE + k, bl, br, bl, br, n);
        for (uint32_t i = 0; i < n; i++) {
            l[i] = q31_add_sat(l[i], bl[i]);
            r[i] = q31_add_sat(r[i], br[i]);
        }
    }
}

/* E358: the tracks a mute scene lets be heard (the main loop's), and how far each track is cut now (Q15: 0 heard in
 * full, Q15_MAX silent), moving in 64 frames so a scene starts and ends without a click. */
static volatile uint16_t heard_tracks = 0xFFFFu;
static int32_t track_cut[JIM_TRACKS_MAX] L1_BANK_A;
static uint8_t tracks_cut; /* some track is cut, or on its way back */

JIM_COLD void jim_audio_heard_tracks(uint16_t mask)
{
    heard_tracks = mask;
}

/* The scene on the tracks the multitrack wrote, before the mixer reads them: a track out of it faded to silence. */
static void scene_tracks(uint32_t count, uint32_t n)
{
    const uint16_t heard = heard_tracks;
    int any = 0;
    for (uint32_t t = 0; t < count; t++) {
        const int32_t target = (heard >> t) & 1u ? 0 : Q15_MAX;
        int32_t cut = track_cut[t];
        if (cut == target && cut == 0) {
            continue; /* heard: untouched */
        }
        q31 *x = tracks[t];
        if (cut == target) { /* silent */
            for (uint32_t i = 0; i < n; i++) {
                x[i] = 0;
            }
            any = 1;
            continue;
        }
        for (uint32_t i = 0; i < n; i++) {
            cut = target > cut ? (cut + 512 < target ? cut + 512 : target) : (cut - 512 > target ? cut - 512 : target);
            x[i] = q31_mul_q15(x[i], (q15)(Q15_MAX - cut));
        }
        track_cut[t] = cut;
        any = 1;
    }
    tracks_cut = (uint8_t)any;
}

/* The multitrack hears the live sum in `l`/`r`; with a mixer, it gives its tracks and the mixer mixes them in (E285:
 * through the tracks service's state, `lent` for this chunk; both in their plain process()). */
static void multitrack(q31 *l, q31 *r, uint32_t n)
{
    const place_t *tape = &graph[JIM_UNIT_TAPE][0], *mixer = &graph[JIM_UNIT_MIXER][0];
    if (!tape->module) {
        jim_service_tracks.count = jim_service_tracks.lent = 0;
        jim_service_tracks.stereo = jim_service_tracks_lent.stereo = 0; /* E353: no pairs without the multitrack */
        return;
    }
    const uint32_t count = tape->module->tracks < track_count ? tape->module->tracks : track_count;
    jim_service_tracks.count = (uint8_t)count;
    if (mixer->module && count) {
        jim_service_tracks.lent = (uint8_t)count;
        uint32_t t0 = jim_hal_cycles();
        jim_module_call_multitrack(tape->module, tape->state, l, r, n, tracks, count); /* the live it lets through */
        const uint32_t t1 = jim_hal_cycles();
        cycles_now[JIM_UNIT_TAPE][0] += t1 - t0;
        if (__builtin_expect(heard_tracks != 0xFFFFu || tracks_cut, 0)) {
            scene_tracks(count, n); /* E358: a mute scene held, or one fading out */
        }
        jim_module_call_process(mixer->module, mixer->state, l, r, l, r, n);
        cycles_now[JIM_UNIT_MIXER][0] += jim_hal_cycles() - t1;
    } else {
        jim_service_tracks.lent = 0;
        run(JIM_UNIT_TAPE, 0, l, r, l, r, n); /* the tape hears the channels, in place (ADR 0007) */
    }
}

void jim_os_audio(q31 *left, q31 *right, uint32_t frames)
{
    const uint32_t start = jim_hal_cycles();
    in_audio = 1;
    for (uint32_t t = tail; t != head; t++) {
        apply(t);
        __asm__ volatile("" ::: "memory");
        tail = t + 1u;
    }
    static q31 tmp_left[CHUNK], tmp_right[CHUNK], input_left[CHUNK], input_right[CHUNK];
    const int metered = levels_metered; /* E356: read once a block */
    uint32_t done = 0;
    while (done < frames) {
        const uint32_t n = frames - done < CHUNK ? frames - done : CHUNK;
        q31 *l = left + done, *r = right + done;
        reduce_and_publish(); /* ADR 0012: the actions posted, then the state modules read during this chunk */
        modulate(n);
        /* the input channel's sound: its source's (the library: run whether heard or not, so a sampler hears it), or
         * the platform's input as it comes */
        const q31 *il = in_frames >= done + n ? in_left + done : 0, *ir = il ? in_right + done : 0;
        if (graph[JIM_UNIT_INPUT][0].module) {
            run(JIM_UNIT_INPUT, 0, il, ir, input_left, input_right, n);
            il = input_left;
            ir = input_right;
        }
        input_level = level_of(input_level, il, ir, n); /* E246: the input service's peak, monitored or not */
        jim_service_input.peak = (uint16_t)(input_level >> 16);
        const int sending = sends_begin(n); /* E357: the buses, lent while the channels, tape and mixer run */
        int heard = 0;
        for (unsigned unit = JIM_UNIT_SYNTH; unit <= JIM_UNIT_INPUT; unit++) {
            if (!heard) {
                heard = channel(unit, il, ir, l, r, n); /* the first channel heard renders in place */
            } else if (channel(unit, il, ir, tmp_left, tmp_right, n)) {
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
        if (__builtin_expect(metered, 0)) { /* E356: the levels service's: the live sound, before the tape hears it */
            const uint32_t a = peak_of(l, n), b = peak_of(r, n);
            jim_service_levels.live = (uint16_t)(a > b ? a : b);
        }
        multitrack(l, r, n);
        if (__builtin_expect(metered, 0)) {
            levels_of_tracks(n);
        }
        if (__builtin_expect(sending, 0)) {
            sends_return(l, r, n); /* E357: the send effects' sound, before the master's */
        }
        /* E332 (the owner's decisions 4 and 5, 2026-12-10): the master (the master's place 0, E300's master module), if
         * it has a process() and the guard hasn't bypassed it: the mixer's sound, in place, before the master's effects
         * (T3), which the master's modulators move. One without is a page only; an empty place costs a compare. */
        const place_t *master = &graph[JIM_UNIT_MASTER][0]; /* empty is the usual case: none ships */
        if (__builtin_expect(master->module != 0, 0) && master->module->process && !master->bypassed) {
            run(JIM_UNIT_MASTER, 0, l, r, l, r, n);
        }
        for (unsigned p = 1; p <= lengths[JIM_UNIT_MASTER]; p++) {
            if (!graph[JIM_UNIT_MASTER][p].bypassed) {
                run(JIM_UNIT_MASTER, p, l, r, l, r, n);
            }
        }
        if (graph[JIM_UNIT_RECORDER][0].module) { /* the recorder hears the master and adds its playback */
            run(JIM_UNIT_RECORDER, 0, l, r, l, r, n);
        }
        /* the click, to every output (the owner, ADR 0009), after the recorder: it never reaches a recording (E333,
         * the owner's decision 3 of 2026-12-10) */
        if (graph[JIM_UNIT_CLOCK][0].module) {
            run(JIM_UNIT_CLOCK, 0, 0, 0, tmp_left, tmp_right, n);
            for (uint32_t i = 0; i < n; i++) {
                l[i] = q31_add_sat(l[i], tmp_left[i]);
                r[i] = q31_add_sat(r[i], tmp_right[i]);
            }
        }
        if (output_metered) { /* E247: the output service's peak: what leaves the core */
            output_level = level_of(output_level, l, r, n);
            jim_service_output.peak = (uint16_t)(output_level >> 16);
        }
        jim_clock_advance(&clock_counter, n);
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
    jim_service_midi.now = jim_service_midi.now + frames; /* E313: the count of frames a message is stamped with */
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
    in_audio = 0;
}

/* ADR 0009 (the Mix lane's hook): album's recording, written when it ends (bulk_used turns nonzero: it is 0 while
 * recording) as a stereo 16-bit 44.1 kHz WAV; read back when the recorder is put. Main loop. */

#define ALBUM_PIECE 8192u                   /* bytes pushed to storage a pass while recording (it takes 2 pages) */
#define ALBUM_READ 2048u                    /* bytes read a pass for playback: a page, ~3 ms on the unit, so the
                                             * main loop stays smooth (E129: 8 KB made 12 ms passes); 176 KB/s needed */
#define ALBUM_STATE "recording.state"        /* the recorder's saved state beside the recording: length, overview */
#define ALBUM_STATE_MAX 320u                 /* its bytes at most (the recorder's: 278, E362) */
#define ALBUM_TAIL_MAX 40u                   /* E362: the LIST chunk with the name: 38 bytes at most */

JIM_COLD static void put32(uint8_t *at, uint32_t v)
{
    for (unsigned k = 0; k < 4u; k++) {
        at[k] = (uint8_t)(v >> (8u * k));
    }
}

JIM_COLD static uint32_t get32(const uint8_t *at)
{
    return (uint32_t)at[0] | (uint32_t)at[1] << 8 | (uint32_t)at[2] << 16 | (uint32_t)at[3] << 24;
}

JIM_COLD static int is_tag(const uint8_t *at, const char *tag)
{
    return at[0] == (uint8_t)tag[0] && at[1] == (uint8_t)tag[1] && at[2] == (uint8_t)tag[2] && at[3] == (uint8_t)tag[3];
}

/* E362: the recorder's name as the chunk that follows the WAV's audio: LIST, its size, INFO, then INAM with the name
 * ended by a zero, padded to an even size (RIFF's rule). Its bytes; 0 for no name (no chunk). */
JIM_COLD static uint32_t album_tail(uint8_t t[ALBUM_TAIL_MAX], const char *name)
{
    uint32_t len = 0;
    while (name && name[len] && len < JIM_ALBUM_NAME_MAX) {
        len++;
    }
    if (!len) {
        return 0;
    }
    const uint32_t inam = len + 1u, padded = (inam + 1u) & ~1u, list = 4u + 8u + padded;
    static const char tags[] = "LIST\0\0\0\0INFOINAM";
    for (unsigned i = 0; i < 16u; i++) {
        t[i] = (uint8_t)tags[i];
    }
    put32(t + 4, list);
    put32(t + 16, inam);
    for (uint32_t i = 0; i < padded; i++) {
        t[20u + i] = i < len ? (uint8_t)name[i] : 0u;
    }
    return 8u + list;
}

/* E362: the name in the WAV's LIST/INFO chunk after its `data` bytes of audio, into `out` ("" none); -2 while the
 * storage mounts, else 0. */
JIM_COLD static int album_wav_name(char out[JIM_ALBUM_NAME_MAX + 1u], uint32_t data)
{
    uint8_t t[64];
    out[0] = 0;
    const int32_t n = jim_store_read(JIM_ALBUM_DIR, JIM_ALBUM_FILE, 44u + data, t, sizeof t);
    if (n == -2) {
        return -2;
    }
    if (n < 12 || !is_tag(t, "LIST") || !is_tag(t + 8, "INFO")) {
        return 0; /* none: a recording from before E362, or unnamed */
    }
    const uint32_t list = get32(t + 4), end = list < (uint32_t)n - 8u ? 8u + list : (uint32_t)n;
    for (uint32_t at = 12u; at + 8u <= end;) {
        const uint32_t size = get32(t + at + 4u);
        if (is_tag(t + at, "INAM")) {
            jim_album_name_clean(out, (const char *)(t + at + 8u), size < end - at - 8u ? size : end - at - 8u);
            return 0;
        }
        if (size > end) {
            break;
        }
        at += 8u + size + (size & 1u);
    }
    return 0;
}

/* At start: the recording's length and overview, from its state file, or (an older recording) its WAV header. 1 if
 * still waiting for storage. */
JIM_COLD static int album_read_state(const jim_module *e, void *state)
{
    _Alignas(8) uint8_t saved[ALBUM_STATE_MAX];
    const int32_t n = jim_store_read(JIM_ALBUM_DIR, ALBUM_STATE, 0, saved, sizeof saved);
    uint8_t h[44];
    const int32_t wav = jim_store_read(JIM_ALBUM_DIR, JIM_ALBUM_FILE, 0, h, sizeof h);
    if (n == -2 || wav == -2) {
        return 1; /* the storage still mounting */
    }
    if (wav != (int32_t)sizeof h) {
        return 0; /* no recording */
    }
    const uint32_t data = get32(h + 40);
    if (album_wav_name(album_load.wav_name, data) == -2) { /* E362: the name it holds */
        return 1;
    }
    if (n >= 4) {
        jim_module_call_load(e, state, saved, (uint32_t)n, e->state_version);
    } else {
        _Alignas(8) const uint8_t length[4] = { (uint8_t)(data / 4u), (uint8_t)(data / 4u >> 8), (uint8_t)(data / 4u >> 16),
                                    (uint8_t)(data / 4u >> 24) };
        jim_module_call_load(e, state, length, 4u, e->state_version);
    }
    album_load.length = data / 4u;
    char line[48], num[12];
    jim_str_copy(line, sizeof line, "recording read back: frames ");
    jim_decimal(num, (int32_t)(data / 4u));
    jim_str_append(line, sizeof line, num);
    jim_hal_log(JIM_LOG_INFO, "album", line);
    return 0;
}

/* Not recording: the part of the recording around the playhead into the ring, a piece a pass (the recorder plays
 * only what the ring holds). 1 if it read. */
JIM_COLD static int album_feed(const jim_module *e, void *state, uint8_t *bulk, uint32_t ring_frames)
{
    const uint32_t length = album_load.length;
    if (!length || !e->bulk_wanted || !ring_frames) {
        return 0;
    }
    const uint32_t want = jim_module_call_bulk_wanted(e, state), margin = ring_frames / 8u;
    uint32_t first = album_window.first, end = album_window.end;
    if (want < first || want > end) { /* a jump: start again there */
        album_window.end = want; /* first last: the recorder never sees a range it doesn't hold */
        album_window.first = want;
        first = end = want;
    }
    if (end >= length || end >= want + ring_frames - margin) {
        return 0; /* all there, or far enough ahead */
    }
    const uint32_t at = end % ring_frames, room = ring_frames - at;
    const uint32_t piece = end - want < JIM_SAMPLE_RATE ? 4u * ALBUM_READ : ALBUM_READ; /* under 1 s ahead: catch up */
    uint32_t k = length - end < piece / 4u ? length - end : piece / 4u;
    k = k < room ? k : room;
    if (end + k > ring_frames && end + k - ring_frames > first) {
        album_window.first = end + k - ring_frames; /* what this overwrites leaves the ring first */
    }
    const int32_t got = jim_store_read(JIM_ALBUM_DIR, JIM_ALBUM_FILE, 44u + end * 4u, bulk + at * 4u, k * 4u);
    if (got > 0) {
        album_window.end = end + (uint32_t)got / 4u;
    }
    return 1;
}

/* The WAV header for `used` bytes of interleaved stereo 16-bit frames, `tail` bytes of chunks after them (E362). */
JIM_COLD static void album_header(uint8_t h[44], uint32_t used, uint32_t after)
{
    const uint32_t fields[] = { 36u + used + after, 16u, 1u | 2u << 16, JIM_SAMPLE_RATE, JIM_SAMPLE_RATE * 4u, 4u | 16u << 16,
                                used };
    const char *tags = "RIFF" "\0\0\0\0" "WAVE" "fmt " "\0\0\0\0" "\0\0\0\0" "\0\0\0\0" "\0\0\0\0" "\0\0\0\0" "data";
    for (unsigned i = 0; i < 40u; i++) {
        h[i] = (uint8_t)tags[i];
    }
    static const uint8_t at[] = { 4, 16, 20, 24, 28, 32, 40 };
    for (unsigned f = 0; f < 7u; f++) {
        for (unsigned k = 0; k < 4u; k++) {
            h[at[f] + k] = (uint8_t)(fields[f] >> (8u * k));
        }
    }
}

/* E362: a name told after the recording was saved: the WAV copied into a new one with the new name's chunk, a piece a
 * pass (the storage can't change a file in place). The audio is read ALBUM_READ bytes at a time from the old file, as
 * playback reads it, and streamed out (jim_hal_store_stream_*); the old file is read, by playback too, until the new
 * one is whole (stream_end puts it in its place). Never while recording: a recording begun meanwhile drops it. A name
 * told meanwhile drops it too, and the next pass starts again with that one. */
static struct {
    uint8_t active, ending, waiting, failed_set;
    char name[JIM_ALBUM_NAME_MAX + 1u], failed[JIM_ALBUM_NAME_MAX + 1u];
    uint32_t data, copied, have, at, tail_bytes, tail_at;
    uint8_t tail[ALBUM_TAIL_MAX];
    _Alignas(4) uint8_t buf[ALBUM_READ];
} album_rename MAIN_LOOP_DATA;

JIM_COLD static void album_rename_log(int level, const char *what, const char *name)
{
    char line[JIM_ALBUM_NAME_MAX + 48u];
    jim_str_copy(line, sizeof line, what);
    jim_str_append(line, sizeof line, name[0] ? name : "(none)");
    jim_hal_log(level, "album", line);
}

JIM_COLD static void album_rename_drop(const char *why)
{
    if (album_rename.active) {
        jim_hal_store_stream_abort(0);
        album_rename.active = album_rename.ending = 0;
        album_rename_log(JIM_LOG_INFO, why, album_rename.name);
    }
}

JIM_COLD static void album_rename_failed(void)
{
    jim_hal_store_stream_abort(0);
    album_rename.active = album_rename.ending = 0;
    jim_str_copy(album_rename.failed, sizeof album_rename.failed, album_rename.name);
    album_rename.failed_set = 1; /* not tried again for this name: the next name, or the next save, tries */
    album_rename_log(JIM_LOG_WARN, "renaming failed, the recording kept as it was: ", album_rename.name);
}

/* E362: the recorder's state written again beside the recording when the name it told differs from the one the state
 * holds (the first name told after it is put is the one it loaded). */
JIM_COLD static void album_state_follow(const jim_module *e, void *state)
{
    const char *told = jim_services_album_told();
    if (!told || (album_load.state_known && jim_str_equal(told, album_load.state_name))) {
        return;
    }
    if (album_load.state_known && album_load.length && e->save) {
        _Alignas(8) uint8_t saved[ALBUM_STATE_MAX];
        const uint32_t n = jim_module_call_save(e, state, saved, sizeof saved);
        if (n && jim_store_write(JIM_ALBUM_DIR, ALBUM_STATE, saved, n) != 0) {
            return; /* again next pass */
        }
    }
    jim_str_copy(album_load.state_name, sizeof album_load.state_name, told);
    album_load.state_known = 1;
}

/* A step: started when the name told differs from the WAV's, a piece copied, or its end. `fed`: playback read this
 * pass, so no piece is read (one storage read a pass). */
JIM_COLD static void album_rename_step(int fed)
{
    const char *told = jim_services_album_told();
    if (album_rename.active && !album_rename.ending && (!told || !jim_str_equal(told, album_rename.name))) {
        album_rename_drop("renaming again, left: "); /* a newer name: from the start with it, next pass */
        return;
    }
    if (!album_rename.active) {
        if (!told || jim_str_equal(told, album_load.wav_name) || !album_load.length ||
            (album_rename.failed_set && jim_str_equal(told, album_rename.failed))) {
            return;
        }
        uint8_t h[44];
        if (jim_store_read(JIM_ALBUM_DIR, JIM_ALBUM_FILE, 0, h, sizeof h) != (int32_t)sizeof h || !is_tag(h, "RIFF") ||
            !is_tag(h + 36, "data")) {
            return;
        }
        char path[JIM_STORE_PATH_MAX + 1u];
        jim_str_copy(path, sizeof path, JIM_ALBUM_DIR "/" JIM_ALBUM_FILE);
        if (jim_hal_store_stream_begin(path, 44u) != 0) {
            if (!album_rename.waiting) { /* another file streaming (a push over USB), or disk mode: again next pass */
                album_rename.waiting = 1;
                album_rename_log(JIM_LOG_INFO, "renaming waits for the storage: ", told);
            }
            return;
        }
        album_rename.waiting = 0;
        album_rename.active = 1;
        album_rename.ending = 0;
        jim_str_copy(album_rename.name, sizeof album_rename.name, told);
        album_rename.data = get32(h + 40);
        album_rename.copied = album_rename.have = album_rename.at = album_rename.tail_at = 0;
        album_rename.tail_bytes = album_tail(album_rename.tail, album_rename.name);
        album_rename_log(JIM_LOG_INFO, "renaming the recording: ", album_rename.name);
        return;
    }
    if (album_rename.ending) {
        uint8_t h[44];
        album_header(h, album_rename.data, album_rename.tail_bytes);
        const int r = jim_hal_store_stream_end(0, h);
        if (r == 1) {
            return;
        }
        album_rename.active = album_rename.ending = 0;
        if (r != 0) {
            album_rename_failed();
            return;
        }
        jim_str_copy(album_load.wav_name, sizeof album_load.wav_name, album_rename.name);
        album_rename_log(JIM_LOG_INFO, "renamed the recording: ", album_rename.name);
        return;
    }
    if (album_rename.at == album_rename.have && album_rename.copied < album_rename.data) { /* the next piece read */
        if (fed) {
            return; /* playback first */
        }
        const uint32_t left = album_rename.data - album_rename.copied;
        const int32_t got = jim_store_read(JIM_ALBUM_DIR, JIM_ALBUM_FILE, 44u + album_rename.copied, album_rename.buf,
                                           left < ALBUM_READ ? left : ALBUM_READ);
        if (got == -2) {
            return;
        }
        if (got <= 0) {
            album_rename_failed();
            return;
        }
        album_rename.have = (uint32_t)got;
        album_rename.at = 0;
        album_rename.copied += (uint32_t)got;
    }
    if (album_rename.at < album_rename.have) { /* given to the stream, as much as it takes now */
        const int32_t took = jim_hal_store_stream(0, album_rename.buf + album_rename.at, album_rename.have - album_rename.at);
        if (took < 0) {
            album_rename_failed();
            return;
        }
        album_rename.at += (uint32_t)took;
        return;
    }
    if (album_rename.copied < album_rename.data) {
        return;
    }
    if (album_rename.tail_at < album_rename.tail_bytes) { /* the audio all there: the name's chunk */
        const int32_t took = jim_hal_store_stream(0, album_rename.tail + album_rename.tail_at,
                                                  album_rename.tail_bytes - album_rename.tail_at);
        if (took < 0) {
            album_rename_failed();
            return;
        }
        album_rename.tail_at += (uint32_t)took;
        return;
    }
    album_rename.ending = 1; /* the header, then the file whole: next pass on */
}

/* Every main-loop pass: the album. At start the recording's length and overview; while recording, the audio out of the
 * ring to storage as it comes (the owner: saved as it records, up to a side; ADR 0010), then its end, its header and
 * the recorder's state beside it; otherwise the ring kept full around the playhead. Without streaming (a platform may
 * not have it) the recording is what fits the memory, written whole once stopped, as before. */
JIM_COLD void jim_audio_album(void)
{
    const jim_module *e = view[JIM_UNIT_RECORDER][0].module;
    void *state = view[JIM_UNIT_RECORDER][0].state;
    uint8_t *bulk = view[JIM_UNIT_RECORDER][0].bulk;
    const uint32_t ring_frames = records[JIM_UNIT_RECORDER][0].bulk_bytes / 4u, ring_bytes = ring_frames * 4u;
    if (!e || !bulk || album_load.module != e) {
        album_rename_drop("renaming left, the recorder gone: "); /* E362 */
        return; /* no recorder, or not put the way that sets the album up (album_load's fields are set then) */
    }
    if (album_load.pending) {
        if (!album_read_state(e, state)) {
            album_load.pending = 0;
        }
        return;
    }
    const uint32_t growing = e->bulk_recording ? jim_module_call_bulk_recording(e, state) : 0u;
    if (growing) { /* recording: out of the ring as it comes */
        album_load.written = 0;
        album_load.length = 0; /* the old recording is being replaced */
        album_window.first = album_window.end = 0;
        if (!album_load.tried) {
            album_rename_drop("renaming left for a new recording: "); /* E362: one stream at a time; it is replaced */
            album_load.tried = 1;
            album_load.full = 0;
            album_load.tail_set = 0;
            album_load.tail_bytes = album_load.tail_at = 0;
            album_load.sent = album_load.kept = 0;
            album_window.saved = 0;
            char path[JIM_STORE_PATH_MAX + 1u];
            jim_str_copy(path, sizeof path, JIM_ALBUM_DIR "/" JIM_ALBUM_FILE);
            album_load.stream = jim_hal_store_stream_begin(path, 44u);
        }
    }
    if (album_load.stream >= 0 && album_load.sent < (growing ? growing : (e->bulk_used ? jim_module_call_bulk_used(e, state) : 0u))) {
        const uint32_t have = growing ? growing : jim_module_call_bulk_used(e, state);
        const uint32_t off = album_load.sent % ring_bytes;
        uint32_t n = have - album_load.sent < ring_bytes - off ? have - album_load.sent : ring_bytes - off;
        n = n < ALBUM_PIECE ? n : ALBUM_PIECE;
        const int32_t took = album_load.full ? -1 : jim_hal_store_stream(album_load.stream, bulk + off, n);
        if (took < 0) { /* storage full: saved this far; the recorder stops once its ring is unsaved, kept this far */
            if (!album_load.full) {
                jim_hal_log(JIM_LOG_WARN, "album", "storage full: the recording ends here");
            }
            album_load.full = 1;
            if (!growing) {
                album_load.sent = jim_module_call_bulk_used(e, state); /* stopped: on to the end (it closes the file as written) */
            }
        } else {
            album_load.sent += (uint32_t)took;
            album_load.kept = album_load.sent;
            album_window.saved = album_load.sent / 4u;
        }
        return;
    }
    if (growing) {
        return;
    }
    album_load.tried = 0;
    const uint32_t used = e->bulk_used ? jim_module_call_bulk_used(e, state) : 0u;
    if (!used || album_load.written) {
        if (!album_load.ending) {
            const int fed = album_feed(e, state, bulk, ring_frames);
            if (album_load.stream < 0) { /* E362: a name told after the save: the state and the WAV rewritten with it */
                album_state_follow(e, state);
                album_rename_step(fed);
            }
        }
        if (!used) {
            album_load.written = 0;
        }
        return;
    }
    const uint32_t stored = album_load.stream >= 0 && album_load.full ? album_load.kept : used;
    if (album_load.stream >= 0 && !album_load.ending) { /* E362: the audio all sent: the recorder's name after it */
        static uint8_t name_chunk[ALBUM_TAIL_MAX] MAIN_LOOP_DATA;
        if (!album_load.tail_set) {
            const char *told = jim_services_album_told();
            jim_str_copy(album_load.saving_name, sizeof album_load.saving_name, told && !album_load.full ? told : "");
            album_load.tail_bytes = album_tail(name_chunk, album_load.saving_name);
            album_load.tail_at = 0;
            album_load.tail_set = 1;
        }
        if (album_load.tail_at < album_load.tail_bytes) {
            const int32_t took = jim_hal_store_stream(album_load.stream, name_chunk + album_load.tail_at,
                                                      album_load.tail_bytes - album_load.tail_at);
            if (took < 0) { /* no room for it: the recording without its name (past the RIFF's end what was taken) */
                album_load.tail_bytes = 0;
                album_load.saving_name[0] = 0;
            } else {
                album_load.tail_at += (uint32_t)took;
                return;
            }
        }
    }
    uint8_t h[44];
    album_header(h, stored, album_load.stream >= 0 ? album_load.tail_bytes : 0u);
    if (album_load.stream >= 0) { /* everything sent: the header and the file whole, a little a pass */
        album_load.ending = 1;
        const int r = jim_hal_store_stream_end(album_load.stream, h);
        if (r == 1) {
            return;
        }
        album_load.stream = -1;
        album_load.ending = 0;
        album_load.written = 1;
        if (r == 0) {
            jim_str_copy(album_load.wav_name, sizeof album_load.wav_name, album_load.saving_name);
        }
        jim_hal_log(r == 0 ? JIM_LOG_INFO : JIM_LOG_WARN, "album", r == 0 ? "recording saved" : "saving failed");
        if (r == 0 && album_load.saving_name[0]) {
            album_rename_log(JIM_LOG_INFO, "recording saved as ", album_load.saving_name);
        }
    } else { /* no streaming here: the recording whole, without a name (the rename streams too) */
        album_load.written = 1;
        char path[JIM_STORE_PATH_MAX + 1u];
        jim_str_copy(path, sizeof path, JIM_ALBUM_DIR "/" JIM_ALBUM_FILE);
        const int failed = used > ring_bytes || jim_hal_store_write(path, h, sizeof h, bulk, used);
        jim_hal_log(failed ? JIM_LOG_WARN : JIM_LOG_INFO, "album",
                    failed ? "the recording didn't fit in storage" : "recording saved");
        album_load.wav_name[0] = 0;
    }
    album_rename.failed_set = 0; /* a new recording: a name that failed before may be tried again */
    _Alignas(8) uint8_t saved[ALBUM_STATE_MAX]; /* the recorder's state beside it: its length, overview, name */
    const uint32_t n = e->save ? jim_module_call_save(e, state, saved, sizeof saved) : 0u;
    if (n >= 4u && stored < used) { /* storage filled: the recording is what it holds */
        for (unsigned k = 0; k < 4u; k++) {
            saved[k] = (uint8_t)((stored / 4u) >> (8u * k));
        }
        jim_module_call_load(e, state, saved, n, e->state_version);
    }
    if (n) {
        (void)jim_store_write(JIM_ALBUM_DIR, ALBUM_STATE, saved, n);
    }
    { /* E362: the name the state holds now: the one told (the recorder unnames a new recording before it ends) */
        const char *told = jim_services_album_told();
        jim_str_copy(album_load.state_name, sizeof album_load.state_name, told ? told : "");
        album_load.state_known = told != 0;
    }
    album_load.length = stored / 4u;
    album_window.first = album_window.end = 0; /* a recording that filled storage overran its ring: refilled */
    if (stored == used) {
        album_window.first = used / 4u > ring_frames ? used / 4u - ring_frames : 0u; /* the ring holds its end */
        album_window.end = used / 4u;
    }
}
