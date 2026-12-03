/* The slot graph (ADR 0008, E99): channels summed, insert chains in order, the master's effects after, live inserts and
 * removals between blocks, memory given back, the chain's cap, and the CPU meters' arithmetic. Tiny modules whose
 * output says what ran, in which order. */
#include "jim/hal.h"
#include "jim/os.h"
#include "../core/os/src/audio.h" /* jim_audio_guard: the core's own, tested here */
#include "support/test.h"

/* ---- the HAL, as little as the core needs ---- */

static uint32_t fake_cycles, cycles_step;

uint32_t jim_hal_present(void)
{
    return 0;
}

uint32_t jim_hal_present_area(jim_rect area)
{
    (void)area;
    return 0;
}

uint32_t jim_hal_cycles(void)
{
    fake_cycles += cycles_step; /* each read a step on: a process() between two reads "costs" one step */
    return fake_cycles;
}

uint32_t jim_hal_cycles_hz(void)
{
    return JIM_SAMPLE_RATE * 1000u; /* 1000 cycles a frame */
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

int jim_hal_battery_low(void)
{
    return 0;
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
    (void)text;
}

/* ---- test modules ---- */

typedef struct {
    q31 value;
} one_state;

static void one_init(void *state, const jim_module_config *config)
{
    (void)config;
    ((one_state *)state)->value = 0;
}

static void one_event(void *state, const jim_event *e)
{
    if (e->type == JIM_EVENT_PARAM && e->param == 0) {
        ((one_state *)state)->value = (q31)e->value; /* the source's constant, or the effect's amount */
    }
}

static void dc(void *state, const q31 *il, const q31 *ir, q31 *ol, q31 *or_, uint32_t n)
{
    (void)il;
    (void)ir;
    for (uint32_t i = 0; i < n; i++) {
        ol[i] = or_[i] = ((one_state *)state)->value;
    }
}

static void times2(void *state, const q31 *il, const q31 *ir, q31 *ol, q31 *or_, uint32_t n)
{
    (void)state;
    for (uint32_t i = 0; i < n; i++) {
        ol[i] = il[i] * 2;
        or_[i] = ir[i] * 2;
    }
}

static void plus(void *state, const q31 *il, const q31 *ir, q31 *ol, q31 *or_, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        ol[i] = il[i] + ((one_state *)state)->value;
        or_[i] = ir[i] + ((one_state *)state)->value;
    }
}

#define MODULE(var, kind_, id_, name_, fn, start)                                                                    \
    static const jim_module var = {                                                                                  \
        .abi_version = JIM_MODULE_ABI_VERSION, .kind = kind_, .id = id_, .name = name_,                              \
        .state_size = sizeof(one_state), .state_align = 4,                                                           \
        .params = { { "a", start }, { "b", 0 }, { "c", 0 }, { "d", 0 } },                                            \
        .init = one_init, .handle_event = one_event, .process = fn,                                                  \
    }

MODULE(source_100, JIM_MODULE_SYNTH, "test.dc", "dc", dc, 100);
MODULE(source_7, JIM_MODULE_SYNTH, "test.dc7", "dc7", dc, 7);
MODULE(fx_times2, JIM_MODULE_EFFECT, "test.x2", "x2", times2, 0);
MODULE(fx_plus, JIM_MODULE_EFFECT, "test.plus", "plus", plus, 1000);
MODULE(not_an_effect, JIM_MODULE_SYNTH, "test.syn", "syn", dc, 0);

/* What the host sends for a parameter that starts at `start`: through the screen's 0..100 scale (os.c). */
static q31 sent(q15 start)
{
    const int v = (start * 100 + Q15_MAX / 2) / Q15_MAX;
    return (q31)(v * Q15_MAX / 100);
}
#define P sent(1000) /* the +1000 effect's amount, as sent */

static q31 left[256], right[256];
static uint64_t synth_state[4], drum_state[4];
static uint64_t fast[64]; /* 512 bytes: room for 16 of these little states */

/* One block; the last frame's left sample. */
static q31 block(void)
{
    jim_os_audio(left, right, 256);
    return left[255];
}

static void fresh(void)
{
    jim_os_memory(fast, sizeof fast, 0, 0);
    while (jim_os_chain_length(JIM_UNIT_SYNTH)) {
        jim_os_remove(JIM_UNIT_SYNTH, 1);
    }
    while (jim_os_chain_length(JIM_UNIT_MASTER)) {
        jim_os_remove(JIM_UNIT_MASTER, 1);
    }
    block();
    jim_os_memory(fast, sizeof fast, 0, 0); /* all of it free again */
}

static void test_order(void)
{
    fresh();
    jim_os_set_engine(&source_100, synth_state, sizeof synth_state);
    CHECK_EQ_I(block(), 0); /* a source's start values are the shell's to send (jim_os_start); none here */

    CHECK_EQ_I(jim_os_insert(JIM_UNIT_SYNTH, 1, &fx_plus), 0); /* +1000 (its start value) */
    CHECK_EQ_I(jim_os_insert(JIM_UNIT_SYNTH, 1, &fx_times2), 0); /* before it: x2 */
    CHECK_EQ_I(jim_os_chain_length(JIM_UNIT_SYNTH), 2);
    CHECK(jim_os_slot_module(JIM_UNIT_SYNTH, 1) == &fx_times2);
    CHECK(jim_os_slot_module(JIM_UNIT_SYNTH, 2) == &fx_plus);
    CHECK_EQ_I(block(), 0 * 2 + P); /* the source is at 0: x2 then +1000 (as sent) */
    CHECK_EQ_I(jim_os_move(JIM_UNIT_SYNTH, 1, +1), 0); /* E100: x2 after +1000 now */
    CHECK(jim_os_slot_module(JIM_UNIT_SYNTH, 1) == &fx_plus);
    CHECK_EQ_I(block(), (0 + P) * 2);
    CHECK_EQ_I(jim_os_move(JIM_UNIT_SYNTH, 2, +1), -1); /* nothing after the last */
    CHECK_EQ_I(jim_os_move(JIM_UNIT_SYNTH, 1, -1), -1); /* nothing before the first */
    CHECK_EQ_I(jim_os_move(JIM_UNIT_SYNTH, 2, -1), 0);  /* and back */
    CHECK_EQ_I(block(), 0 * 2 + P);
}

static void test_master_after_channels(void)
{
    fresh();
    static uint64_t s[4];
    jim_os_set_engine(&source_100, s, sizeof s);
    jim_os_set_module(JIM_SLOT_DRUM, &source_7, drum_state, sizeof drum_state, 0, 0);
    CHECK_EQ_I(jim_os_insert(JIM_UNIT_SYNTH, 1, &fx_plus), 0);   /* synth: 0 + 1000 */
    CHECK_EQ_I(jim_os_insert(JIM_UNIT_MASTER, 1, &fx_times2), 0); /* then the sum doubled */
    CHECK_EQ_I(block(), (P + 0) * 2); /* the drum's source also sits at 0 */
    CHECK_EQ_I(jim_os_insert(JIM_UNIT_DRUM, 1, &fx_plus), 0);    /* the drum's own chain: +1000 */
    CHECK_EQ_I(block(), (P + P) * 2);
    jim_os_remove(JIM_UNIT_DRUM, 1);
    block();
    jim_os_set_module(JIM_SLOT_DRUM, 0, drum_state, sizeof drum_state, 0, 0); /* refused: the drum stays */
}

static void test_remove_and_memory(void)
{
    fresh();
    static uint64_t s[4];
    jim_os_set_engine(&source_100, s, sizeof s);
    CHECK_EQ_I(jim_os_insert(JIM_UNIT_SYNTH, 1, &fx_plus), 0);
    CHECK_EQ_I(jim_os_insert(JIM_UNIT_SYNTH, 2, &fx_times2), 0);
    CHECK_EQ_I(block(), P * 2);
    CHECK_EQ_I(jim_os_remove(JIM_UNIT_SYNTH, 1), 0); /* the +1000 gone: x2 of 0 */
    CHECK_EQ_I(jim_os_chain_length(JIM_UNIT_SYNTH), 1);
    CHECK_EQ_I(block(), 0);
    CHECK_EQ_I(jim_os_remove(JIM_UNIT_SYNTH, 5), -1); /* no such place */
    /* Memory comes back: fill the fast arena, remove one, and one more fits once the audio path has let go. */
    unsigned added = 0;
    while (jim_os_chain_length(JIM_UNIT_SYNTH) < JIM_CHAIN_MAX && jim_os_insert(JIM_UNIT_SYNTH, 1, &fx_times2) == 0) {
        added++;
    }
    CHECK(added > 0);
    CHECK_EQ_I(jim_os_chain_length(JIM_UNIT_SYNTH), JIM_CHAIN_MAX);
    CHECK_EQ_I(jim_os_insert(JIM_UNIT_SYNTH, 1, &fx_times2), -1); /* the chain is full */
    CHECK_EQ_I(jim_os_remove(JIM_UNIT_SYNTH, 1), 0);
    block();
    CHECK_EQ_I(jim_os_insert(JIM_UNIT_SYNTH, 1, &fx_times2), 0);
}

static void test_refusals(void)
{
    fresh();
    CHECK_EQ_I(jim_os_insert(JIM_UNIT_SYNTH, 1, &not_an_effect), -1); /* only effects go in a chain */
    CHECK_EQ_I(jim_os_insert(JIM_UNIT_TAPE, 1, &fx_plus), -1);        /* the tape has no chain */
    CHECK_EQ_I(jim_os_insert(JIM_UNIT_SYNTH, 3, &fx_plus), -1);       /* past the end + 1 */
    jim_os_memory(0, 0, 0, 0);
    CHECK_EQ_I(jim_os_insert(JIM_UNIT_SYNTH, 1, &fx_plus), -1); /* no memory */
    CHECK_EQ_I(jim_os_catalogue_add(&fx_plus), 0);
}

static void test_cpu(void)
{
    fresh();
    static uint64_t s[4];
    jim_os_set_engine(&source_100, s, sizeof s);
    CHECK_EQ_I(jim_os_insert(JIM_UNIT_SYNTH, 1, &fx_plus), 0);
    cycles_step = 6400; /* each process of a 64-frame chunk "takes" 6400 cycles: 100 a frame, 10% of 1000 */
    for (int i = 0; i < 360; i++) { /* two seconds of audio: the second window is all at this cost */
        block();
    }
    CHECK_EQ_I(jim_os_cpu(JIM_UNIT_SYNTH, 0), 100);
    CHECK_EQ_I(jim_os_cpu(JIM_UNIT_SYNTH, 1), 100);
    CHECK(jim_os_cpu_total() >= 200);
    cycles_step = 0;
}

/* The guard (ADR 0008 stage 1): blocks over 90% of their real time, four in a row, and the newest effect is bypassed
 * (its sound passes through); while the audio is over 80%, nothing is added; a removal gives the bypassed another go. */
static void test_guard(void)
{
    fresh();
    static uint64_t s[4];
    jim_os_set_engine(&source_100, s, sizeof s);
    CHECK_EQ_I(jim_os_insert(JIM_UNIT_SYNTH, 1, &fx_plus), 0);   /* the older: +1000 */
    CHECK_EQ_I(jim_os_insert(JIM_UNIT_SYNTH, 2, &fx_times2), 0); /* the newest: x2 */
    CHECK_EQ_I(block(), P * 2);
    CHECK(jim_audio_guard() == 0); /* within budget: nothing */
    cycles_step = 100000; /* every block now far over its 256 000 cycles */
    for (int i = 0; i < 4; i++) {
        block();
    }
    CHECK(jim_audio_guard() == &fx_times2); /* the newest */
    CHECK_EQ_I(jim_os_bypassed(JIM_UNIT_SYNTH, 2), 1);
    CHECK_EQ_I(jim_os_bypassed(JIM_UNIT_SYNTH, 1), 0);
    cycles_step = 0;
    CHECK_EQ_I(block(), P); /* x2 passes the sound through */
    cycles_step = 100000;
    for (int i = 0; i < 4; i++) {
        block();
    }
    CHECK(jim_audio_guard() == &fx_plus); /* still over: the next newest */
    for (int i = 0; i < 173; i++) {
        block(); /* a window's worth: the meters say the audio is over its time */
    }
    CHECK(jim_os_cpu_total() > 800);
    CHECK_EQ_I(jim_os_insert(JIM_UNIT_SYNTH, 3, &fx_plus), -1); /* over budget: refused */
    cycles_step = 0;
    for (int i = 0; i < 360; i++) {
        block(); /* two windows at no cost */
    }
    CHECK_EQ_I(block(), 0); /* both bypassed: the source alone */
    CHECK_EQ_I(jim_os_remove(JIM_UNIT_SYNTH, 1), 0); /* a removal: the bypassed x2 gets another go */
    CHECK_EQ_I(jim_os_bypassed(JIM_UNIT_SYNTH, 1), 0);
    CHECK_EQ_I(block(), 0 * 2);
    CHECK_EQ_I(jim_os_insert(JIM_UNIT_SYNTH, 1, &fx_plus), 0); /* within budget again: added */
    CHECK_EQ_I(block(), P * 2);
}

/* ADR 0009: a channel's source changed at run time: the new one's values reach it, the old one is told to stop, its
 * memory comes back once the audio path has let go, and a refused change leaves the channel as it was. */
static int stops;
static void counting_event(void *state, const jim_event *e)
{
    stops += e->type == JIM_EVENT_STOP;
    one_event(state, e);
}
static const jim_module source_counting = {
    .abi_version = JIM_MODULE_ABI_VERSION, .kind = JIM_MODULE_SYNTH, .id = "test.count", .name = "count",
    .state_size = sizeof(one_state), .state_align = 4,
    .params = { { "a", 0 }, { "b", 0 }, { "c", 0 }, { "d", 0 } },
    .init = one_init, .handle_event = counting_event, .process = dc,
};

static void test_set_source(void)
{
    fresh();
    stops = 0;
    CHECK_EQ_I(jim_os_set_source(JIM_UNIT_SYNTH, &source_counting, 0, 0, 0, 0, 0), 0);
    block();
    CHECK(jim_os_slot_module(JIM_UNIT_SYNTH, 0) == &source_counting);
    const int16_t values[JIM_PARAM_COUNT] = { 5000, JIM_OS_NO_VALUE, -1, -1, -1, -1, -1, -1 };
    CHECK_EQ_I(jim_os_set_source(JIM_UNIT_SYNTH, &source_7, values, 0, 0, 0, 0), 0); /* the old is told to stop */
    CHECK_EQ_I(block(), 5000);
    CHECK_EQ_I(stops, 1);
    CHECK(jim_os_slot_module(JIM_UNIT_SYNTH, 0) == &source_7);
    for (int i = 0; i < 40; i++) { /* swapping back and forth never runs out: each old state comes back */
        CHECK_EQ_I(jim_os_set_source(JIM_UNIT_SYNTH, i & 1 ? &source_7 : &source_100, 0, 0, 0, 0, 0), 0);
        block();
        jim_os_tick(0);
    }
    CHECK_EQ_I(jim_os_set_source(JIM_UNIT_SYNTH, &fx_plus, 0, 0, 0, 0, 0), -1); /* an effect isn't a source */
    CHECK_EQ_I(jim_os_set_source(JIM_UNIT_TAPE, &source_7, 0, 0, 0, 0, 0), -1);   /* the tape's isn't changed */
    CHECK(jim_os_slot_module(JIM_UNIT_SYNTH, 0) == &source_7);
    uint32_t bytes = 1;
    CHECK(jim_os_slot_bulk(JIM_UNIT_SYNTH, 0, &bytes) == 0 && bytes == 0); /* it asked for no big memory */
    CHECK(jim_os_slot_sample(JIM_UNIT_SYNTH, 0)[0] == 0);
    const jim_module *const *list;
    CHECK_EQ_I(jim_os_instruments(JIM_UNIT_SYNTH, &list), 0);
    CHECK_EQ_I(jim_os_instrument_add(JIM_UNIT_SYNTH, &source_7), 0);
    CHECK_EQ_I(jim_os_instrument_add(JIM_UNIT_SYNTH, &fx_plus), -1);
    CHECK_EQ_I(jim_os_instruments(JIM_UNIT_SYNTH, &list), 1);
    CHECK(list[0] == &source_7);
}

int main(void)
{
    RUN(test_order);
    RUN(test_master_after_channels);
    RUN(test_remove_and_memory);
    RUN(test_refusals);
    RUN(test_cpu);
    RUN(test_guard);
    RUN(test_set_source);
    return test_summary();
}
