/*
 * jimos module bench (E404): any module's cost, measured the way the unit runs it, in the Blackfin simulator. Not a
 * benchmark of one module: the module is a module file (.jmod, built for the unit) put into this program by
 * `jimos module bench` (tools/jimos_module.py: mkjmod's cfile, module_bench_file.h), and this program is the core.
 *
 * The file is loaded as the unit loads a pushed one (jim_os_module_load: checked, linked against the core's export
 * table), isolated as every module without "privileged" is (ADR 0019; the isolation's calls made directly, as
 * bench_os_audio_isolated's are: the core's glue is there, the platform's change of mode is not), and put where its
 * kind goes (a channel's source, an effect after a saw, the note effect, a modulator routed to the saw, the master's
 * place, the tape, the mixer beside a tape that lends eight tracks, the clock, the recorder). The core sends it its
 * values (E399: on whole shown steps, as a fresh module gets them), its notes (MIDI, velocity 100: the keyboard's
 * path) and its audio, 128-frame blocks as the unit renders them, with the main loop's ticks between.
 *
 * The cases: its initial values; each parameter at each end (a choice: each of its values) with the rest initial;
 * every parameter at 0, every one at the top; an instrument's chord two octaves down and up; the tape rolling and
 * recording. A line a case:
 *   module bench | CASE | chunk mean M | chunk worst W | cpu/1000 C | budget/1000 B [| meter/1000 U]
 * chunk: its process (notes, modulate) for one 64-frame chunk, from the isolation's own timing. budget/1000: its worst
 * call from the audio path (an event's too) against JIM_ISOLATE_BUDGET_AUDIO, as the unit holds each call to it
 * (isolation stops a module at 1000). cpu/1000: its share of the audio time, every audio-path call counted. meter: the core's own CPU meter for
 * its place, as the unit's log shows it (`jimos perf capture`), for the initial case only (a second of audio). Then its screen, where a mode key shows its page: a
 * frame as the unit draws it (written down as a list, played into 8 strips of 20 rows), and its draw() alone.
 *
 * Simulator cycles are an instruction-level estimate with no cache, SDRAM or stall model (docs/architecture.md, "What
 * simulator cycle counts mean"); module code on the unit has run 1.1 to 1.25 times these (E398), drawing 4 to 5 times
 * (E151). The unit decides: `jimos perf capture` with the module installed.
 */
#include "jim/gfx.h"
#include "jim/hal.h"
#include "jim/input.h"
#include "jim/isolate.h"
#include "jim/modfile.h"
#include "jim/os.h"
#include "jim/platform/sim.h"

#include "module_bench_file.h" /* jim_bench_jmod[], jim_bench_jmod_bytes: the module file (tools/jimos_module.py) */

#define W 320
#define H 160
#define STRIP 20
#define BLOCK 128u
#define WARM 16u     /* blocks before measuring: glides settle, voices start */
#define MEASURED 32u  /* blocks measured: 64 calls of 64 frames (the simulator is exact: no spread to average) */
#define METER 352u    /* blocks more for the initial case: past the core's one-second meter */
#define FRAMES 6u

static q31 out_l[BLOCK], out_r[BLOCK], in_l[BLOCK], in_r[BLOCK];
static uint32_t now_ms;

/* ---- the isolation: calls made directly, timed (the unit's platform switches mode around them: E253) ---- */

static int in_render;
static const jim_module *module; /* the one measured */
/* audio: every call from the audio path (its events too), held to the budget; chunk: its process, notes or modulate */
static uint32_t audio_total, audio_worst, chunk_calls, chunk_total, chunk_worst, draw_calls, draw_total;

static uint32_t iso_call(void *domain, const void *fn, const uint32_t *args, uint32_t nargs, uint32_t budget,
                         uint32_t flags, jim_isolate_end *end)
{
    typedef uint32_t (*six)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
    uint32_t a[6] = { 0 };
    (void)domain;
    for (uint32_t i = 0; i < nargs && i < 6u; i++) {
        a[i] = args[i];
    }
    const uint32_t t0 = jim_cycles();
    end->ret = ((six)(uintptr_t)fn)(a[0], a[1], a[2], a[3], a[4], a[5]);
    const uint32_t spent = jim_cycles() - t0;
    if (budget == JIM_ISOLATE_BUDGET_AUDIO) {
        audio_total += spent;
        audio_worst = spent > audio_worst ? spent : audio_worst;
        if (module && (fn == (const void *)module->process || fn == (const void *)module->notes ||
                       fn == (const void *)module->modulate)) {
            chunk_calls++;
            chunk_total += spent;
            chunk_worst = spent > chunk_worst ? spent : chunk_worst;
        }
    } else if (flags & JIM_ISOLATE_DRAW) {
        draw_calls++;
        draw_total += spent;
    }
    end->elapsed = spent;
    end->gates = end->levels = end->context = 0;
    return end->status = JIM_ISOLATE_RETURNED;
}

static void *iso_open(void)
{
    static uint32_t domains;
    return (void *)(uintptr_t)(0x100u + domains++);
}

static void iso_close(void *domain)
{
    (void)domain;
}

/* Pages from a pool, given back and taken again: each case puts the module afresh, with the same sizes. */
#define POOL_BYTES (12u << 20)
#define PAGES_MAX 256u
static _Alignas(4096) uint8_t pool[POOL_BYTES];
static struct {
    uint32_t at, bytes;
    uint8_t used;
} pages[PAGES_MAX];
static uint32_t pool_used, page_count;

static void *iso_take(void *domain, uint32_t bytes, uint32_t flags, uint32_t *got)
{
    (void)domain;
    (void)flags;
    const uint32_t want = (bytes + 4095u) & ~4095u;
    for (uint32_t i = 0; i < page_count; i++) {
        if (!pages[i].used && pages[i].bytes == want) {
            pages[i].used = 1;
            *got = want;
            return pool + pages[i].at;
        }
    }
    if (page_count == PAGES_MAX || pool_used + want > POOL_BYTES) {
        return 0;
    }
    pages[page_count].at = pool_used;
    pages[page_count].bytes = want;
    pages[page_count].used = 1;
    page_count++;
    pool_used += want;
    *got = want;
    return pool + pool_used - want;
}

static void iso_give(void *domain, void *page)
{
    (void)domain;
    for (uint32_t i = 0; i < page_count; i++) {
        if (pool + pages[i].at == (uint8_t *)page) {
            pages[i].used = 0;
        }
    }
}

static void iso_wipe(void *domain, void *p, uint32_t bytes)
{
    (void)domain;
    uint8_t *b = p;
    for (uint32_t i = 0; i < bytes; i++) {
        b[i] = 0;
    }
}

static void *iso_exchange(void *domain, uint32_t *bytes, int *audio)
{
    static _Alignas(32) uint8_t exchange[2][4096];
    (void)domain;
    *audio = in_render;
    *bytes = in_render ? 2848u : 4096u; /* the unit's: the audio path's is a page less its 1248-byte stack (E331) */
    return exchange[in_render ? 0 : 1];
}

static int iso_readable(const void *p, uint32_t bytes)
{
    (void)p;
    (void)bytes;
    return 1;
}

static void *iso_draw_window(uint32_t *bytes)
{
    static _Alignas(32) uint8_t window[1u << 20]; /* the unit's: its MB less the main loop's stack and exchange */
    *bytes = sizeof window;
    return window;
}

static void *iso_lend(void *domain, void *base, uint32_t bytes, uint32_t *got)
{
    (void)domain;
    *got = base ? bytes : 0u; /* all of it: the unit's page sizes aren't modelled */
    return base;
}

static const jim_isolation_ops iso_ops = {
    .call = iso_call,
    .open = iso_open,
    .close = iso_close,
    .take = iso_take,
    .give = iso_give,
    .wipe = iso_wipe,
    .exchange = iso_exchange,
    .readable = iso_readable,
    .draw_window = iso_draw_window,
    .lend = iso_lend,
};

/* ---- the screen, drawn as the unit draws it (hal_op1.c, E389): a list, played into 8 strips ---- */

static jim_rgb565 strip[W * STRIP] __attribute__((aligned(4)));
static uint16_t words[32768];
static jim_list list;
static jim_list_bands bands;

static uint32_t draw_frame(void)
{
    const uint32_t t0 = jim_cycles();
    const jim_canvas rec = jim_list_canvas(&list, words, sizeof words / sizeof words[0], W, H);
    jim_os_draw(&rec);
    jim_list_bands_make(&list, &bands, STRIP, H / STRIP);
    for (int s = 0; s < H / STRIP; s++) {
        const jim_canvas c = { strip, W, STRIP, W, 0, s * STRIP, 0 };
        jim_list_play_band(&list, &bands, s, &c);
    }
    return jim_cycles() - t0;
}

/* ---- the HAL, as little as the core needs ---- */

uint32_t jim_hal_present(void)
{
    return 0; /* the frames are drawn by screen(), timed */
}

uint32_t jim_hal_refreshes(uint32_t *period_us)
{
    *period_us = 0; /* no refresh to lock to (E179): the core's own frame clock */
    return 0;
}

uint32_t jim_hal_cycles(void)
{
    return jim_cycles(); /* as the unit: the CPU meters read the core's counter */
}

uint32_t jim_hal_cycles_hz(void)
{
    return 400000000u;
}

void jim_hal_clear(void *p, uint32_t bytes)
{
    uint8_t *b = p;
    for (uint32_t i = 0; i < bytes; i++) {
        b[i] = 0;
    }
}

int jim_hal_sound_in_select(jim_sound_in source)
{
    (void)source;
    return -1;
}

int jim_hal_usb_out(jim_usb_out what)
{
    (void)what;
    return -1;
}

int jim_hal_battery_low(void)
{
    return 0;
}

/* M7: no accelerometer here */
int jim_hal_radio_tune(uint16_t freq)
{
    (void)freq;
    return -1;
}

int jim_hal_radio_seek(int up)
{
    (void)up;
    return -1;
}

int jim_hal_usb_power(void)
{
    return -1;
}

int jim_hal_clock_set(const jim_hal_datetime *to)
{
    (void)to;
    return JIM_CLOCK_SET_FAILED;
}

int jim_hal_clock(jim_hal_datetime *out)
{
    (void)out;
    return -1;
}

int jim_hal_volume(void)
{
    return -1;
}

int jim_hal_radio_status(uint16_t *freq, uint8_t *rssi, uint8_t *snr, uint8_t *busy)
{
    (void)freq;
    (void)rssi;
    (void)snr;
    (void)busy;
    return -1;
}

int jim_hal_motion(int16_t mg[3])
{
    (void)mg;
    return -1;
}

int jim_hal_jacks(void)
{
    return -1;
}

int jim_hal_speaker(int on)
{
    (void)on;
    return -1;
}

int jim_hal_battery_charging(void)
{
    return -1;
}

int jim_hal_battery_percent(void)
{
    return -1;
}

void jim_hal_log(jim_log_level level, const char *from, const char *text)
{
    if (level >= JIM_LOG_WARN) { /* why something was refused or stopped; the rest is quiet: the figures are the output */
        jim_sim_puts("log: ");
        jim_sim_puts(from);
        jim_sim_puts(": ");
        jim_sim_puts(text);
        jim_sim_puts("\n");
    }
}


int jim_hal_input_gain(int32_t half_db)
{
    return half_db;
}


/* ---- what the module hears: a saw on the synth channel (an effect's input, a note effect's and a modulator's
 * channel), and for a mixer a tape that lends eight tracks, each a constant (bench_os_audio's) ---- */

static void none_init(void *state, const jim_module_config *config)
{
    (void)state;
    (void)config;
}

static void none_event(void *state, const jim_event *event)
{
    (void)state;
    (void)event;
}

static void saw_process(void *state, const q31 *in_left, const q31 *in_right, q31 *left, q31 *right, uint32_t frames)
{
    uint32_t *phase = state;
    (void)in_left;
    (void)in_right;
    for (uint32_t n = 0; n < frames; n++) {
        *phase += 0x01000000u; /* 172 Hz, full scale */
        left[n] = (q31)*phase;
        right[n] = -(q31)*phase;
    }
}

static const jim_module saw = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_SYNTH,
    .id = "org.jimos.bench.saw",
    .name = "saw",
    .state_size = 4,
    .state_align = 4,
    .params = { { "a", 0 }, { "b", 0 }, { "c", 0 }, { "d", 0 } },
    .init = none_init,
    .handle_event = none_event,
    .process = saw_process,
};

static const jim_tracks_status *lent_tracks;
static void tracks_init(void *state, const jim_module_config *config)
{
    (void)state;
    lent_tracks = config->tracks ? config->tracks->state : 0;
}

static void tape8_process(void *state, const q31 *in_left, const q31 *in_right, q31 *left, q31 *right,
                          uint32_t frames)
{
    (void)state;
    const uint32_t lent = lent_tracks ? lent_tracks->lent : 0u;
    for (uint32_t t = 0; t < lent; t++) {
        for (uint32_t n = 0; n < frames; n++) {
            lent_tracks->track[t][n] = (q31)(t << 24);
        }
    }
    for (uint32_t n = 0; n < frames; n++) {
        left[n] = in_left[n];
        right[n] = in_right[n];
    }
}

static const jim_module tape8 = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_TAPE,
    .id = "org.jimos.bench.tape8",
    .name = "tape8",
    .state_size = 4,
    .state_align = 4,
    .tracks = 8,
    .params = { { "a", 0 } },
    .init = tracks_init,
    .handle_event = none_event,
    .process = tape8_process,
};

/* ---- time passing, keys, notes ---- */

static uint32_t frames_run;

static void run(uint32_t blocks, int input)
{
    for (uint32_t b = 0; b < blocks; b++) {
        if (input) {
            jim_os_audio_in(in_l, in_r, BLOCK);
        }
        in_render = 1;
        jim_os_audio(out_l, out_r, BLOCK);
        in_render = 0;
        frames_run += BLOCK;
        if (b % 4u == 3u) { /* the main loop between blocks, about every 12 ms */
            now_ms = (uint32_t)((uint64_t)frames_run * 1000u / 44100u);
            jim_os_tick(now_ms);
        }
    }
}

static void key(const char *name, int down)
{
    const jim_input e = { down ? JIM_INPUT_KEY_DOWN : JIM_INPUT_KEY_UP, (uint8_t)jim_key_from_name(name), 0 };
    jim_os_input(&e, now_ms);
    run(4, 0);
}

static void press(const char *name)
{
    key(name, 1);
    key(name, 0);
}

static const uint8_t synth_chord[8] = { 48, 52, 55, 60, 64, 67, 71, 72 }; /* C3 to C5 (bench_instruments, E326) */
static const uint8_t drum_chord[8] = { 36, 38, 40, 41, 43, 45, 47, 48 };   /* eight of the drum's 24 keys */

/* MIDI plays the instrument chosen last (jim_os_midi): the drum's or the synth's mode key first. */
static void notes(const jim_module *m, int on, int shift)
{
    const int drum = m->kind == JIM_MODULE_DRUM || m->kind == JIM_MODULE_DRUM_EXPRESSION;
    const uint8_t *chord = drum ? drum_chord : synth_chord;
    if (on) {
        press(drum ? "drum" : "synth");
    }
    for (unsigned k = 0; k < 8u; k++) {
        jim_os_midi(on ? 0x90 : 0x80, (uint8_t)(chord[k] + shift), on ? 100 : 0);
    }
}

/* ---- where a kind goes ---- */

typedef struct where {
    jim_unit unit;
    unsigned place;
    const char *mode; /* the mode key that shows its page, or null */
    int plays;        /* it is played: the chord is held while it is measured */
} where;

static where where_of(const jim_module *m)
{
    switch (m->kind) {
    case JIM_MODULE_SYNTH: return (where){ JIM_UNIT_SYNTH, 0, "synth", 1 };
    case JIM_MODULE_DRUM: return (where){ JIM_UNIT_DRUM, 0, "drum", 1 };
    case JIM_MODULE_INPUT: return (where){ JIM_UNIT_INPUT, 0, 0, 0 };
    case JIM_MODULE_EFFECT: return (where){ JIM_UNIT_SYNTH, 1, 0, 1 };
    case JIM_MODULE_MASTER: return (where){ JIM_UNIT_MASTER, 0, 0, 1 };
    case JIM_MODULE_NOTE: return (where){ JIM_UNIT_SYNTH, JIM_NOTE_PLACE, 0, 1 };
    case JIM_MODULE_SYNTH_EXPRESSION: return (where){ JIM_UNIT_SYNTH, JIM_STYLE_PLACE, 0, 1 };
    case JIM_MODULE_DRUM_EXPRESSION: return (where){ JIM_UNIT_DRUM, JIM_STYLE_PLACE, 0, 1 };
    case JIM_MODULE_MODULATOR: return (where){ JIM_UNIT_SYNTH, JIM_MOD_PLACE, 0, 1 };
    case JIM_MODULE_TAPE: return (where){ JIM_UNIT_TAPE, 0, "tape", 1 };
    case JIM_MODULE_MIXER: return (where){ JIM_UNIT_MIXER, 0, "mixer", 1 };
    case JIM_MODULE_RECORDER: return (where){ JIM_UNIT_RECORDER, 0, 0, 1 };
    case JIM_MODULE_CLOCK: return (where){ JIM_UNIT_CLOCK, 0, 0, 1 };
    default: return (where){ JIM_UNITS, 0, 0, 0 }; /* a utility: a page, no place in the audio path */
    }
}

static where at;

/* The module put afresh where its kind goes, with `values` (q15; JIM_OS_NO_VALUE: its initial one; null: all initial)
 * as the core sends them. 0, or -1. */
static int place(const int16_t *values)
{
    int r;
    switch (module->kind) {
    case JIM_MODULE_SYNTH:
    case JIM_MODULE_DRUM:
    case JIM_MODULE_INPUT:
        r = jim_os_set_source(at.unit, module, values, 0, 0, 0, 0);
        break;
    case JIM_MODULE_EFFECT:
        if (jim_os_chain_length(at.unit)) {
            (void)jim_os_remove(at.unit, 1);
            run(4, 0);
        }
        r = jim_os_insert_loaded(at.unit, 1, module, values, 0, 0, 0, 0);
        break;
    default:
        r = jim_os_put_loaded(at.unit, at.place, module, values, 0, 0, 0);
        if (!r && module->kind == JIM_MODULE_MODULATOR) {
            r = jim_os_route(at.unit, 0, JIM_UNIT_SYNTH, 0, 0); /* it moves the saw's first parameter */
        }
        break;
    }
    run(4, 0); /* the old one let go, the new one's events in */
    return r;
}

static void say(const char *what, int value)
{
    jim_sim_puts("module bench | ");
    jim_sim_puts(what);
    if (value >= 0) {
        jim_sim_puts(" ");
        jim_sim_put_u32((uint32_t)value);
    }
}

static uint32_t worst_cpu;
static const char *worst_what;
static int worst_value;

static void measure(const char *what, int value, int meter)
{
    const int input = module->kind == JIM_MODULE_INPUT;
    run(WARM, input);
    audio_total = audio_worst = chunk_calls = chunk_total = chunk_worst = 0;
    run(MEASURED, input);
    const uint32_t frames = MEASURED * BLOCK;
    /* cycles over the frames' time: 400 MHz x frames / 44100 */
    const uint32_t cpu = (uint32_t)((uint64_t)audio_total * 44100u * 1000u / ((uint64_t)frames * 400000000u));
    say(what, value);
    if (jim_os_module_privileged(module) == 1) {
        jim_sim_puts(" | privileged: not timed by call");
    } else {
        jim_sim_puts(" | chunk mean ");
        jim_sim_put_u32(chunk_calls ? chunk_total / chunk_calls : 0u);
        jim_sim_puts(" | chunk worst ");
        jim_sim_put_u32(chunk_worst);
        jim_sim_puts(" | cpu/1000 ");
        jim_sim_put_u32(cpu);
        jim_sim_puts(" | budget/1000 ");
        jim_sim_put_u32((uint32_t)((uint64_t)audio_worst * 1000u / JIM_ISOLATE_BUDGET_AUDIO));
    }
    if (meter && at.unit < JIM_UNITS) {
        run(METER, input);
        jim_sim_puts(" | meter/1000 ");
        jim_sim_put_u32(jim_os_cpu(at.unit, at.place));
    }
    jim_sim_puts("\n");
    if (cpu >= worst_cpu) {
        worst_cpu = cpu;
        worst_what = what;
        worst_value = value;
    }
}

/* One case: put afresh with `values`, played (the chord, shifted) if its kind is, measured, let go. */
static void one(const char *what, int value, const int16_t *values, int shift)
{
    if (place(values) != 0) {
        say(what, value);
        jim_sim_puts(" | refused (the core's log says why)\n");
        return;
    }
    if (at.plays) {
        notes(module, 1, shift);
    }
    measure(what, value, values == 0 && shift == 0);
    if (at.plays) {
        notes(module, 0, shift);
    }
    run(4, 0);
}

static unsigned choices(unsigned p)
{
    unsigned n = 0;
    while (module->choices[p] && module->choices[p][n]) {
        n++;
    }
    return n;
}

static void cases(void)
{
    int16_t values[JIM_PARAM_COUNT];
    for (unsigned p = 0; p < JIM_PARAM_COUNT; p++) {
        values[p] = JIM_OS_NO_VALUE;
    }
    one("initial", -1, 0, 0);
    for (unsigned p = 0; p < JIM_PARAM_COUNT; p++) {
        if (!module->params[p].name || (module->endless & (1u << p))) {
            continue;
        }
        const unsigned n = choices(p) >= 2u ? choices(p) : 2u;
        for (unsigned c = 0; c < n; c++) {
            values[p] = (int16_t)(c * (unsigned)Q15_MAX / (n - 1u));
            one(module->params[p].name, values[p], values, 0);
        }
        values[p] = JIM_OS_NO_VALUE;
    }
    for (unsigned p = 0; p < JIM_PARAM_COUNT; p++) {
        values[p] = 0;
    }
    one("every setting", 0, values, 0);
    for (unsigned p = 0; p < JIM_PARAM_COUNT; p++) {
        values[p] = Q15_MAX;
    }
    one("every setting", Q15_MAX, values, 0);
    if (module->kind == JIM_MODULE_SYNTH || module->kind == JIM_MODULE_NOTE) {
        one("two octaves down", -1, 0, -24);
        one("two octaves up", -1, 0, 24);
    }
    if (module->kind == JIM_MODULE_TAPE && place(0) == 0) { /* a take recorded with the chord held, then played */
        notes(module, 1, 0);
        press("tape");
        key("rec", 1);
        press("play");
        key("rec", 0);
        measure("recording", -1, 0);
        press("stop");
        notes(module, 0, 0);
        run(40, 0);
        key("stop", 1);
        press("left"); /* back to the start */
        key("stop", 0);
        press("play");
        measure("rolling", -1, 0);
        press("stop");
        run(8, 0);
    }
}

static void screen(void)
{
    if (!at.mode || place(0) != 0) {
        jim_sim_puts("module bench | screen | not measured: no mode key shows its page\n");
        return;
    }
    if (at.plays) {
        notes(module, 1, 0);
    }
    press(at.mode); /* after the notes: playing chose the channel */
    run(28, 0);
    uint32_t total = 0, worst = 0;
    draw_calls = draw_total = 0;
    for (uint32_t f = 0; f < FRAMES; f++) {
        run(14, 0); /* 40 ms: the page moves between frames */
        const uint32_t spent = draw_frame();
        total += spent;
        worst = spent > worst ? spent : worst;
    }
    const uint32_t mean = total / FRAMES;
    jim_sim_puts("module bench | screen | frame mean ");
    jim_sim_put_u32(mean);
    jim_sim_puts(" | frame worst ");
    jim_sim_put_u32(worst);
    jim_sim_puts(" | its draw mean ");
    jim_sim_put_u32(draw_total / FRAMES);
    jim_sim_puts(" | frame/1000 of 42 Hz ");
    jim_sim_put_u32((uint32_t)((uint64_t)mean * 42u * 1000u / 400000000u));
    jim_sim_puts("\n");
    if (at.plays) {
        notes(module, 0, 0);
    }
}

static const char *kind_name(uint32_t kind)
{
    static const char *const names[] = { "?", "synth", "effect", "input", "tape", "note", "modulator", "mixer",
                                         "recorder", "clock", "utility", "drum", "synth-expression",
                                         "drum-expression", "master" };
    return kind < sizeof names / sizeof names[0] ? names[kind] : "?";
}

int main(void)
{
    static _Alignas(32) uint8_t fast[65536], fast_more[65536];
    static _Alignas(32) uint8_t slow[32u << 20]; /* the tape's and the recorder's big memory fit (the unit gives 20 MB) */
    static _Alignas(32) uint8_t code[2u << 20];
    static _Alignas(32) uint8_t idle_scratch[W * STRIP * 2];
    static uint64_t audio_scratch[1024 / 8];
    static _Alignas(32) uint8_t file[2u << 20];
    if (jim_bench_jmod_bytes < 64u || jim_bench_jmod_bytes > sizeof file) {
        jim_sim_puts("module bench: no module file in this build (jimos module bench DIR puts one in)\n");
        return 0;
    }
    for (uint32_t i = 0; i < jim_bench_jmod_bytes; i++) { /* aligned, as a file read into memory is */
        file[i] = jim_bench_jmod[i];
    }
    jim_modfile_info info;
    const char *no = jim_modfile_check(file, jim_bench_jmod_bytes, &info);
    if (no) {
        jim_sim_puts("module bench: the file is refused: ");
        jim_sim_puts(no);
        jim_sim_puts("\n");
        return 1;
    }
    jim_os_memory(fast, sizeof fast, slow, sizeof slow);
    jim_os_memory_fast_more(fast_more, sizeof fast_more);
    jim_os_idle_scratch(idle_scratch, sizeof idle_scratch);
    jim_os_audio_scratch(audio_scratch, sizeof audio_scratch);
    jim_os_isolation(&iso_ops);
    jim_os_module_setup(code, sizeof code, jim_exports, jim_export_count, 0);
    jim_os_set_source(JIM_UNIT_SYNTH, &saw, 0, 0, 0, 0, 0);
    jim_os_start(W, H, (jim_rect){ 0, 0, W, H }, 0);
    run(8, 0);
    char why[96];
    if (jim_os_module_load(file, jim_bench_jmod_bytes, "bench", why, sizeof why) != 0) {
        jim_sim_puts("module bench: not loaded: ");
        jim_sim_puts(why);
        jim_sim_puts("\n");
        return 1;
    }
    run(8, 0);
    char id[64];
    for (uint32_t i = 0; i < sizeof id; i++) { /* the id in the file isn't terminated in every format: copied */
        id[i] = info.id[i];
        if (!id[i]) {
            break;
        }
    }
    id[sizeof id - 1] = 0;
    module = jim_os_module_find(id);
    if (!module) {
        jim_sim_puts("module bench: loaded, but not found by its id\n");
        return 1;
    }
    at = where_of(module);
    jim_sim_puts("module bench: ");
    jim_sim_puts(module->name);
    jim_sim_puts(" (");
    jim_sim_puts(id);
    jim_sim_puts(", ");
    jim_sim_puts(kind_name(module->kind));
    jim_sim_puts(jim_os_module_privileged(module) == 1 ? ", privileged" : ", isolated");
    jim_sim_puts(")\n");
    if (module->kind == JIM_MODULE_MIXER) { /* the tracks it mixes */
        jim_os_put(JIM_UNIT_TAPE, 0, &tape8);
        run(8, 0);
    }
    if (at.unit == JIM_UNITS) {
        jim_sim_puts("module bench | a utility: no place in the audio path\n");
    } else {
        cases();
        jim_sim_puts("module bench | worst | ");
        jim_sim_puts(worst_what ? worst_what : "none");
        if (worst_value >= 0) {
            jim_sim_puts(" ");
            jim_sim_put_u32((uint32_t)worst_value);
        }
        jim_sim_puts(" | cpu/1000 ");
        jim_sim_put_u32(worst_cpu);
        jim_sim_puts("\n");
    }
    screen();
    return 0;
}
