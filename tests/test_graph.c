/* The slot graph (ADR 0008, E99): channels summed, insert chains in order, the master's effects after, live inserts and
 * removals between blocks, memory given back, the chain's cap, and the CPU meters' arithmetic. Tiny modules whose
 * output says what ran, in which order. */
#include "jim/hal.h"
#include "jim/os.h"
#include "../core/os/src/audio.h" /* jim_audio_guard: the core's own, tested here */
#include "../core/os/src/arena.h"
#include "../core/os/src/memory.h" /* the roles' shares, tested here */
#include "../core/os/src/services.h"
#include "../core/os/src/state.h"
#include "jim/isolate.h"
#include "jim/modfile.h"
#include "support/test.h"

/* ---- the HAL, as little as the core needs ---- */

static uint32_t fake_cycles, cycles_step;

uint32_t jim_hal_cycles(void)
{
    fake_cycles += cycles_step; /* each read a step on: a process() between two reads "costs" one step */
    return fake_cycles;
}

uint32_t jim_hal_cycles_hz(void)
{
    return JIM_SAMPLE_RATE * 1000u; /* 1000 cycles a frame */
}

/* M7: the input gain asked of the platform (test_input_gain) */
static int32_t hal_gain = -1000, hal_gain_calls;
int jim_hal_input_gain(int32_t half_db)
{
    hal_gain = half_db;
    hal_gain_calls++;
    return half_db > 20 ? 20 : half_db; /* a platform that can't go past +10 dB */
}

/* M7: a settable accelerometer (test_motion) */
static int16_t fake_motion[3];
static int fake_motion_on;
int jim_hal_motion(int16_t mg[3])
{
    for (unsigned axis = 0; axis < 3; axis++) {
        mg[axis] = fake_motion[axis];
    }
    return fake_motion_on ? 0 : -1;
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
MODULE(drum_7, JIM_MODULE_DRUM, "test.drum7", "drum7", dc, 7); /* the drum channel takes a drum (E279) */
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
    jim_os_set_engine(&source_100, synth_state, sizeof synth_state); /* a source in the platform's memory, so no */
    block();                                                         /* state from the old arenas is freed later */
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
    jim_os_set_module(JIM_SLOT_DRUM, &source_7, drum_state, sizeof drum_state, 0, 0); /* a synth: refused */
    CHECK(jim_os_slot_module(JIM_UNIT_DRUM, 0) != &source_7);
    jim_os_set_module(JIM_SLOT_DRUM, &drum_7, drum_state, sizeof drum_state, 0, 0);
    CHECK(jim_os_slot_module(JIM_UNIT_DRUM, 0) == &drum_7);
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

/* ---- one order for modules (the owner, 2026-12-12; ADR 0018): a kind's list is by the name it shows ---- */

MODULE(named_plain, JIM_MODULE_DRUM, "test.order.b", "tone", dc, 1);
MODULE(named_plain_too, JIM_MODULE_DRUM, "test.order.a", "tone", dc, 1); /* the same name: the ids decide */
MODULE(named_cased, JIM_MODULE_DRUM, "test.order.c", "Tone 1b", dc, 1);  /* a letter's case decides nothing */
MODULE(named_2, JIM_MODULE_DRUM, "test.order.d", "tone 2", dc, 1);
MODULE(named_02, JIM_MODULE_DRUM, "test.order.e", "tone 02", dc, 1); /* the same number: the ids decide */
MODULE(named_10, JIM_MODULE_DRUM, "test.order.f", "tone 10", dc, 1); /* a number as a number: after "tone 2" */
MODULE(named_other, JIM_MODULE_DRUM, "test.order.g", "tone b", dc, 1); /* a digit before a letter */
MODULE(named_first, JIM_MODULE_DRUM, "test.order.h", "ant", dc, 1);

static void test_list_order(void)
{
    static const jim_module *const want[] = { &named_first, &named_plain_too, &named_plain, &named_cased,
                                              &named_2,     &named_02,        &named_10,    &named_other };
    static const jim_module *const one_way[] = { &named_10,    &named_plain, &named_other, &named_2,
                                                 &named_first, &named_cased, &named_02,    &named_plain_too };
    const unsigned n = sizeof want / sizeof want[0];
    const jim_module *const *list;
    for (int pass = 0; pass < 2; pass++) { /* installed in one order, then in the opposite one: the same list */
        fresh(); /* forgets the instruments */
        CHECK_EQ_I(jim_os_instruments(JIM_UNIT_DRUM, &list), 0);
        for (unsigned i = 0; i < n; i++) {
            CHECK_EQ_I(jim_os_instrument_add(JIM_UNIT_DRUM, one_way[pass ? n - 1u - i : i]), 0);
        }
        CHECK_EQ_I(jim_os_instruments(JIM_UNIT_DRUM, &list), (int)n);
        for (unsigned i = 0; i < n; i++) {
            CHECK(list[i] == want[i]);
        }
    }
    /* another kind's modules are another list: a synth added changes nothing here, and is its own list's first */
    CHECK_EQ_I(jim_os_instrument_add(JIM_UNIT_SYNTH, &source_7), 0);
    CHECK_EQ_I(jim_os_instruments(JIM_UNIT_DRUM, &list), (int)n);
    CHECK(list[0] == &named_first && list[n - 1u] == &named_other);
    CHECK_EQ_I(jim_os_instruments(JIM_UNIT_SYNTH, &list), 1);
    CHECK(list[0] == &source_7);
    fresh();
}

/* ---- ADR 0009 (M5): the note place, input to a source, tails, the mixer, the recorder, the clock ---- */

/* A source whose level is the last note's number x 1000 (a note-off: 1). */
static void level_event(void *state, const jim_event *e)
{
    if (e->type == JIM_EVENT_NOTE_ON) {
        ((one_state *)state)->value = e->note * 1000;
    } else if (e->type == JIM_EVENT_NOTE_OFF) {
        ((one_state *)state)->value = 1;
    }
}
static const jim_module source_level = {
    .abi_version = JIM_MODULE_ABI_VERSION, .kind = JIM_MODULE_SYNTH, .id = "test.level", .name = "level",
    .state_size = sizeof(one_state), .state_align = 4,
    .params = { { "a", 0 }, { "b", 0 }, { "c", 0 }, { "d", 0 } },
    .init = one_init, .handle_event = level_event, .process = dc,
};

/* A note effect: note 7 at frame 10 of every chunk; asked to flush (0 frames), note 7 off. Its `value`: notes heard. */
static uint32_t seq_notes(void *state, uint32_t frames, jim_event *out, uint32_t max)
{
    (void)state;
    (void)max;
    const jim_event on = { 10, JIM_EVENT_NOTE_ON, 7, 100, 0, 0 }, off = { 0, JIM_EVENT_NOTE_OFF, 7, 0, 0, 0 };
    out[0] = frames ? on : off;
    return 1;
}
static void seq_event(void *state, const jim_event *e)
{
    ((one_state *)state)->value += e->type == JIM_EVENT_NOTE_ON;
}
static const jim_module note_seq = {
    .abi_version = JIM_MODULE_ABI_VERSION, .kind = JIM_MODULE_NOTE, .id = "test.seq", .name = "seq",
    .state_size = sizeof(one_state), .state_align = 4,
    .init = one_init, .handle_event = seq_event, .notes = seq_notes, /* E324: no process(), no control named */
};

static void test_note_place(void)
{
    fresh();
    CHECK_EQ_I(jim_os_set_source(JIM_UNIT_SYNTH, &source_level, 0, 0, 0, 0, 0), 0);
    CHECK_EQ_I(jim_os_put(JIM_UNIT_SYNTH, JIM_NOTE_PLACE, &note_seq), 0);
    CHECK_EQ_I(jim_os_note_is_on(JIM_UNIT_SYNTH), 1);
    jim_os_audio(left, right, 64);
    CHECK_EQ_I(left[9], 0);    /* the source's process split at the note's frame */
    CHECK_EQ_I(left[10], 7000);
    CHECK_EQ_I(jim_os_note_on(JIM_UNIT_SYNTH, 0), 0); /* off: its last notes, at frame 0 */
    CHECK_EQ_I(jim_os_note_is_on(JIM_UNIT_SYNTH), 0);
    CHECK_EQ_I(block(), 1);
    CHECK_EQ_I(left[0], 1);
    CHECK_EQ_I(block(), 1); /* and nothing more */
    CHECK_EQ_I(jim_os_put(JIM_UNIT_SYNTH, 3, &note_seq), -1); /* a chain's place isn't put */
    CHECK_EQ_I(jim_os_put(JIM_UNIT_MASTER, JIM_NOTE_PLACE, &note_seq), -1);
    CHECK_EQ_I(jim_os_put(JIM_UNIT_SYNTH, JIM_NOTE_PLACE, &fx_plus), -1); /* not a note effect */
    CHECK_EQ_I(jim_os_put(JIM_UNIT_SYNTH, JIM_NOTE_PLACE, 0), 0); /* emptied */
    CHECK_EQ_I(jim_os_note_on(JIM_UNIT_SYNTH, 1), -1);
    CHECK_EQ_I(jim_os_put(JIM_UNIT_SYNTH, 0, 0), -1); /* a channel keeps its source */
}

/* E300, E332: the master's place (the master's place 0) takes a JIM_MODULE_MASTER and no other kind. Nothing fills
 * it. With a process() it is given the mixer's sound BEFORE the master's effects (decision 4 of 2026-12-10); without
 * one it is a page only, and the sound is what it was. The guard bypasses it as an effect (decision 5). */
static const jim_module second_plus = {
    .abi_version = JIM_MODULE_ABI_VERSION, .kind = JIM_MODULE_MASTER, .id = "test.second", .name = "second",
    .state_size = sizeof(one_state), .state_align = 4,
    .params = { { "a", 1000 } },
    .init = one_init, .handle_event = one_event, .process = plus,
};
static const jim_module second_page = { /* no process(): a page, by the kit's blocks from its one named parameter */
    .abi_version = JIM_MODULE_ABI_VERSION, .kind = JIM_MODULE_MASTER, .id = "test.page", .name = "page",
    .state_size = sizeof(one_state), .state_align = 4,
    .params = { { "a", 1000 } },
    .init = one_init, .handle_event = one_event,
};
static const jim_module second_blank = { /* neither a draw() nor a named parameter: no page to show */
    .abi_version = JIM_MODULE_ABI_VERSION, .kind = JIM_MODULE_MASTER, .id = "test.blank", .name = "blank",
    .state_size = sizeof(one_state), .state_align = 4,
    .init = one_init, .handle_event = one_event, .process = plus,
};

static void test_master_place(void)
{
    fresh();
    CHECK(jim_os_slot_module(JIM_UNIT_MASTER, 0) == 0); /* empty unless one is chosen */
    CHECK_EQ_I(jim_os_put(JIM_UNIT_MASTER, 0, &fx_plus), -1); /* an effect goes in the rack, not here */
    CHECK_EQ_I(jim_os_put(JIM_UNIT_MASTER, 0, &source_7), -1);
    CHECK_EQ_I(jim_os_put(JIM_UNIT_MASTER, 0, &second_blank), -1);
    CHECK_EQ_I(jim_os_insert(JIM_UNIT_MASTER, 1, &second_plus), -1); /* nor is a master module an effect */
    CHECK_EQ_I(jim_os_put(JIM_UNIT_SYNTH, JIM_STYLE_PLACE, &second_plus), -1);
    CHECK_EQ_I(block(), 0);
    /* with a process(): heard on the master, and not one of its effects (T3's rack) */
    CHECK_EQ_I(jim_os_put(JIM_UNIT_MASTER, 0, &second_plus), 0);
    CHECK(jim_os_slot_module(JIM_UNIT_MASTER, 0) == &second_plus);
    CHECK_EQ_I(jim_os_chain_length(JIM_UNIT_MASTER), 0);
    CHECK_EQ_I(block(), P);
    /* before the rack: its + P first, then the effect's x 2 (after it, this would be P) */
    CHECK_EQ_I(jim_os_insert(JIM_UNIT_MASTER, 1, &fx_times2), 0);
    CHECK_EQ_I(block(), P * 2);
    CHECK_EQ_I(jim_os_insert(JIM_UNIT_MASTER, 1, &fx_plus), 0); /* + P; then the rack: + P, x 2 */
    CHECK_EQ_I(block(), P * 4);
    /* E332: over budget, the guard bypasses the newest of the effects and the master: the master, put after them */
    CHECK_EQ_I(jim_os_put(JIM_UNIT_MASTER, 0, 0), 0);
    CHECK_EQ_I(jim_os_put(JIM_UNIT_MASTER, 0, &second_plus), 0);
    CHECK(jim_audio_guard() == 0); /* within budget: nothing */
    cycles_step = 100000;
    for (int i = 0; i < 4; i++) {
        block();
    }
    CHECK(jim_audio_guard() == &second_plus);
    CHECK_EQ_I(jim_os_bypassed(JIM_UNIT_MASTER, 0), 1);
    CHECK_EQ_I(jim_os_bypassed(JIM_UNIT_MASTER, 1), 0);
    cycles_step = 0;
    CHECK_EQ_I(block(), P * 2); /* the master passes the sound: the rack's + P, x 2 alone */
    CHECK_EQ_I(jim_os_remove(JIM_UNIT_MASTER, 2), 0); /* a removal: the bypassed get another go */
    CHECK_EQ_I(jim_os_bypassed(JIM_UNIT_MASTER, 0), 0);
    CHECK_EQ_I(block(), P * 2); /* + P, + P */
    CHECK_EQ_I(jim_os_insert(JIM_UNIT_MASTER, 2, &fx_times2), 0);
    /* a page-only master is no place for the guard: nothing of it runs */
    CHECK_EQ_I(jim_os_put(JIM_UNIT_MASTER, 0, &second_page), 0);
    CHECK_EQ_I(jim_os_bypassed(JIM_UNIT_MASTER, 0), 0);
    /* without a process(): a page only; the master's sound is its effects' */
    CHECK(jim_os_slot_module(JIM_UNIT_MASTER, 0) == &second_page);
    CHECK_EQ_I(block(), P * 2);
    CHECK_EQ_I(jim_os_put(JIM_UNIT_MASTER, 0, 0), 0); /* emptied: "none" */
    CHECK(jim_os_slot_module(JIM_UNIT_MASTER, 0) == 0);
    CHECK_EQ_I(block(), P * 2);
    jim_os_remove(JIM_UNIT_MASTER, 1);
    jim_os_remove(JIM_UNIT_MASTER, 1);
    CHECK_EQ_I(block(), 0);
}

/* A source hearing the input (its manifest declares the capability "input", E281): its input, or -1 with none. */
static void echo(void *state, const q31 *il, const q31 *ir, q31 *ol, q31 *or_, uint32_t n)
{
    (void)state;
    for (uint32_t i = 0; i < n; i++) {
        ol[i] = il ? il[i] : -1;
        or_[i] = ir ? ir[i] : -1;
    }
}
static const jim_module source_hearing = {
    .abi_version = JIM_MODULE_ABI_VERSION, .kind = JIM_MODULE_SYNTH, .id = "test.hear", .name = "hear",
    .state_size = sizeof(one_state), .state_align = 4,
    .params = { { "a", 0 }, { "b", 0 }, { "c", 0 }, { "d", 0 } },
    .init = one_init, .handle_event = one_event, .process = echo,
};
static const jim_module source_deaf = {
    .abi_version = JIM_MODULE_ABI_VERSION, .kind = JIM_MODULE_SYNTH, .id = "test.deaf", .name = "deaf",
    .state_size = sizeof(one_state), .state_align = 4,
    .params = { { "a", 0 }, { "b", 0 }, { "c", 0 }, { "d", 0 } },
    .init = one_init, .handle_event = one_event, .process = echo,
};
static const jim_module fx_tail = {
    .abi_version = JIM_MODULE_ABI_VERSION, .kind = JIM_MODULE_EFFECT, .id = "test.tail", .name = "tail",
    .state_size = sizeof(one_state), .state_align = 4,
    .params = { { "a", 1000 }, { "b", 0 }, { "c", 0 }, { "d", 0 } },
    .init = one_init, .handle_event = one_event, .process = plus,
};

static void test_input_and_tails(void)
{
    fresh();
    static q31 in[256];
    for (int i = 0; i < 256; i++) {
        in[i] = 500;
    }
    CHECK_EQ_I(jim_os_module_declare(&source_hearing, JIM_MODFILE_CAP_INPUT), 0); /* as its module.json would */
    CHECK_EQ_I(jim_os_set_source(JIM_UNIT_SYNTH, &source_hearing, 0, 0, 0, 0, 0), 0);
    jim_os_audio_in(in, in, 256);
    CHECK_EQ_I(block(), 500); /* the input, not monitored: the sampler hears it, nobody else */
    jim_os_audio_in(0, 0, 0);
    CHECK_EQ_I(block(), -1); /* no input: null */
    CHECK_EQ_I(jim_os_set_source(JIM_UNIT_SYNTH, &source_deaf, 0, 0, 0, 0, 0), 0);
    jim_os_audio_in(in, in, 256);
    CHECK_EQ_I(block(), -1); /* without the capability: null */
    /* E282: a channel's effects always run: the input channel, not monitored, runs its inserts on silence (a tail
     * rings on; no module says whether it has one) */
    CHECK_EQ_I(jim_os_set_source(JIM_UNIT_SYNTH, &source_7, 0, 0, 0, 0, 0), 0);
    CHECK_EQ_I(block(), 0); /* no inserts: nothing runs */
    CHECK_EQ_I(jim_os_insert(JIM_UNIT_INPUT, 1, &fx_plus), 0);
    CHECK_EQ_I(block(), P);
    CHECK_EQ_I(jim_os_insert(JIM_UNIT_INPUT, 2, &fx_tail), 0);
    CHECK_EQ_I(block(), P + P);
    jim_os_remove(JIM_UNIT_INPUT, 2);
    jim_os_remove(JIM_UNIT_INPUT, 1);
    jim_os_audio_in(0, 0, 0);
    block();
}

/* A multitrack of two tracks (100 and 200; its process: in + 300), a mixer (in + t0 + 2 t1), a recorder (+ its value)
 * and a clock (a click of 3; its clock_out at 60 BPM). */
static const jim_tracks_status *seen_tracks; /* E285: the tracks service's state, as the two were given it */
static void one_init(void *state, const jim_module_config *config);
static void tracks_init(void *state, const jim_module_config *config)
{
    one_init(state, config);
    seen_tracks = config->tracks ? config->tracks->state : 0;
}
static void tape_process(void *state, const q31 *il, const q31 *ir, q31 *ol, q31 *or_, uint32_t n)
{
    (void)state;
    const uint32_t count = seen_tracks ? seen_tracks->lent : 0u;
    for (uint32_t i = 0; i < n; i++) {
        if (count) { /* a mixer mixes them: each track on its own, the live sound let through */
            seen_tracks->track[0][i] = 100;
            if (count > 1) {
                seen_tracks->track[1][i] = 200;
            }
            ol[i] = il[i];
            or_[i] = ir[i];
        } else {
            ol[i] = il[i] + 300;
            or_[i] = ir[i] + 300;
        }
    }
}
static void mix_tracks(void *state, const q31 *il, const q31 *ir, q31 *ol, q31 *or_, uint32_t n)
{
    (void)state;
    const uint32_t count = seen_tracks ? seen_tracks->lent : 0u;
    q31 *const *t = seen_tracks->track;
    for (uint32_t i = 0; i < n; i++) {
        ol[i] = il[i] + (count ? t[0][i] : 0) + (count > 1 ? 2 * t[1][i] : 0);
        or_[i] = ir[i];
    }
}
static const jim_clock *seen_clock;
static const jim_transport_service *seen_transport;
static const jim_transport_service *seen_gain_transport; /* another module's (test_input_gain's) */
static void clock_init(void *state, const jim_module_config *config)
{
    one_init(state, config);
    seen_transport = config->transport;
    seen_clock = config->transport ? &config->transport->state->clock : 0;
    (void)jim_transport_tempo(config->transport, 6000); /* E257: the tempo asked for, from the main loop */
}
static void click(void *state, const q31 *il, const q31 *ir, q31 *ol, q31 *or_, uint32_t n)
{
    (void)state, (void)il, (void)ir;
    for (uint32_t i = 0; i < n; i++) {
        ol[i] = or_[i] = 3;
    }
}
#define M5(var, kind_, fn, ...)                                                                                       \
    static const jim_module var = { .abi_version = JIM_MODULE_ABI_VERSION, .kind = kind_, .id = "test." #var,        \
                                    .name = #var, .state_size = sizeof(one_state), .state_align = 4,                 \
                                    .params = { { "a", 0 }, { "b", 0 }, { "c", 0 }, { "d", 0 } },                    \
                                    .init = one_init, .handle_event = one_event, .process = fn, __VA_ARGS__ }
#define M5T(var, kind_, fn, ...)                                                                                      \
    static const jim_module var = { .abi_version = JIM_MODULE_ABI_VERSION, .kind = kind_, .id = "test." #var,        \
                                    .name = #var, .state_size = sizeof(one_state), .state_align = 4,                 \
                                    .params = { { "a", 0 }, { "b", 0 }, { "c", 0 }, { "d", 0 } },                    \
                                    .init = tracks_init, .handle_event = one_event, .process = fn, __VA_ARGS__ }
M5T(tape2, JIM_MODULE_MULTITRACK, tape_process, .tracks = 2);
/* Issue #124: the same tape, sending its two tracks over USB while chosen (with a mixer: each track its own) */
static const jim_usb_out_status *seen_usb;
static void tape_send_init(void *state, const jim_module_config *config)
{
    tracks_init(state, config);
    seen_usb = config->usb_out ? config->usb_out->state : 0;
}
static void tape_send_process(void *state, const q31 *il, const q31 *ir, q31 *ol, q31 *or_, uint32_t n)
{
    tape_process(state, il, ir, ol, or_, n);
    if (seen_tracks && seen_tracks->lent >= 2u) {
        (void)jim_usb_out_add(seen_usb, 0, seen_tracks->track[0], seen_tracks->track[1], n);
    }
}
static const jim_module tape_send = { .abi_version = JIM_MODULE_ABI_VERSION, .kind = JIM_MODULE_MULTITRACK,
                                      .id = "test.tape.send", .name = "tape send", .state_size = sizeof(one_state),
                                      .state_align = 4, .params = { { "a", 0 } }, .tracks = 2,
                                      .init = tape_send_init, .handle_event = one_event, .process = tape_send_process };
M5T(mixer, JIM_MODULE_MIXER, mix_tracks);
/* What the recorder hears, the frames it records (E333: the click never among them): the largest sample a block. */
static q31 recorded_peak;
static void recording(void *state, const q31 *il, const q31 *ir, q31 *ol, q31 *or_, uint32_t n)
{
    recorded_peak = 0;
    for (uint32_t i = 0; i < n; i++) {
        recorded_peak = il[i] > recorded_peak ? il[i] : recorded_peak;
        recorded_peak = ir[i] > recorded_peak ? ir[i] : recorded_peak;
    }
    plus(state, il, ir, ol, or_, n); /* and its playback added */
}
M5(recorder, JIM_MODULE_RECORDER, recording);
M5(album_rec, JIM_MODULE_RECORDER, plus, .bulk_size = 16u << 20); /* asks more than the album's share */
static const jim_module metronome = { .abi_version = JIM_MODULE_ABI_VERSION, .kind = JIM_MODULE_CLOCK,
                                      .id = "test.metronome", .name = "metronome", .state_size = sizeof(one_state),
                                      .state_align = 4, .params = { { "a", 0 }, { "b", 0 }, { "c", 0 }, { "d", 0 } },
                                      .init = clock_init, .handle_event = one_event, .process = click };

static void test_mixer_recorder_clock(void)
{
    static uint64_t big[2048]; /* 16 KB: the roles' fast shares (8.6 KB, memory.c) and the tracks' buffers */
    jim_os_memory(big, sizeof big, 0, 0);
    static uint64_t tape_state[4];
    jim_os_set_engine(&source_7, synth_state, sizeof synth_state);
    jim_os_set_module(JIM_SLOT_TAPE, &tape2, tape_state, sizeof tape_state, 0, 0);
    CHECK_EQ_I(block(), 300); /* no mixer: the tape's own sum */
    CHECK_EQ_I(jim_os_put(JIM_UNIT_MIXER, 0, &mixer), 0);
    CHECK_EQ_I(block(), 100 + 2 * 200); /* the mixer gets the two tracks */
    CHECK_EQ_I(jim_os_put(JIM_UNIT_MIXER, 0, &fx_plus), -1); /* not a mixer */
    CHECK_EQ_I(jim_os_put(JIM_UNIT_RECORDER, 0, &recorder), 0);
    const int16_t v[JIM_PARAM_COUNT] = { 50, -1, -1, -1, -1, -1, -1, -1 };
    jim_os_set_values(JIM_UNIT_RECORDER, 0, v);
    CHECK_EQ_I(block(), 500 + 50); /* after the master: its playback added */
    CHECK_EQ_I(recorded_peak, 500);
    CHECK_EQ_I(jim_os_put(JIM_UNIT_CLOCK, 0, &metronome), 0);
    CHECK(seen_clock != 0);
    CHECK_EQ_I(block(), 500 + 50 + 3); /* the click: every output */
    CHECK_EQ_I(recorded_peak, 500);    /* E333: after the recorder, so a recording made with the click on has none */
    jim_audio_collect(); /* the main loop: the tempo the state was asked for, followed */
    block();
    const uint32_t fpt = seen_clock->frames_per_tick_q16;
    CHECK_EQ_I(seen_clock->bpm_x100, 6000); /* the tempo it asked for, followed */
    CHECK_EQ_I(fpt, (uint32_t)((44100ull * 60u << 16) / (60u * 96u)));
    const uint32_t tick = seen_clock->tick;
    block();
    CHECK(seen_clock->tick - tick <= 1u); /* 256 frames at 60 BPM: 0.56 of a tick */
    for (int i = 0; i < 172; i++) {
        block(); /* a second more: one beat */
    }
    CHECK(seen_clock->tick - tick >= 96u && seen_clock->tick - tick <= 97u);
    /* E257: the transport service through the real core. Who asked is in the state: the module's `who`, another
     * module's another, the core's own (a key) 0. */
    const jim_transport_service *t = seen_transport;
    const jim_transport_status *now = t->state;
    CHECK(t->who != 0);
    CHECK_EQ_I(now->changed_by, t->who); /* the tempo it asked at init */
    CHECK_EQ_I(now->tempo_x100, 6000);
    CHECK(seen_gain_transport == 0 || seen_gain_transport->who != t->who);
    CHECK_EQ_I(jim_transport_meter(t, 3), 0);
    CHECK_EQ_I(jim_transport_meter(t, 17), -1); /* refused where it is asked */
    CHECK_EQ_I(jim_transport_meter(t, 0), -1);
    CHECK_EQ_I(jim_transport_rate(t, 0), -1);
    CHECK_EQ_I(jim_transport_rate(t, 98304), 0);
    CHECK_EQ_I(jim_transport_start(t), 0);
    CHECK_EQ_I(jim_transport_arm(t, 5), 0);
    CHECK_EQ_I(jim_transport_record(t, 1), 0);
    CHECK_EQ_I(jim_transport_groove(t, JIM_GROOVE_TYPES, 0), -1);
    CHECK_EQ_I(jim_transport_groove(t, JIM_GROOVE_SWING16, 101), -1);
    CHECK_EQ_I(jim_transport_groove(t, JIM_GROOVE_SWING16, 40), 0);
    CHECK_EQ_I(now->clock.beats_per_bar, 4); /* not yet: before the next chunk */
    block();
    CHECK_EQ_I(now->clock.beats_per_bar, 3);
    CHECK_EQ_I(now->rate_q16, 98304);
    CHECK_EQ_I(now->clock.running, 1);
    CHECK_EQ_I(now->armed, 1);
    CHECK_EQ_I(now->recording, 1);
    CHECK_EQ_I(now->groove.amount, 40);
    CHECK_EQ_I(now->changed_by, t->who);
    jim_transport_status copy; /* the main loop's read: a consistent copy */
    jim_transport_read(t, &copy);
    CHECK_EQ_I(copy.rate_q16, 98304);
    CHECK_EQ_I(copy.serial & 1u, 0);
    jim_audio_collect(); /* the rate followed by the clock (the main loop) */
    block();
    CHECK_EQ_I(now->clock.bpm_x100, 9000); /* heard: the tempo times the rate */
    CHECK_EQ_I(jim_transport_locate(t, 0x80000000u), -1);
    CHECK_EQ_I(jim_transport_locate(t, 0), 0);
    block();
    CHECK(now->clock.tick <= 1u); /* the song's start */
    CHECK_EQ_I(jim_transport_stop(t), 0);
    block();
    CHECK_EQ_I(now->clock.running, 0);
    CHECK_EQ_I(now->recording, 0); /* nothing records stopped */
    CHECK_EQ_I(jim_transport_arm(t, 0), 0);
    CHECK_EQ_I(jim_transport_meter(t, 4), 0);
    CHECK_EQ_I(jim_transport_groove(t, JIM_GROOVE_SWING16, 0), 0);
    for (int i = 0; i < 20; i++) { /* a chunk's queue is 16 a context: the 17th is refused */
        CHECK_EQ_I(jim_transport_arm(t, 0), i < 13 ? 0 : -1);
    }
    block();
    CHECK_EQ_I(now->changed_by, t->who);
    jim_audio_request(JIM_ACTION_SET_TEMPO, 12000); /* back, for the tests after; the core's own: nobody's */
    block();
    CHECK_EQ_I(now->changed_by, 0);
    CHECK_EQ_I(now->rate_q16, 65536); /* the OP-1's rule: a tempo set is a new grid */
    jim_audio_collect();
    CHECK_EQ_I(jim_os_put(JIM_UNIT_CLOCK, 0, 0), 0); /* emptied: no click */
    CHECK_EQ_I(jim_os_put(JIM_UNIT_RECORDER, 0, 0), 0);
    CHECK_EQ_I(jim_os_put(JIM_UNIT_MIXER, 0, 0), 0);
    CHECK_EQ_I(block(), 300);
}

/* E356: the levels service, through the real core: the live sound's peak (the channels summed, before the tape) and each
 * track's as the tape gives them to a mixer, once a chunk, read by a modulator (one a chunk late: it runs first). */
static const jim_levels_status *seen_levels;
static void levels_init(void *state, const jim_module_config *config)
{
    one_init(state, config);
    seen_levels = config->levels ? config->levels->state : 0;
}
static void loud(void *state, const q31 *il, const q31 *ir, q31 *ol, q31 *or_, uint32_t n)
{
    (void)state, (void)il, (void)ir;
    for (uint32_t i = 0; i < n; i++) {
        ol[i] = i == 5u ? 0x40000000 : 0;   /* 16384 */
        or_[i] = i == 9u ? -0x60000000 : 0; /* its complement 0x5FFFFFFF: 24575 */
    }
}
static void loud_tape(void *state, const q31 *il, const q31 *ir, q31 *ol, q31 *or_, uint32_t n)
{
    (void)state;
    const uint32_t count = seen_tracks ? seen_tracks->lent : 0u;
    for (uint32_t i = 0; i < n; i++) {
        if (count) {
            seen_tracks->track[0][i] = i == 3u ? 0x20000000 : 0; /* 8192 */
            seen_tracks->track[1][i] = i == 1u ? INT32_MIN : 1;  /* full scale: 32767 */
        }
        ol[i] = il[i];
        or_[i] = ir[i];
    }
}
MODULE(loud_synth, JIM_MODULE_SYNTH, "test.loud", "loud", loud, 0);
M5T(tape_loud, JIM_MODULE_MULTITRACK, loud_tape, .tracks = 2);
static q15 no_offset(void *state, uint32_t frames)
{
    (void)state, (void)frames;
    return 0;
}
static const jim_module level_mod = {
    .abi_version = JIM_MODULE_ABI_VERSION, .kind = JIM_MODULE_MODULATOR, .id = "test.level", .name = "level",
    .state_size = sizeof(one_state), .state_align = 4, .params = { { "a", 0 }, { "b", 0 } },
    .init = levels_init, .handle_event = one_event, .modulate = no_offset,
};
static void test_levels(void)
{
    static uint64_t big[2048];
    jim_os_memory(big, sizeof big, 0, 0);
    static uint64_t tape_state[4];
    CHECK_EQ_I(jim_os_set_source(JIM_UNIT_SYNTH, &loud_synth, 0, 0, 0, 0, 0), 0);
    seen_levels = 0;
    CHECK_EQ_I(jim_os_put(JIM_UNIT_SYNTH, JIM_MOD_PLACE, &level_mod), 0);
    block();
    CHECK(seen_levels != 0);
    if (!seen_levels) {
        return;
    }
    const uint32_t chunks = seen_levels->chunks;
    block(); /* 256 frames: four chunks */
    CHECK_EQ_I(seen_levels->chunks - chunks, 4);
    CHECK_EQ_I(seen_levels->live, 24575); /* the larger channel's */
    CHECK_EQ_I(seen_levels->tracks, 0);   /* no tape */
    jim_os_set_module(JIM_SLOT_TAPE, &tape_loud, tape_state, sizeof tape_state, 0, 0);
    block();
    CHECK_EQ_I(seen_levels->tracks, 0); /* no mixer: the tape sums its tracks itself, unmeasured */
    CHECK_EQ_I(seen_levels->track[0], 0);
    CHECK_EQ_I(jim_os_put(JIM_UNIT_MIXER, 0, &mixer), 0);
    block();
    CHECK_EQ_I(seen_levels->tracks, 2);
    CHECK_EQ_I(seen_levels->track[0], 8192);
    CHECK_EQ_I(seen_levels->track[1], 32767);
    CHECK_EQ_I(seen_levels->track[2], 0);
    CHECK_EQ_I(seen_levels->live, 24575); /* before the tape: the mixer's sum isn't the live sound */
    CHECK_EQ_I(jim_os_put(JIM_UNIT_MIXER, 0, 0), 0);
    block();
    CHECK_EQ_I(seen_levels->tracks, 0);
    CHECK_EQ_I(seen_levels->track[1], 0); /* what isn't measured reads 0 */
    jim_os_set_module(JIM_SLOT_TAPE, 0, 0, 0, 0, 0);
    CHECK_EQ_I(jim_os_set_source(JIM_UNIT_SYNTH, &source_7, 0, 0, 0, 0, 0), 0);
    block();
    CHECK_EQ_I(seen_levels->live, 0); /* 7 of 2^31: below a 16-bit step */
    CHECK_EQ_I(jim_os_put(JIM_UNIT_SYNTH, JIM_MOD_PLACE, 0), 0);
    block();
}

/* ADR 0009: a modulator's offset onto its target's base, once a chunk; the target follows its place; notes retrigger. */
static int retriggers;
static q15 offset_of(void *state, uint32_t frames)
{
    (void)frames;
    return (q15)((one_state *)state)->value;
}
static void mod_event(void *state, const jim_event *e)
{
    retriggers += e->type == JIM_EVENT_NOTE_ON;
    one_event(state, e);
}
static const jim_module modulator = {
    .abi_version = JIM_MODULE_ABI_VERSION, .kind = JIM_MODULE_MODULATOR, .id = "test.mod", .name = "mod",
    .state_size = sizeof(one_state), .state_align = 4, .params = { { "a", 0 } }, /* E324: one control, no process() */
    .init = one_init, .handle_event = mod_event, .modulate = offset_of,
};

static void test_modulation(void)
{
    fresh();
    CHECK_EQ_I(jim_os_set_source(JIM_UNIT_SYNTH, &source_7, 0, 0, 0, 0, 0), 0);
    CHECK_EQ_I(jim_os_insert(JIM_UNIT_SYNTH, 1, &fx_plus), 0);
    CHECK_EQ_I(jim_os_put(JIM_UNIT_SYNTH, JIM_MOD_PLACE, &modulator), 0); /* params 1 to 3 unnamed: unused */
    const int16_t v[JIM_PARAM_COUNT] = { 2000, -1, -1, -1, -1, -1, -1, -1 };
    jim_os_set_values(JIM_UNIT_SYNTH, JIM_MOD_PLACE, v); /* its offset: +2000 */
    CHECK_EQ_I(jim_os_route(JIM_UNIT_SYNTH, 0, JIM_UNIT_SYNTH, 1, 0), 0); /* onto the +1000's amount */
    block();
    CHECK_EQ_I(block(), P + 2000 + 300); /* + the tape's 300 (test_mixer_recorder_clock) */
    CHECK_EQ_I(jim_os_insert(JIM_UNIT_SYNTH, 1, &fx_times2), 0); /* the target moves to place 2: followed */
    block();
    CHECK_EQ_I(block(), P + 2000 + 300); /* + the tape's 300 (test_mixer_recorder_clock) */
    retriggers = 0;
    const jim_event on = { 0, JIM_EVENT_NOTE_ON, 60, 100, 0, 0 };
    jim_audio_send(JIM_SLOT_SYNTH, &on);
    block();
    CHECK_EQ_I(retriggers, 1); /* a channel's notes reach its modulators */
    /* The player's off (white's click): a modulator off isn't run and its target goes back to its base; an effect
     * off passes its sound through; both on again as they were */
    CHECK_EQ_I(jim_os_set_off(JIM_UNIT_SYNTH, JIM_MOD_PLACE, 1), 0);
    CHECK_EQ_I(jim_os_is_off(JIM_UNIT_SYNTH, JIM_MOD_PLACE), 1);
    block();
    CHECK_EQ_I(block(), P + 300);
    CHECK_EQ_I(jim_os_set_off(JIM_UNIT_SYNTH, JIM_MOD_PLACE, 0), 0);
    block();
    CHECK_EQ_I(block(), P + 2000 + 300);
    CHECK_EQ_I(jim_os_set_off(JIM_UNIT_SYNTH, 2, 1), 0);
    CHECK_EQ_I(jim_os_bypassed(JIM_UNIT_SYNTH, 2), 0); /* not the guard's */
    CHECK_EQ_I(block(), 300);
    CHECK_EQ_I(jim_os_set_off(JIM_UNIT_SYNTH, 2, 0), 0);
    block();
    CHECK_EQ_I(block(), P + 2000 + 300);
    CHECK_EQ_I(jim_os_set_off(JIM_UNIT_SYNTH, 3, 1), -1); /* nothing there */
    CHECK_EQ_I(jim_os_set_off(JIM_UNIT_SYNTH, 0, 1), -1); /* a source isn't turned off */
    jim_os_remove(JIM_UNIT_SYNTH, 2); /* the target gone: the route with it */
    CHECK_EQ_I(block(), 300);
    CHECK_EQ_I(jim_os_route(JIM_UNIT_TAPE, 0, JIM_UNIT_SYNTH, 0, 0), -1); /* the tape has no modulators */
    CHECK_EQ_I(jim_os_put(JIM_UNIT_SYNTH, JIM_MOD_PLACE, 0), 0);
    jim_os_remove(JIM_UNIT_SYNTH, 1);
}

/* Issue #91: a master modulator's link into a channel's place is kept when the place empties (a sound loaded there,
 * or loaded before the channel's own): missing, no route meanwhile, its place held still; live again once a module
 * arrives there. A link within its own unit is still dropped with its target. */
static void test_missing_link(void)
{
    fresh();
    CHECK_EQ_I(jim_os_set_source(JIM_UNIT_SYNTH, &source_7, 0, 0, 0, 0, 0), 0);
    CHECK_EQ_I(jim_os_insert(JIM_UNIT_SYNTH, 1, &fx_plus), 0);
    CHECK_EQ_I(jim_os_put(JIM_UNIT_MASTER, JIM_MOD_PLACE, &modulator), 0);
    const int16_t v[JIM_PARAM_COUNT] = { 2000, -1, -1, -1, -1, -1, -1, -1 };
    jim_os_set_values(JIM_UNIT_MASTER, JIM_MOD_PLACE, v);
    CHECK_EQ_I(jim_os_route(JIM_UNIT_MASTER, 0, JIM_UNIT_SYNTH, 1, 0), 0); /* the master's, onto the synth's +1000 */
    CHECK_EQ_I(jim_os_route_missing(JIM_UNIT_MASTER, 0), 0);
    block();
    CHECK_EQ_I(block(), P + 2000 + 300);

    jim_os_remove(JIM_UNIT_SYNTH, 1); /* the synth's sound changes: its effect goes */
    CHECK_EQ_I(jim_os_route_missing(JIM_UNIT_MASTER, 0), 1);
    jim_unit target;
    unsigned place;
    int param;
    CHECK_EQ_I(jim_os_route_of(JIM_UNIT_MASTER, 0, &target, &place, &param), 0); /* kept: a save keeps it */
    CHECK_EQ_I(target, JIM_UNIT_SYNTH);
    CHECK_EQ_I(place, 1);
    CHECK_EQ_I(param, 0);
    block();
    CHECK_EQ_I(block(), 300);
    CHECK_EQ_I(jim_os_insert(JIM_UNIT_SYNTH, 1, &fx_plus), 0); /* a module arrives at its place: live again */
    CHECK_EQ_I(jim_os_route_missing(JIM_UNIT_MASTER, 0), 0);
    block();
    CHECK_EQ_I(block(), P + 2000 + 300);

    /* aimed at a place not yet filled (the master's sound loaded before the synth's): kept, missing; a module
     * arriving elsewhere doesn't take it, nor does one sliding into its place */
    jim_os_remove(JIM_UNIT_SYNTH, 1);
    CHECK_EQ_I(jim_os_route(JIM_UNIT_MASTER, 0, JIM_UNIT_SYNTH, 2, 0), 0);
    CHECK_EQ_I(jim_os_route_missing(JIM_UNIT_MASTER, 0), 1);
    CHECK_EQ_I(jim_os_insert(JIM_UNIT_SYNTH, 1, &fx_times2), 0);
    CHECK_EQ_I(jim_os_route_missing(JIM_UNIT_MASTER, 0), 1);
    CHECK_EQ_I(jim_os_route_of(JIM_UNIT_MASTER, 0, &target, &place, &param), 0);
    CHECK_EQ_I(place, 2); /* held still: missing links don't follow */
    CHECK_EQ_I(jim_os_insert(JIM_UNIT_SYNTH, 2, &fx_plus), 0);
    CHECK_EQ_I(jim_os_route_missing(JIM_UNIT_MASTER, 0), 0);
    block();
    CHECK_EQ_I(block(), P + 2000 + 300); /* the +1000, now at place 2, moved by the master's +2000 again */

    /* within its own unit an empty place is nothing to aim at, and a removed target is dropped, as before */
    CHECK_EQ_I(jim_os_put(JIM_UNIT_SYNTH, JIM_MOD_PLACE, &modulator), 0);
    CHECK_EQ_I(jim_os_route(JIM_UNIT_SYNTH, 0, JIM_UNIT_SYNTH, 3, 0), -1);
    CHECK_EQ_I(jim_os_route(JIM_UNIT_SYNTH, 0, JIM_UNIT_SYNTH, 2, 0), 0);
    jim_os_remove(JIM_UNIT_SYNTH, 2);
    CHECK_EQ_I(jim_os_route_of(JIM_UNIT_SYNTH, 0, &target, &place, &param), -1);
    CHECK_EQ_I(jim_os_route_missing(JIM_UNIT_SYNTH, 0), 0);
    CHECK_EQ_I(jim_os_route_missing(JIM_UNIT_MASTER, 0), 1); /* and the master's went missing again */

    CHECK_EQ_I(jim_os_put(JIM_UNIT_SYNTH, JIM_MOD_PLACE, 0), 0);
    CHECK_EQ_I(jim_os_put(JIM_UNIT_MASTER, JIM_MOD_PLACE, 0), 0);
    CHECK_EQ_I(jim_os_route_missing(JIM_UNIT_MASTER, 0), 0); /* its modulator gone: nothing left to miss */
    jim_os_remove(JIM_UNIT_SYNTH, 1);
}

/* E324 (ADR 0020, section 4: controls without placeholders): what a type doesn't need may be absent. A control with
 * no name is unused: it is sent no value. A note effect and a modulator have no audio, so no process(); what does
 * their work (notes, modulate) they must have. A name that is given must fit the screen. */
static uint32_t params_sent; /* bit p: a JIM_EVENT_PARAM for parameter p arrived */
static void params_event(void *state, const jim_event *e)
{
    params_sent |= e->type == JIM_EVENT_PARAM ? 1u << e->param : 0u;
    one_event(state, e);
}
#define ABSENT(var, kind_, ...)                                                                                      \
    static const jim_module var = { .abi_version = JIM_MODULE_ABI_VERSION, .kind = kind_, .id = "test." #var,        \
                                    .name = "absent", .state_size = sizeof(one_state), .state_align = 4,             \
                                    .init = one_init, .handle_event = params_event, __VA_ARGS__ }
ABSENT(fx_one_control, JIM_MODULE_EFFECT, .process = plus, .params = { [2] = { "c", 1000 }, [5] = { "f", 0 } });
ABSENT(fx_no_control, JIM_MODULE_EFFECT, .process = plus);
ABSENT(fx_no_process, JIM_MODULE_EFFECT, .params = { { "a", 0 } });
ABSENT(fx_empty_name, JIM_MODULE_EFFECT, .process = plus, .params = { { "a", 0 }, { "", 0 } });
ABSENT(fx_long_name, JIM_MODULE_EFFECT, .process = plus, .params = { { "a", 0 }, [6] = { "thirteen chars", 0 } });
ABSENT(synth_no_process, JIM_MODULE_SYNTH, .params = { { "a", 0 } });
ABSENT(clock_no_process, JIM_MODULE_CLOCK, .params = { { "a", 0 } });
ABSENT(note_no_notes, JIM_MODULE_NOTE, .process = dc, .params = { { "a", 0 } });
ABSENT(note_bare, JIM_MODULE_NOTE, .notes = seq_notes);
ABSENT(mod_no_modulate, JIM_MODULE_MODULATOR, .process = dc, .params = { { "a", 0 }, { "b", 0 } });
ABSENT(mod_bare, JIM_MODULE_MODULATOR, .modulate = offset_of);

static void test_absent(void)
{
    fresh();
    block();
    const q31 plain = block(); /* the source alone, and whatever the tests before left on the tape */
    params_sent = 0;
    CHECK_EQ_I(jim_os_insert(JIM_UNIT_SYNTH, 1, &fx_one_control), 0);
    block();
    CHECK_EQ_I(params_sent, (1u << 2) | (1u << 5)); /* its two named controls' values, and no other's */
    params_sent = 0;
    const int16_t v[JIM_PARAM_COUNT] = { 100, 200, 300, 400, 500, 600, 700, 800 };
    jim_os_set_values(JIM_UNIT_SYNTH, 1, v); /* a sound's values: only the named ones reach it */
    block();
    CHECK_EQ_I(params_sent, (1u << 2) | (1u << 5));
    jim_os_remove(JIM_UNIT_SYNTH, 1);
    CHECK_EQ_I(jim_os_insert(JIM_UNIT_SYNTH, 1, &fx_no_control), 0); /* no control at all: it runs */
    block();
    CHECK_EQ_I(block(), plain); /* its amount is 0: the source as it was */
    jim_os_remove(JIM_UNIT_SYNTH, 1);
    CHECK_EQ_I(jim_os_insert(JIM_UNIT_SYNTH, 1, &fx_no_process), -1); /* an effect is its process() */
    CHECK_EQ_I(jim_os_insert(JIM_UNIT_SYNTH, 1, &fx_empty_name), -1); /* a name given is 1 to 12 characters */
    CHECK_EQ_I(jim_os_insert(JIM_UNIT_SYNTH, 1, &fx_long_name), -1);
    CHECK_EQ_I(jim_os_set_source(JIM_UNIT_SYNTH, &synth_no_process, 0, 0, 0, 0, 0), -1);
    CHECK_EQ_I(jim_os_catalogue_add(&clock_no_process), -1);
    CHECK_EQ_I(jim_os_put(JIM_UNIT_SYNTH, JIM_NOTE_PLACE, &note_no_notes), -1);
    CHECK_EQ_I(jim_os_put(JIM_UNIT_SYNTH, JIM_MOD_PLACE, &mod_no_modulate), -1);
    /* with neither a process() nor a control: placed, run a few chunks (the audio path never calls what isn't
     * there), and the source still sounds */
    CHECK_EQ_I(jim_os_put(JIM_UNIT_SYNTH, JIM_NOTE_PLACE, &note_bare), 0);
    CHECK_EQ_I(jim_os_put(JIM_UNIT_SYNTH, JIM_MOD_PLACE, &mod_bare), 0);
    block();
    block();
    CHECK_EQ_I(block(), plain);
    CHECK_EQ_I(jim_os_put(JIM_UNIT_SYNTH, JIM_NOTE_PLACE, 0), 0);
    CHECK_EQ_I(jim_os_put(JIM_UNIT_SYNTH, JIM_MOD_PLACE, 0), 0);
}

/* M7: the unit's motion reaches a module given it, updated by the host in the main loop. E272: it is given by the
 * capability "motion" (tests/test_services.c: null without it); a module linked into a test, as these, has every
 * capability. */
static const jim_motion *seen_motion;
static int motion_inits;
static void motion_init(void *state, const jim_module_config *config)
{
    one_init(state, config);
    seen_motion = config->motion;
    motion_inits++;
}
static const jim_module tilt_mod = {
    .abi_version = JIM_MODULE_ABI_VERSION, .kind = JIM_MODULE_MODULATOR, .id = "test.tilt", .name = "tilt",
    .state_size = sizeof(one_state), .state_align = 4, .params = { { "a", 0 }, { "b", 0 } },
    .init = motion_init, .handle_event = one_event, .process = dc, .modulate = offset_of,
};
/* E395: the motion is looked for 250 times a second at most: a collect a 250th of a second on. */
static void collect_later(void)
{
    fake_cycles += jim_hal_cycles_hz() / 250u;
    jim_audio_collect();
}

static void test_motion(void)
{
    fresh();
    CHECK_EQ_I(jim_os_set_source(JIM_UNIT_SYNTH, &source_7, 0, 0, 0, 0, 0), 0);
    motion_inits = 0;
    seen_motion = 0;
    CHECK_EQ_I(jim_os_put(JIM_UNIT_SYNTH, JIM_MOD_PLACE, &tilt_mod), 0);
    block();
    CHECK_EQ_I(motion_inits, 1);
    CHECK(seen_motion != 0);
    if (!seen_motion) {
        return;
    }
    fake_motion_on = 0;
    collect_later();
    CHECK_EQ_I(seen_motion->readings, 0); /* none yet */
    fake_motion_on = 1;
    fake_motion[0] = 120, fake_motion[1] = -40, fake_motion[2] = 990;
    collect_later();
    CHECK_EQ_I(seen_motion->x_mg, 120);
    CHECK_EQ_I(seen_motion->y_mg, -40);
    CHECK_EQ_I(seen_motion->z_mg, 990);
    CHECK_EQ_I(seen_motion->readings, 1);
    collect_later();
    CHECK_EQ_I(seen_motion->readings, 1); /* the same values: no new reading */
    fake_motion[0] = -500;
    collect_later();
    CHECK_EQ_I(seen_motion->x_mg, -500);
    CHECK_EQ_I(seen_motion->readings, 2);
    fake_motion[0] = 300;
    jim_audio_collect(); /* E395: looked for 250 times a second at most: not straight after */
    CHECK_EQ_I(seen_motion->x_mg, -500);
    collect_later();
    CHECK_EQ_I(seen_motion->x_mg, 300);
    CHECK_EQ_I(seen_motion->readings, 3);
    CHECK_EQ_I(jim_os_put(JIM_UNIT_SYNTH, JIM_MOD_PLACE, 0), 0);
    block();
    fake_motion_on = 0;
}

/* M7, E246: a module asks for the input's gain (the input service's set_gain); the host applies it once a change, and
 * the gain applied comes back in the service's state. */
static const jim_screen_service *seen_screen;
static const jim_screen_set_service *seen_screen_set;
static const jim_system_service *seen_system;
static const jim_input_service *seen_input;
static const jim_output_service *seen_output;
static void gain_init(void *state, const jim_module_config *config)
{
    one_init(state, config);
    seen_gain_transport = config->transport;
    seen_screen = config->screen;
    seen_screen_set = config->screen_set;
    seen_system = config->system;
    seen_input = config->input;
    seen_output = config->output;
}
static const jim_module hearing_gain = {
    .abi_version = JIM_MODULE_ABI_VERSION, .kind = JIM_MODULE_SYNTH, .id = "test.hears", .name = "hears",
    .state_size = sizeof(one_state), .state_align = 4,
    .params = { { "a", 0 }, { "b", 0 }, { "c", 0 }, { "d", 0 } },
    .init = gain_init, .handle_event = one_event, .process = dc,
};

static const jim_module input_through; /* below */

static void test_input_gain(void)
{
    fresh();
    seen_input = 0;
    CHECK_EQ_I(jim_os_module_declare(&hearing_gain, JIM_MODFILE_CAPS), 0); /* every capability, "input" among them */
    CHECK_EQ_I(jim_os_set_source(JIM_UNIT_SYNTH, &hearing_gain, 0, 0, 0, 0, 0), 0);
    block();
    CHECK(seen_input != 0);
    if (!seen_input) {
        return;
    }
    /* E257-E259: and the transport, the screen and the system, each its own table; the system's says who it is */
    CHECK(seen_gain_transport != 0 && seen_screen != 0 && seen_screen_set != 0 && seen_system != 0);
    if (seen_system) {
        CHECK(jim_str_equal(seen_system->id, "test.hears"));
        CHECK_EQ_I(seen_system->version, 0); /* not from a file */
        CHECK(seen_system->installed == 0); /* not a utility */
        CHECK(jim_str_equal(seen_system->state->os_version, JIM_OS_VERSION));
        CHECK_EQ_I(seen_system->state->abi, JIM_MODULE_ABI_VERSION);
    }
    jim_audio_collect();
    const int32_t calls = hal_gain_calls;
    CHECK_EQ_I(jim_input_gain(seen_input, 30), 0); /* +15 dB asked */
    block();
    jim_audio_collect();
    CHECK_EQ_I(hal_gain, 30);
    block();
    jim_input_state in;
    jim_audio_input(&in);
    CHECK_EQ_I(in.gain_half_db, 30);
    CHECK_EQ_I(in.gain_applied, 20); /* the platform's +10 dB */
    CHECK_EQ_I(seen_input->state->gain_half_db, 30); /* and as modules read it */
    CHECK_EQ_I(seen_input->state->gain_applied, 20);
    jim_audio_collect();
    CHECK_EQ_I(hal_gain_calls, calls + 1); /* once a change */
    /* the other requests: the route (a JIM_ROUTE_*), monitoring, a sample's id; the state follows a chunk later */
    CHECK_EQ_I(jim_input_route(seen_input, JIM_ROUTE_LINE), 0);
    CHECK_EQ_I(jim_input_route(seen_input, JIM_ROUTES), -1);
    CHECK_EQ_I(jim_input_monitor(seen_input, 7), 0);
    CHECK_EQ_I(jim_input_take(seen_input, -1), -1);
    CHECK_EQ_I(seen_input->state->route, JIM_ROUTE_MIC); /* not yet */
    block();
    CHECK_EQ_I(seen_input->state->route, JIM_ROUTE_LINE);
    CHECK_EQ_I(seen_input->state->monitor, 1);
    CHECK_EQ_I(jim_input_monitor(seen_input, 0), 0);
    CHECK_EQ_I(jim_input_route(seen_input, JIM_ROUTE_MIC), 0);
    CHECK_EQ_I(jim_input_gain(seen_input, 0), 0);
    block();
    /* E246: the input's level: a chunk's peak at once, monitored or not, then falling back over about 0.2 s */
    static q31 loud[256];
    for (int i = 0; i < 256; i++) {
        loud[i] = i == 100 ? -0x40000000 : 0x01000000; /* one frame at half scale (negative), the rest far below */
    }
    CHECK_EQ_I(seen_input->state->peak, 0);
    jim_os_audio_in(loud, loud, 256);
    block();
    CHECK_EQ_I(seen_input->state->monitor, 0);
    const uint32_t top = seen_input->state->peak;
    CHECK(top <= 0x3FFFu && top > 0x3E00u); /* half scale, less the fall of the chunks after it in this block */
    jim_os_audio_in(0, 0, 0);
    uint32_t last = top;
    for (int i = 0; i < 40; i++) { /* 40 blocks of 256: 0.23 s */
        block();
        CHECK(seen_input->state->peak <= last);
        last = seen_input->state->peak;
    }
    CHECK(last < top / 3u && last > top / 12u);
    for (int i = 0; i < 400; i++) {
        block();
    }
    CHECK_EQ_I(seen_input->state->peak, 0);
    /* E247: the master's level, measured since a module was given the output service (this one): the input, heard,
     * reaches the master. Heard only through a module in the input's place: with none, monitoring hears nothing
     * (the owner, 2026-12-12: the mic was heard on a set with no input module) */
    CHECK(seen_output != 0);
    if (seen_output) {
        const jim_input_service *const input = seen_input;
        const jim_output_service *const output = seen_output;
        CHECK_EQ_I(output->state->peak, 0);
        CHECK_EQ_I(jim_input_monitor(input, 1), 0);
        block();
        jim_os_audio_in(loud, loud, 256);
        block();
        jim_os_audio_in(0, 0, 0);
        CHECK_EQ_I(output->state->peak, 0); /* no input module: nothing heard */
        CHECK_EQ_I(jim_os_put(JIM_UNIT_INPUT, 0, &input_through), 0);
        block();
        seen_input = input;
        seen_output = output;
        jim_os_audio_in(loud, loud, 256);
        block();
        jim_os_audio_in(0, 0, 0);
        CHECK(seen_output->state->peak <= 0x3FFFu && seen_output->state->peak > 0x3E00u);
        CHECK_EQ_I(jim_os_put(JIM_UNIT_INPUT, 0, 0), 0);
        CHECK_EQ_I(jim_input_monitor(seen_input, 0), 0);
        for (int i = 0; i < 440; i++) {
            block();
        }
        CHECK_EQ_I(seen_output->state->peak, 0);
    }
    seen_input = 0;
    seen_output = 0;
    CHECK_EQ_I(jim_os_set_source(JIM_UNIT_SYNTH, &source_7, 0, 0, 0, 0, 0), 0);
    block();
}

/* E264: the input's level with a module in the input's place, as on the unit (the FM module, the mic's): what the
 * module is handed is the platform's input, and what it puts out is what the level is taken from and what a sampler
 * hears. A steady tone of a known size reads exactly that size, however quiet (the radio's sound on the unit peaks
 * near -56 dBFS, E212: 0x0036 of 0x7FFF); with the module silent or the platform handing nothing over it is 0. */
static uint32_t through_calls, through_fed;
static int through_silent; /* the module puts out silence, whatever it is handed */
static void through(void *state, const q31 *il, const q31 *ir, q31 *ol, q31 *or_, uint32_t n)
{
    const int silent = through_silent;
    (void)state;
    through_calls++;
    through_fed += il != 0;
    for (uint32_t i = 0; i < n; i++) {
        ol[i] = il && !silent ? il[i] : 0;
        or_[i] = ir && !silent ? ir[i] : 0;
    }
}
static const jim_module input_through = {
    .abi_version = JIM_MODULE_ABI_VERSION, .kind = JIM_MODULE_INPUT, .id = "test.through", .name = "through",
    .state_size = sizeof(one_state), .state_align = 4,
    .params = { { "a", 0 }, { "b", 0 }, { "c", 0 }, { "d", 0 } },
    .init = gain_init, .handle_event = one_event, .process = through,
};

static void test_input_level_module(void)
{
    fresh();
    seen_input = 0;
    CHECK_EQ_I(jim_os_put(JIM_UNIT_INPUT, 0, &input_through), 0);
    block();
    CHECK(seen_input != 0);
    if (!seen_input) {
        return;
    }
    static const q31 sizes[] = { 0x00360000, 0x00010000, 0x00C60000, 0x20000000, 0x7FFFFFFF };
    static q31 tone_l[256], tone_r[256];
    for (unsigned k = 0; k < sizeof sizes / sizeof sizes[0]; k++) {
        for (int i = 0; i < 256; i++) { /* a square wave on the left, half its size on the right: the larger counts */
            tone_l[i] = (i & 8) ? sizes[k] : -sizes[k];
            tone_r[i] = tone_l[i] / 2;
        }
        through_calls = through_fed = 0;
        jim_os_audio_in(tone_l, tone_r, 256);
        block();
        block();
        CHECK(through_calls > 0);
        CHECK_EQ_I(through_fed, through_calls); /* every chunk handed the platform's input */
        CHECK_EQ_I(seen_input->state->peak, sizes[k] >> 16);
        jim_os_audio_in(0, 0, 0);
        for (int i = 0; i < 440; i++) {
            block();
        }
        CHECK_EQ_I(seen_input->state->peak, 0);
    }
    /* E388: the largest magnitude wherever it is: one sample, on either side, of either sign (a negative one's is
     * its complement: -2^31 reads full scale, -1 reads 0) */
    static const struct {
        q31 l, r, rest;
        uint32_t peak;
    } one[] = {
        { INT32_MIN, 0, 0, 0x7FFF },          { 0, INT32_MIN, 0, 0x7FFF },   { -0x30000000, 0x10000000, 0, 0x2FFF },
        { 0x10000000, -0x30000000, 0, 0x2FFF }, { 0x30000000, -0x10000000, 0, 0x3000 }, { -1, -1, -1, 0 },
        { -0x00010001, -0x00010000, -0x00010000, 1 }, { 0x40000000, 0x40000000, -0x40000000, 0x4000 },
    };
    for (unsigned k = 0; k < sizeof one / sizeof one[0]; k++) {
        for (int i = 0; i < 256; i++) {
            tone_l[i] = tone_r[i] = one[k].rest;
        }
        tone_l[200] = one[k].l; /* in the second block's second chunk: nothing has fallen when it is read */
        tone_r[200] = one[k].r;
        jim_os_audio_in(tone_l, tone_r, 256);
        block();
        block();
        CHECK_EQ_I(seen_input->state->peak, one[k].peak);
        jim_os_audio_in(0, 0, 0);
        for (int i = 0; i < 440; i++) {
            block();
        }
        CHECK_EQ_I(seen_input->state->peak, 0);
    }
    /* the module's output is what is measured: it silent, the level is 0 whatever the platform hands over */
    for (int i = 0; i < 256; i++) {
        tone_l[i] = tone_r[i] = 0x20000000;
    }
    through_silent = 1;
    jim_os_audio_in(tone_l, tone_r, 256);
    for (int i = 0; i < 440; i++) {
        block();
    }
    CHECK_EQ_I(seen_input->state->peak, 0);
    through_silent = 0;
    block();
    block();
    CHECK_EQ_I(seen_input->state->peak, 0x2000);
    jim_os_audio_in(0, 0, 0);
    CHECK_EQ_I(jim_os_put(JIM_UNIT_INPUT, 0, 0), 0);
    for (int i = 0; i < 440; i++) {
        block();
    }
    seen_input = 0;
    seen_output = 0;
}

#if !defined(__bfin__)
/* E268: an isolated module unloaded while it plays. Could a request it left in its last calls' queue pass the
 * capability check once the loader has forgotten it (jim_os_module_capabilities gives a pointer it doesn't know every
 * capability: a module linked into a host test)? Two answers:
 * - no call of it is made after jim_os_module_unload returns: the audio path takes the queued change before its next
 *   chunk, and a call's requests are handled as the call ends, so none is left over;
 * - and while its isolation is still open (until the audio path has let go and a few frames were drawn), a request in
 *   its name is refused: it has no capability any more. */
static uint32_t forger_calls;
static void forger(void *state, const q31 *il, const q31 *ir, q31 *ol, q31 *or_, uint32_t n)
{
    (void)state;
    (void)il;
    (void)ir;
    forger_calls++;
    (void)jim_isolate_request(JIM_ACTION_HOST_INPUT_GAIN, 24); /* written into the call's queue, as a forged one is */
    (void)jim_isolate_request(JIM_ACTION_SET_SAFE_AREA, 0x01010101);
    for (uint32_t i = 0; i < n; i++) {
        ol[i] = or_[i] = 0;
    }
}
static uint32_t forger_released;
static void forger_release(void *handle)
{
    (void)handle;
    forger_released++;
}
static const jim_module forging = {
    .abi_version = JIM_MODULE_ABI_VERSION, .kind = JIM_MODULE_EFFECT, .id = "test.forger", .name = "forger",
    .state_size = sizeof(one_state), .state_align = 4,
    .params = { { "a", 0 }, { "b", 0 }, { "c", 0 }, { "d", 0 } },
    .init = one_init, .handle_event = one_event, .process = forger,
};

static void test_unloaded_isolated_requests(void)
{
    fresh();
    char why[80] = "";
    /* a host library, no manifest: isolated; no capability. A handle, as a module file has its block: given back only once nothing can
     * still be running it, its isolation open until then */
    CHECK_EQ_I(jim_os_module_add(&forging, "test", &forger_released, forger_release, why, sizeof why), 0);
    CHECK(jim_isolate_is(&forging));
    CHECK_EQ_I(jim_os_module_capabilities(&forging), 0);
    CHECK_EQ_I(jim_os_insert(JIM_UNIT_SYNTH, 1, &forging), 0);
    jim_input_state in;
    jim_audio_input(&in);
    const int32_t gain = in.gain_half_db;
    forger_calls = 0;
    block();
    block();
    CHECK(forger_calls > 0);
    jim_audio_input(&in);
    CHECK_EQ_I(in.gain_half_db, gain); /* loaded, without the capability: refused */
    CHECK_EQ_I(jim_os_module_unload("test.forger", ""), 0);
    const uint32_t calls = forger_calls;
    CHECK(jim_isolate_is(&forging)); /* its isolation still open: the audio path hasn't let go yet */
    const jim_action forged = { JIM_ACTION_HOST_INPUT_GAIN, 0, 0, 24 };
    CHECK_EQ_I(jim_services_request(&forging, &forged), -1); /* a request in its name now: refused */
    const jim_action area = { JIM_ACTION_SET_SAFE_AREA, 0, 0, 0x01010101 };
    CHECK_EQ_I(jim_services_request(&forging, &area), -1);
    CHECK_EQ_I(jim_os_module_capabilities(&forging), 0);
    for (int i = 0; i < 8; i++) {
        block();
        jim_audio_collect();
    }
    CHECK_EQ_I(forger_calls, calls); /* never called again */
    jim_audio_input(&in);
    CHECK_EQ_I(in.gain_half_db, gain);
}
#endif

/* ABI 7 amendment (2026-12-05): load() gets its saved state 8-byte aligned, however the host held it (SOUND22 crashed at
 * start on the unit, which faults on a misaligned 32-bit read: a sampler's sound restored from a misaligned buffer). */
static uintptr_t loaded_at;
static uint32_t loaded_bytes, loaded_word;
static int aligned_load(void *state, const void *in, uint32_t bytes, uint16_t version)
{
    (void)state;
    (void)version;
    loaded_at = (uintptr_t)in;
    loaded_bytes = bytes;
    loaded_word = *(const uint32_t *)in; /* as a module reads its own struct */
    return 0;
}
static const jim_module source_loading = {
    .abi_version = JIM_MODULE_ABI_VERSION, .kind = JIM_MODULE_SYNTH, .id = "test.load", .name = "load",
    .state_size = sizeof(one_state), .state_align = 4,
    .params = { { "a", 0 }, { "b", 0 }, { "c", 0 }, { "d", 0 } },
    .init = one_init, .handle_event = one_event, .process = dc, .load = aligned_load,
};

static void test_load_aligned(void)
{
    fresh();
    static _Alignas(8) uint8_t file[16];
    for (unsigned k = 0; k < sizeof file; k++) {
        file[k] = (uint8_t)(k + 1u);
    }
    for (unsigned off = 0; off < 8u; off++) { /* the saved state wherever its chunk fell in a file */
        loaded_at = 1;
        CHECK_EQ_I(jim_os_set_source(JIM_UNIT_SYNTH, &source_loading, 0, file + off, 8, 1, 0), 0);
        CHECK_EQ_I((int)(loaded_at & 7u), 0);
        CHECK_EQ_I((int)loaded_bytes, 8);
        CHECK_EQ_I((int)(loaded_word & 0xFFu), (int)(off + 1u)); /* its bytes, not another's */
        block();
        jim_os_tick(0);
    }
}

/* Memory by role (memory.h, the owner 2026-12-05): a source swapped while its role's fast share is held starts in slow
 * memory and is moved into the share once the old one is let go, without a change in its sound; swapping again and
 * again never runs out; a state that points into itself stays where it is. */
typedef struct {
    q31 value;
    uint32_t more[300]; /* 1.2 KB: as a real synth's, within the synth's share */
} big_state;
static void big_init(void *state, const jim_module_config *config)
{
    (void)config;
    ((big_state *)state)->value = 0;
}
static void big_event(void *state, const jim_event *e)
{
    if (e->type == JIM_EVENT_PARAM && e->param == 0) {
        ((big_state *)state)->value = (q31)e->value;
    }
}
static void big_dc(void *state, const q31 *il, const q31 *ir, q31 *ol, q31 *or_, uint32_t n)
{
    (void)il;
    (void)ir;
    for (uint32_t i = 0; i < n; i++) {
        ol[i] = or_[i] = ((big_state *)state)->value;
    }
}
static const jim_module source_big = {
    .abi_version = JIM_MODULE_ABI_VERSION, .kind = JIM_MODULE_SYNTH, .id = "test.big", .name = "big",
    .state_size = sizeof(big_state), .state_align = 4, .params = { { "a", 0 }, { "b", 0 }, { "c", 0 }, { "d", 0 } },
    .init = big_init, .handle_event = big_event, .process = big_dc,
};
typedef struct {
    q31 value;
    void *self; /* a pointer into its own state: not movable */
    uint32_t more[150]; /* 0.6 KB: no room beside the one before in the share */
} selfish_state;
static void selfish_init(void *state, const jim_module_config *config)
{
    (void)config;
    ((selfish_state *)state)->value = 0;
    ((selfish_state *)state)->self = state;
}
static const jim_module source_selfish = {
    .abi_version = JIM_MODULE_ABI_VERSION, .kind = JIM_MODULE_SYNTH, .id = "test.self", .name = "self",
    .state_size = sizeof(selfish_state), .state_align = 8, .params = { { "a", 0 }, { "b", 0 }, { "c", 0 }, { "d", 0 } },
    .init = selfish_init, .handle_event = one_event, .process = dc,
};

static int in_synth_share(void)
{
    return jim_mem_in_share_fast(JIM_MEM_SYNTH, jim_audio_slot_state(JIM_UNIT_SYNTH, 0));
}

static void test_roles_fast(void)
{
    static _Alignas(32) uint64_t roles_fast[2048]; /* 16 KB: the shares and some to share */
    static _Alignas(32) uint64_t slow[8192];
    jim_os_memory(roles_fast, sizeof roles_fast, slow, sizeof slow);
    int16_t v[JIM_PARAM_COUNT] = { 1234, -1, -1, -1, -1, -1, -1, -1 };
    CHECK_EQ_I(jim_os_set_source(JIM_UNIT_SYNTH, &source_big, v, 0, 0, 0, 0), 0);
    const q31 others = block() - 1234; /* the rest of the graph (an earlier test's tape) */
    CHECK_EQ_I(block() - others, 1234);
    CHECK(in_synth_share()); /* the share was free: there at once */
    v[0] = 2345;
    CHECK_EQ_I(jim_os_set_source(JIM_UNIT_SYNTH, &source_big, v, 0, 0, 0, 0), 0);
    CHECK(!jim_mem_is_fast(jim_audio_slot_state(JIM_UNIT_SYNTH, 0))); /* held by the old one: slow for now */
    CHECK_EQ_I(block() - others, 2345);
    jim_audio_collect(); /* the old one let go: the move asked */
    CHECK_EQ_I(block() - others, 2345); /* copied between chunks: the same sound */
    jim_audio_collect(); /* moved: the copy left freed */
    CHECK(in_synth_share());
    CHECK_EQ_I(block() - others, 2345);
    for (int i = 0; i < 40; i++) { /* swapping again and again: each ends in the share, nothing leaks */
        v[0] = (int16_t)(100 + i);
        CHECK_EQ_I(jim_os_set_source(JIM_UNIT_SYNTH, &source_big, v, 0, 0, 0, 0), 0);
        CHECK_EQ_I(block() - others, 100 + i);
        jim_audio_collect();
        block();
        jim_audio_collect();
        CHECK(in_synth_share());
        CHECK_EQ_I(block() - others, 100 + i);
    }
    v[0] = 777;
    CHECK_EQ_I(jim_os_set_source(JIM_UNIT_SYNTH, &source_selfish, v, 0, 0, 0, 0), 0);
    for (int i = 0; i < 4; i++) {
        CHECK_EQ_I(block() - others, 777);
        jim_audio_collect();
    }
    CHECK(!in_synth_share()); /* a pointer into itself: left where it is */
    CHECK_EQ_I(block() - others, 777);
    CHECK_EQ_I(jim_os_set_source(JIM_UNIT_SYNTH, &source_big, v, 0, 0, 0, 0), 0); /* another: movable again */
    for (int i = 0; i < 4; i++) {
        block();
        jim_audio_collect();
    }
    CHECK(in_synth_share());
    CHECK_EQ_I(block() - others, 777);
}

/* A role's big share (the album's ring) held by the one before: the old goes first, the new one follows into the share
 * once the audio path has let go; meanwhile the place is empty. */
/* E412: a region holds a block for every module there can be (128), with gaps between them: the unit's module code
 * is one such region, and at 48 blocks it refused the 48th module file with room to spare. */
static void test_arena_many(void)
{
    static _Alignas(32) uint8_t region[64u << 10];
    static void *held[128];
    jim_arena a;
    static jim_arena_block blocks[2u * 128u + 8u]; /* as the module code's (core/os/src/modules.c) */
    jim_arena_init(&a, blocks, sizeof blocks / sizeof blocks[0], region, sizeof region);
    for (unsigned i = 0; i < 128u; i++) { /* 128 modules' blocks */
        held[i] = jim_arena_alloc(&a, 96u + (i % 3u) * 32u, 4u);
        CHECK(held[i] != 0);
    }
    for (unsigned i = 0; i < 128u; i += 2u) { /* every other one removed: a free block between each two */
        jim_arena_free(&a, held[i]);
    }
    for (unsigned i = 0; i < 128u; i += 2u) { /* smaller ones in their places: each gap splits */
        held[i] = jim_arena_alloc(&a, 32u, 4u);
        CHECK(held[i] != 0);
    }
    CHECK(jim_arena_largest(&a) >= 32u << 10); /* and the rest of the region is still to be had */
    CHECK(jim_arena_alloc(&a, 32u << 10, 32u) != 0);
}

/* E146: freed memory is cleared in the background, a slice a pass, so what is taken next comes zeroed at once; what
 * isn't swept yet is cleared when taken, as before. Every block taken reads zero either way. */
static void test_sweep(void)
{
    static _Alignas(32) uint8_t region[64u << 10];
    for (uint32_t i = 0; i < sizeof region; i++) {
        region[i] = 0xEEu;
    }
    jim_arena a;
    static jim_arena_block blocks[JIM_ARENA_BLOCKS];
    jim_arena_init(&a, blocks, JIM_ARENA_BLOCKS, region, sizeof region);
    uint8_t *p = jim_arena_alloc(&a, 4096u, 32u);
    CHECK(p != 0 && jim_arena_clean(&a, p) == 0u); /* as the platform gave it: not known */
    uint32_t swept = 0, n;
    void *at;
    while ((n = jim_arena_dirty(&a, 1000u, &at)) != 0u) { /* the rest, in slices */
        CHECK(n <= 1000u);
        uint8_t *b = at;
        for (uint32_t i = 0; i < n; i++) {
            b[i] = 0;
        }
        swept += n;
    }
    CHECK(swept == sizeof region - 4096u);
    uint8_t *q = jim_arena_alloc(&a, 8192u, 32u);
    CHECK(q == p + 4096 && jim_arena_clean(&a, q) == 8192u);
    jim_arena_free(&a, p); /* written: not clean */
    uint8_t *r = jim_arena_alloc(&a, 4096u, 32u);
    CHECK(r == p && jim_arena_clean(&a, r) == 0u);

    /* Through the core's memory: taken, written, let go; then taken again, swept or not, it reads zero. */
    static _Alignas(32) uint8_t big[256u << 10];
    for (uint32_t i = 0; i < sizeof big; i++) {
        big[i] = 0xEEu;
    }
    jim_mem_reset();
    jim_mem_add_big(big, sizeof big);
    for (int round = 0; round < 2; round++) {
        uint32_t got;
        uint8_t *bulk = jim_mem_bulk(-1, 64u << 10, &got);
        CHECK(bulk != 0 && got == (64u << 10));
        int zero = 1;
        for (uint32_t i = 0; bulk && i < got; i++) {
            zero &= bulk[i] == 0;
            bulk[i] = 0xFFu;
        }
        CHECK(zero);
        jim_mem_free(bulk);
        if (round == 0) {
            uint32_t total = 0;
            while ((n = jim_mem_sweep(16u << 10)) != 0u) {
                CHECK(n <= (16u << 10));
                total += n;
            }
            CHECK(total == sizeof big); /* everything free, all of it dirty: swept */
        }
    }
    jim_mem_reset();
}

static void test_roles_big(void)
{
    static _Alignas(32) uint64_t album_fast[2048];
    static _Alignas(32) uint8_t slow[8u << 20]; /* 8 MB: the album's 6 MB share and 2 MB shared */
    jim_os_memory(album_fast, sizeof album_fast, slow, sizeof slow);
    CHECK(jim_mem_share_big(JIM_MEM_ALBUM) == 6u << 20);
    CHECK_EQ_I(jim_os_put(JIM_UNIT_RECORDER, 0, &album_rec), 0);
    CHECK(jim_mem_share_busy_big(JIM_MEM_ALBUM)); /* its share: 6 MB of the 16 it asked (a module may get less) */
    CHECK_EQ_I(jim_os_put(JIM_UNIT_RECORDER, 0, &album_rec), 0); /* again: the share is held */
    CHECK(jim_os_slot_module(JIM_UNIT_RECORDER, 0) == 0);         /* the old one gone first */
    block();
    jim_audio_collect(); /* let go, then the new one into the share */
    CHECK(jim_os_slot_module(JIM_UNIT_RECORDER, 0) == &album_rec);
    CHECK(jim_mem_share_busy_big(JIM_MEM_ALBUM));
    CHECK_EQ_I(jim_os_put(JIM_UNIT_RECORDER, 0, 0), 0);
    block();
    jim_audio_collect();
    CHECK(!jim_mem_share_busy_big(JIM_MEM_ALBUM));
}

/* Issue #84: the master as the input (JIM_ROUTE_MASTER): what is heard, a chunk (64 frames) later, so a sampler hears
 * the unit itself. A source echoing its input, then +P on the master: each chunk is the one before plus P. The input
 * channel, monitored, is never heard on it (it would add the master to itself); off it, the platform's input again; back
 * on it, nothing old is heard (the ring starts empty). */
static void test_master_route(void)
{
    fresh();
    CHECK_EQ_I(jim_os_module_declare(&source_hearing, JIM_MODFILE_CAP_INPUT), 0);
    CHECK_EQ_I(jim_os_set_source(JIM_UNIT_SYNTH, &source_hearing, 0, 0, 0, 0, 0), 0);
    CHECK_EQ_I(jim_os_put(JIM_UNIT_INPUT, 0, &input_through), 0);
    CHECK_EQ_I(jim_os_insert(JIM_UNIT_MASTER, 1, &fx_plus), 0);
    jim_audio_request(JIM_ACTION_HOST_INPUT_MONITOR, 1);
    jim_audio_request(JIM_ACTION_HOST_INPUT_ROUTE, JIM_ROUTE_MASTER);
    CHECK_EQ_I(block(), 4 * P); /* four chunks: P, 2P, 3P, 4P */
    CHECK_EQ_I(left[63], P);
    CHECK_EQ_I(left[64], 2 * P);
    CHECK_EQ_I(block(), 8 * P);
    jim_audio_request(JIM_ACTION_HOST_INPUT_ROUTE, JIM_ROUTE_MIC); /* the platform's (none here): silence */
    CHECK_EQ_I(block(), P);
    jim_audio_request(JIM_ACTION_HOST_INPUT_ROUTE, JIM_ROUTE_MASTER);
    CHECK_EQ_I(block(), 4 * P); /* from silence again */
    jim_audio_request(JIM_ACTION_HOST_INPUT_ROUTE, JIM_ROUTE_MIC);
    jim_audio_request(JIM_ACTION_HOST_INPUT_MONITOR, 0);
    jim_os_remove(JIM_UNIT_MASTER, 1);
    CHECK_EQ_I(jim_os_put(JIM_UNIT_INPUT, 0, 0), 0);
    CHECK_EQ_I(jim_os_set_source(JIM_UNIT_SYNTH, &source_7, 0, 0, 0, 0, 0), 0);
    block();
}

/* Issue #124: the USB out. A module that declares "usb-out" adds into the streams only while settings choose its place;
 * the core zeroes them each chunk, so what it doesn't send is silence; with the master chosen they are left alone (the
 * platform streams the master). A source split at its note effect's notes sends each part where it belongs. */
typedef struct {
    const jim_usb_out_status *usb;
    q31 calls;
} send_state;
static void send_init(void *state, const jim_module_config *config)
{
    send_state *s = state;
    s->usb = config && config->usb_out ? config->usb_out->state : 0;
    s->calls = 0;
}
static void send_process(void *state, const q31 *il, const q31 *ir, q31 *ol, q31 *or_, uint32_t n)
{
    send_state *s = state;
    s->calls++; /* without an input: this call's number, so each part of a split chunk is told apart */
    for (uint32_t i = 0; i < n; i++) {
        ol[i] = il ? il[i] : s->calls;
        or_[i] = ir ? ir[i] : -s->calls;
    }
    (void)jim_usb_out_add(s->usb, 0, ol, or_, n);
}
static void send_event(void *state, const jim_event *e)
{
    (void)state;
    (void)e;
}
static const jim_module send_synth = {
    .abi_version = JIM_MODULE_ABI_VERSION, .kind = JIM_MODULE_SYNTH, .id = "test.send", .name = "send",
    .state_size = sizeof(send_state), .state_align = _Alignof(send_state),
    .params = { { "a", 0 } },
    .init = send_init, .handle_event = send_event, .process = send_process,
};
static const jim_module send_input = {
    .abi_version = JIM_MODULE_ABI_VERSION, .kind = JIM_MODULE_INPUT, .id = "test.send.input", .name = "send input",
    .state_size = sizeof(send_state), .state_align = _Alignof(send_state),
    .params = { { "a", 0 } },
    .init = send_init, .handle_event = send_event, .process = send_process,
};

/* Issue #125: what the core hands the platform for a computer (jim_hal_usb_audio), chunk after chunk, as the unit's
 * USB ring takes it: every pair's frames in order (0 for a null stream and the pairs past those handed), the chunks,
 * and the pairs of the last one. */
static q31 heard[2u * JIM_USB_OUT_PAIRS][512];
static uint32_t heard_frames, heard_chunks, heard_pairs, heard_long;
void jim_hal_usb_audio(const int32_t *const *streams, uint32_t pairs, uint32_t frames)
{
    for (uint32_t i = 0; i < frames && heard_frames < 512u; i++, heard_frames++) {
        for (uint32_t k = 0; k < 2u * JIM_USB_OUT_PAIRS; k++) {
            heard[k][heard_frames] = k < 2u * pairs && streams[k] ? streams[k][i] : 0;
        }
    }
    heard_chunks++;
    heard_pairs = pairs;
    heard_long += frames > JIM_OS_USB_FRAMES; /* a chunk longer than the buffers: never */
}
static void heard_reset(void)
{
    heard_frames = heard_chunks = heard_pairs = 0;
}

static void test_usb_out(void)
{
    static q31 usb_l[JIM_OS_USB_FRAMES], usb_r[JIM_OS_USB_FRAMES], in_l[256], in_r[256];
    q31 *const streams[2] = { usb_l, usb_r };
    fresh();
    CHECK_EQ_I(jim_os_usb_out(JIM_UNIT_SYNTH, 0), -1); /* no buffers from the platform: nothing is sent */
    jim_os_audio_usb(streams, 1);
    CHECK_EQ_I(jim_os_module_declare(&send_synth, JIM_MODFILE_CAP_USB_OUT), 0);
    CHECK_EQ_I(jim_os_module_declare(&send_input, JIM_MODFILE_CAP_USB_OUT), 0);
    CHECK_EQ_I(jim_os_set_source(JIM_UNIT_SYNTH, &send_synth, 0, 0, 0, 0, 0), 0);
    CHECK_EQ_I(jim_os_put(JIM_UNIT_SYNTH, JIM_NOTE_PLACE, &note_seq), 0); /* splits it at frame 10 */
    for (uint32_t i = 0; i < 256; i++) {
        in_l[i] = (q31)(i + 1) * 1000;
        in_r[i] = -(q31)(i + 1) * 1000;
    }
    for (uint32_t i = 0; i < JIM_OS_USB_FRAMES; i++) {
        usb_l[i] = usb_r[i] = 0x55;
    }

    /* the master: the platform is handed it, one pair, a chunk at a time, every frame as the outputs have it; the
     * buffers aren't touched */
    CHECK_EQ_I(jim_os_usb_out(JIM_UNITS, 0), 0);
    heard_reset();
    block();
    CHECK_EQ_I(heard_chunks, 256 / JIM_OS_USB_FRAMES);
    CHECK_EQ_I(heard_frames, 256);
    CHECK_EQ_I(heard_pairs, 1);
    int same = 1;
    for (uint32_t i = 0; i < 256; i++) {
        same &= heard[0][i] == left[i] && heard[1][i] == right[i] && heard[2][i] == 0;
    }
    CHECK(same);
    CHECK_EQ_I(usb_l[0], 0x55);
    CHECK_EQ_I(usb_r[JIM_OS_USB_FRAMES - 1u], 0x55);

    /* the synth chosen: what it sends, each part of the split chunk at its own frames */
    CHECK_EQ_I(jim_os_usb_out(JIM_UNIT_SYNTH, 0), 0);
    heard_reset();
    jim_os_audio(left, right, 64);
    CHECK_EQ_I(heard_chunks, 1);
    const q31 first = heard[0][0];
    CHECK(first > 0);
    CHECK_EQ_I(heard[0][9], first);       /* the part before the note */
    CHECK_EQ_I(heard[0][10], first + 1);  /* the part after it, at its own frames */
    CHECK_EQ_I(heard[0][63], first + 1);
    CHECK_EQ_I(heard[1][10], -(first + 1));
    jim_os_audio(left, right, 100); /* a block that isn't a whole number of chunks: 64, then 36 */
    CHECK_EQ_I(heard_chunks, 3);
    CHECK_EQ_I(heard_frames, 164);
    CHECK_EQ_I(heard_long, 0);

    /* the input's module chosen: the synth sends nothing now, though it asks to */
    CHECK_EQ_I(jim_os_put(JIM_UNIT_INPUT, 0, &send_input), 0);
    jim_os_audio_in(in_l, in_r, 256);
    CHECK_EQ_I(jim_os_usb_out(JIM_UNIT_INPUT, 0), 0);
    heard_reset();
    block();
    same = 1;
    for (uint32_t i = 0; i < 256; i++) {
        same &= heard[0][i] == in_l[i] && heard[1][i] == in_r[i];
    }
    CHECK(same);

    /* two pairs given, the computer taking one: the second isn't lent (null) nor handed; taking two, it is lent,
     * zeroed each chunk (this sender adds only into the first) and handed */
    static q31 usb2_l[JIM_OS_USB_FRAMES], usb2_r[JIM_OS_USB_FRAMES];
    q31 *const two[4] = { usb_l, usb_r, usb2_l, usb2_r };
    jim_os_audio_usb(two, 2);
    jim_os_audio_usb_taken(1);
    usb2_l[0] = usb2_r[JIM_OS_USB_FRAMES - 1u] = 0x55;
    heard_reset();
    block();
    CHECK_EQ_I(jim_service_usb_out.pairs, 1);
    CHECK_EQ_I(heard_pairs, 1);
    CHECK(jim_service_usb_out.stream[1][0] == 0);
    CHECK_EQ_I(usb2_l[0], 0x55);
    jim_os_audio_usb_taken(2);
    heard[2][0] = heard[3][255] = 0x55;
    heard_reset();
    block();
    CHECK_EQ_I(jim_service_usb_out.pairs, 2);
    CHECK_EQ_I(heard_pairs, 2);
    CHECK_EQ_I(usb2_l[0], 0);
    CHECK_EQ_I(heard[2][0], 0);
    CHECK_EQ_I(heard[3][255], 0);
    CHECK_EQ_I(heard[0][3], in_l[3]); /* the first pair as before */
    jim_os_audio_usb_taken(1);
    jim_os_audio_usb(streams, 1);

    /* a place chosen that sends nothing: silence */
    CHECK_EQ_I(jim_os_usb_out(JIM_UNIT_DRUM, 0), 0);
    heard[0][0] = heard[1][255] = 0x55;
    heard_reset();
    block();
    CHECK_EQ_I(heard_frames, 256);
    CHECK_EQ_I(heard[0][0], 0);
    CHECK_EQ_I(heard[1][255], 0);

    /* back to the master: from the next chunk on, nothing missed in between */
    CHECK_EQ_I(jim_os_usb_out(JIM_UNITS, 0), 0);
    heard_reset();
    block();
    CHECK_EQ_I(heard_frames, 256);
    CHECK_EQ_I(heard[0][100], left[100]);
    jim_os_audio_in(0, 0, 0);
    jim_os_audio_usb(0, 0);
    CHECK_EQ_I(jim_os_put(JIM_UNIT_INPUT, 0, 0), 0);
    CHECK_EQ_I(jim_os_put(JIM_UNIT_SYNTH, JIM_NOTE_PLACE, 0), 0);
    CHECK_EQ_I(jim_os_set_source(JIM_UNIT_SYNTH, &source_7, 0, 0, 0, 0, 0), 0);
    block();
}

/* Issue #124: the multitrack chosen for the USB out: its process() runs outside run() while a mixer mixes the tracks,
 * and is lent the streams there too; the mixer's call after it isn't. Without a mixer it sends nothing here. */
static void test_usb_out_tape(void)
{
    static uint64_t big[2048];
    static uint64_t tape_state[4];
    static q31 ul[JIM_OS_USB_FRAMES], ur[JIM_OS_USB_FRAMES];
    q31 *const streams[2] = { ul, ur };
    jim_os_memory(big, sizeof big, 0, 0);
    jim_os_set_engine(&source_7, synth_state, sizeof synth_state);
    CHECK_EQ_I(jim_os_module_declare(&tape_send, JIM_MODFILE_CAP_TRACKS | JIM_MODFILE_CAP_USB_OUT), 0);
    jim_os_set_module(JIM_SLOT_TAPE, &tape_send, tape_state, sizeof tape_state, 0, 0);
    CHECK_EQ_I(jim_os_put(JIM_UNIT_MIXER, 0, &mixer), 0);
    jim_os_audio_usb(streams, 1);
    CHECK_EQ_I(jim_os_usb_out(JIM_UNIT_TAPE, 0), 0);
    heard_reset();
    CHECK_EQ_I(block(), 100 + 2 * 200); /* the sound as before */
    CHECK_EQ_I(heard[0][0], 100);        /* track 1 left, track 2 right */
    CHECK_EQ_I(heard[1][255], 200);
    CHECK_EQ_I(jim_service_usb_out.lent, 0); /* not lent past the call */
    CHECK_EQ_I(jim_os_put(JIM_UNIT_MIXER, 0, 0), 0);
    heard_reset();
    CHECK_EQ_I(block(), 300); /* no mixer: the tape's own sum, its tracks not its own */
    CHECK_EQ_I(heard[0][0], 0);
    CHECK_EQ_I(jim_os_usb_out(JIM_UNITS, 0), 0);
    jim_os_audio_usb(0, 0);
    jim_os_set_module(JIM_SLOT_TAPE, &tape2, tape_state, sizeof tape_state, 0, 0);
    CHECK_EQ_I(block(), 300);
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
    RUN(test_list_order);
    RUN(test_arena_many);
    RUN(test_note_place);
    RUN(test_master_place);
    RUN(test_input_and_tails);
    RUN(test_mixer_recorder_clock);
    RUN(test_usb_out_tape);
    RUN(test_modulation);
    RUN(test_missing_link);
    RUN(test_absent);
    RUN(test_motion);
    RUN(test_levels);
    RUN(test_input_gain);
    RUN(test_input_level_module);
    RUN(test_master_route);
    RUN(test_usb_out);
#if !defined(__bfin__) /* an isolated call without the platform's ops has its exchange only on the host (isolate.c) */
    RUN(test_unloaded_isolated_requests);
#endif
    RUN(test_load_aligned);
    RUN(test_roles_fast);
    RUN(test_roles_big);
    RUN(test_sweep);
    return test_summary();
}

