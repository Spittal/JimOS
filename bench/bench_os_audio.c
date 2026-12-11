/*
 * Cycle benchmark for the core's audio path (jim_os_audio, ADR 0008), in the Blackfin simulator: the slot graph's own
 * cost (draining the queue, the 64-frame passes, summing the channels with saturation, the CPU meters) around
 * modules that cost almost nothing, so what is measured is the core and not a module. One 128-frame block, the size
 * the unit renders (E48), with one channel heard, with two (the second is added to the first), and with the platform's
 * input handed over each block (not monitored: only its level is measured, E246). The master's level is measured in
 * every case (E247): a module linked in, as these are, has every capability, the output service among them.
 * Last, the master module's place (E300): empty in every case before; then a page only, then one with a process().
 * Then a tape of eight tracks lending them to a mixer (E356). The levels service is measured in every case: the live
 * sound's peak, and with the tape and the mixer each track's (a module linked in has the capability "levels" too).
 *
 * Simulator cycles are an instruction-level estimate with no cache, SDRAM or stall model (docs/architecture.md,
 * "What simulator cycle counts mean").
 */
#include "jim/hal.h"
#include "jim/isolate.h"
#include "jim/os.h"
#include "jim/platform/sim.h"

#define BLOCK 128u
#define BLOCKS 200u

/* ---- the HAL, as little as the core needs ---- */

uint32_t jim_hal_present(void)
{
    return 0;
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

void jim_hal_log(jim_log_level level, const char *module, const char *text)
{
    (void)level;
    (void)module;
    jim_sim_puts(text);
    jim_sim_puts("\n");
}

/* ---- a source that costs almost nothing: a constant ---- */

static void dc_init(void *state, const jim_module_config *config)
{
    (void)state;
    (void)config;
}

static void dc_event(void *state, const jim_event *event)
{
    (void)state;
    (void)event;
}

static void dc_process(void *state, const q31 *in_left, const q31 *in_right, q31 *left, q31 *right, uint32_t frames)
{
    (void)state;
    (void)in_left;
    (void)in_right;
    for (uint32_t n = 0; n < frames; n++) {
        left[n] = 0x20000000;
        right[n] = -0x20000000;
    }
}

static const jim_module dc = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_SYNTH,
    .id = "org.jimos.bench.dc",
    .name = "dc",
    .state_size = 4,
    .state_align = 4,
    .params = { { "a", 0 }, { "b", 0 }, { "c", 0 }, { "d", 0 } },
    .init = dc_init,
    .handle_event = dc_event,
    .process = dc_process,
};

/* The same for the drum channel, which takes a drum (E279). */
static const jim_module dc_drum = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_DRUM,
    .id = "org.jimos.bench.dcdrum",
    .name = "dc",
    .state_size = 4,
    .state_align = 4,
    .params = { { "a", 0 }, { "b", 0 }, { "c", 0 }, { "d", 0 } },
    .init = dc_init,
    .handle_event = dc_event,
    .process = dc_process,
};

/* An effect that costs almost nothing (it passes its input through, in place): on the input channel while the input
 * isn't monitored, the core runs it on silence (E282: a channel's effects always run; before, only one with the tail
 * flag did. E279 measured both: 7874 cycles a block skipped, 10020 run). */
static void through_process(void *state, const q31 *in_left, const q31 *in_right, q31 *left, q31 *right,
                            uint32_t frames)
{
    (void)state;
    for (uint32_t n = 0; n < frames; n++) {
        left[n] = in_left[n];
        right[n] = in_right[n];
    }
}

static const jim_module through = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_EFFECT,
    .id = "org.jimos.bench.through",
    .name = "through",
    .state_size = 4,
    .state_align = 4,
    .params = { { "a", 0 }, { "b", 0 }, { "c", 0 }, { "d", 0 } },
    .init = dc_init,
    .handle_event = dc_event,
    .process = through_process,
};

/* E300: master modules (the master's place 0, mixer mode's T2): a page only (no process(): the audio path never
 * calls it), and one whose process() passes the master's sound through before the master's effects (E332). */
static const jim_module second_page = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_MASTER,
    .id = "org.jimos.bench.page",
    .name = "page",
    .state_size = 4,
    .state_align = 4,
    .params = { { "a", 0 } },
    .init = dc_init,
    .handle_event = dc_event,
};

static const jim_module second_through = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_MASTER,
    .id = "org.jimos.bench.second",
    .name = "second",
    .state_size = 4,
    .state_align = 4,
    .params = { { "a", 0 } },
    .init = dc_init,
    .handle_event = dc_event,
    .process = through_process,
};

/* E356: a multitrack of eight tracks that costs almost nothing (each track a constant, the live sound let through)
 * and a mixer that adds track 1, so the tracks are lent and the levels service measures each of them. */
static const jim_tracks_status *bench_tracks;
static void tracks_init(void *state, const jim_module_config *config)
{
    (void)state;
    bench_tracks = config->tracks ? config->tracks->state : 0;
}

static void tape_process(void *state, const q31 *in_left, const q31 *in_right, q31 *left, q31 *right, uint32_t frames)
{
    (void)state;
    const uint32_t lent = bench_tracks ? bench_tracks->lent : 0u;
    for (uint32_t t = 0; t < lent; t++) {
        for (uint32_t n = 0; n < frames; n++) {
            bench_tracks->track[t][n] = (q31)(t << 24);
        }
    }
    for (uint32_t n = 0; n < frames; n++) {
        left[n] = in_left[n];
        right[n] = in_right[n];
    }
}

static void mixer_process(void *state, const q31 *in_left, const q31 *in_right, q31 *left, q31 *right,
                          uint32_t frames)
{
    (void)state;
    const q31 *one = bench_tracks && bench_tracks->lent ? bench_tracks->track[0] : 0;
    for (uint32_t n = 0; n < frames; n++) {
        left[n] = in_left[n] + (one ? one[n] : 0);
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
    .handle_event = dc_event,
    .process = tape_process,
};

static const jim_module mixer8 = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_MIXER,
    .id = "org.jimos.bench.mixer8",
    .name = "mixer8",
    .state_size = 4,
    .state_align = 4,
    .params = { { "a", 0 } },
    .init = tracks_init,
    .handle_event = dc_event,
    .process = mixer_process,
};

#if defined(BENCH_ISOLATED)
static int in_render; /* the exchange asked for is the audio path's */
#endif

/* `input`: the platform hands over a block of input first, as the unit does (E246: the core measures its level). */
static uint32_t mean_block(int input)
{
    static q31 left[BLOCK], right[BLOCK], in_left[BLOCK], in_right[BLOCK];
    uint64_t total = 0;
    for (uint32_t n = 0; n < BLOCK; n++) {
        in_left[n] = (q31)(n * 0x00400000u) - 0x10000000; /* both signs, rising: the peak moves every frame */
        in_right[n] = -in_left[n];
    }
#if defined(BENCH_ISOLATED)
    in_render = 1;
#endif
    for (uint32_t b = 0; b < BLOCKS; b++) {
        const uint32_t start = jim_cycles();
        if (input) {
            jim_os_audio_in(in_left, in_right, BLOCK);
        }
        jim_os_audio(left, right, BLOCK);
        total += jim_cycles() - start;
    }
#if defined(BENCH_ISOLATED)
    in_render = 0;
#endif
    return (uint32_t)(total / BLOCKS);
}

static void report(const char *label, uint32_t mean)
{
    const uint32_t tenths = (mean * 10u + BLOCK - 1u) / BLOCK; /* per stereo frame, rounded up */
#if defined(BENCH_ISOLATED)
    jim_sim_puts("core audio, isolated | ");
#else
    jim_sim_puts("core audio | ");
#endif
    jim_sim_puts(label);
    jim_sim_puts(" | block mean ");
    jim_sim_put_u32(mean);
    jim_sim_puts(" | cycles/frame ");
    jim_sim_put_u32(tenths / 10u);
    jim_sim_puts(".");
    jim_sim_put_u32(tenths % 10u);
    jim_sim_puts("\n");
}

#if defined(BENCH_ISOLATED)
/* E374: bench_os_audio_isolated: the same cases with every module isolated, as all are on the unit (ADR 0019). The
 * platform's part (the change to user mode and back: about 800 cycles a call on the unit, E253) is not here: `call`
 * calls the function directly, so what is added to the cases above is the core's own glue around an isolated call
 * (finding the module, the exchange, the copies in and out). 24 other modules are opened first, so the ones measured
 * are found at places 24 and up, as a module in the middle of the unit's set is. */
static uint32_t iso_call(void *domain, const void *fn, const uint32_t *args, uint32_t nargs, uint32_t budget,
                         uint32_t flags, jim_isolate_end *end)
{
    typedef uint32_t (*six)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
    uint32_t a[6] = { 0 };
    (void)domain;
    (void)budget;
    (void)flags;
    for (uint32_t i = 0; i < nargs && i < 6u; i++) {
        a[i] = args[i];
    }
    end->ret = ((six)(uintptr_t)fn)(a[0], a[1], a[2], a[3], a[4], a[5]);
    end->elapsed = end->gates = end->levels = end->context = 0;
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

static void *iso_take(void *domain, uint32_t bytes, uint32_t flags, uint32_t *got)
{
    static _Alignas(4096) uint8_t pool[64u * 4096u];
    static uint32_t used;
    const uint32_t want = (bytes + 4095u) & ~4095u;
    (void)domain;
    (void)flags;
    if (used + want > sizeof pool) {
        return 0;
    }
    used += want;
    *got = want;
    return pool + used - want;
}

static void iso_give(void *domain, void *page)
{
    (void)domain;
    (void)page;
}

static void iso_wipe(void *domain, void *p, uint32_t bytes)
{
    (void)domain;
    jim_hal_clear(p, bytes);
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

static const jim_isolation_ops iso_ops = {
    .call = iso_call,
    .open = iso_open,
    .close = iso_close,
    .take = iso_take,
    .give = iso_give,
    .wipe = iso_wipe,
    .exchange = iso_exchange,
    .readable = iso_readable,
};

static void isolate_all(void)
{
    static jim_module others[24];
    const jim_module *const mine[] = { &dc, &dc_drum, &through, &second_page, &second_through, &tape8, &mixer8 };
    jim_os_isolation(&iso_ops);
    for (unsigned i = 0; i < 24u; i++) {
        others[i] = dc;
        jim_isolate_open(&others[i], 0, 0, 0);
    }
    for (unsigned i = 0; i < sizeof mine / sizeof mine[0]; i++) {
        jim_isolate_open(mine[i], 0, 0, 0);
    }
}
#endif

int main(void)
{
    static uint32_t synth_state, drum_state;
    static _Alignas(32) uint8_t fast[16384];
    jim_os_memory(fast, sizeof fast, 0, 0); /* the input channel's effect; the roles' shares, the tape's tracks */
#if defined(BENCH_ISOLATED)
    isolate_all();
#endif
    jim_os_set_module(JIM_SLOT_SYNTH, &dc, &synth_state, sizeof synth_state, 0, 0);
    report("one channel heard", mean_block(0));
    jim_os_set_module(JIM_SLOT_DRUM, &dc_drum, &drum_state, sizeof drum_state, 0, 0);
    report("two channels heard", mean_block(0));
    report("two channels heard, the platform's input (its level measured, not heard)", mean_block(1));
    jim_os_insert(JIM_UNIT_INPUT, 1, &through);
    report("the same, an effect on the silent input channel", mean_block(1));
    jim_os_put(JIM_UNIT_MASTER, 0, &second_page);
    report("the same, a master module that is a page only", mean_block(1));
    jim_os_put(JIM_UNIT_MASTER, 0, &second_through);
    report("the same, a master module with a process()", mean_block(1));
    static uint64_t tape_state, mixer_state;
    jim_os_set_module(JIM_SLOT_TAPE, &tape8, &tape_state, sizeof tape_state, 0, 0);
    jim_os_set_module(JIM_SLOT_MIXER, &mixer8, &mixer_state, sizeof mixer_state, 0, 0);
    report("the same, a tape of 8 tracks and a mixer (E356: 8 tracks' levels measured)", mean_block(1));
    return 0;
}

/* M7: no input gain here */
int jim_hal_input_gain(int32_t half_db)
{
    return half_db;
}
