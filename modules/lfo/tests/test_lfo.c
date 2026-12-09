/*
 * The LFO (M5, docs/plans/m5-effects.md): the module alone (its routing to a parameter is the host's). Each shape at
 * 0, 90, 180 and 270 degrees, the period, depth, retrigger, invariance to how the host splits its periods, and sync
 * to a clock.
 */
#include "jim/engines/lfo.h"
#include "jim/dsp/osc_sine.h"
#include "support/test.h"
#include "support/transport_quiet.h"

static uint64_t lfo_memory[16];
/* The transport service's state (E257), its clock the test's (the LFO reads it there) */
static jim_transport_status shared = { .clock = { .frames_per_tick_q16 = 15052800u, .bpm_x100 = 12000,
                                                  .beats_per_bar = 4, .running = 1 } };
static const jim_transport_service shared_transport = JIM_TRANSPORT_QUIET(&shared);
#define clock120 (shared.clock)

static void start(const jim_clock *clock)
{
    for (uint32_t i = 0; i < sizeof lfo_memory / sizeof lfo_memory[0]; i++) {
        lfo_memory[i] = 0;
    }
    jim_module_config config = { .max_frames = 64, .transport = clock ? &shared_transport : 0 };
    jim_engine_lfo.init(lfo_memory, &config);
}

static void param(uint8_t p, q15 value)
{
    jim_event e = { .type = JIM_EVENT_PARAM, .param = p, .value = value };
    jim_engine_lfo.handle_event(lfo_memory, &e);
}

static q15 choice_value(uint32_t i, uint32_t n)
{
    return (q15)((i * (uint32_t)Q15_MAX) / (n - 1u));
}

/* Green's click (tempo sync), then green turned to division `d` (from 1 bar, where it starts). */
static void sync_to(uint32_t d)
{
    jim_event tap = { .type = JIM_EVENT_TAP, .param = JIM_LFO_TAP_SYNC };
    jim_engine_lfo.handle_event(lfo_memory, &tap);
    jim_event turn = { .type = JIM_EVENT_TURN, .param = JIM_LFO_PARAM_SPEED,
                       .value = (q15)((int32_t)d - (int32_t)JIM_LFO_DIVISION_START) };
    jim_engine_lfo.handle_event(lfo_memory, &turn);
}

static q15 modulate(uint32_t frames)
{
    return jim_engine_lfo.modulate(lfo_memory, frames);
}

static int32_t absolute(int32_t x)
{
    return x < 0 ? -x : x;
}

static void test_descriptor(void)
{
    const jim_module *m = &jim_engine_lfo;
    CHECK_EQ_I(m->abi_version, JIM_MODULE_ABI_VERSION);
    CHECK_EQ_I(m->kind, JIM_MODULE_MODULATOR);
    CHECK(m->modulate != 0);
    CHECK(m->state_size <= sizeof lfo_memory);
    CHECK(m->params[0].name != 0 && m->params[1].name != 0);
    CHECK(m->params[2].name == 0 && m->params[3].name == 0); /* the host's: the target */
    for (uint32_t i = 0; i < JIM_PARAM_COUNT; i++) {
        for (const char *const *c = m->choices[i]; c && *c; c++) {
            uint32_t length = 0;
            while ((*c)[length]) {
                length++;
            }
            CHECK(length <= JIM_NAME_MAX);
        }
    }
}

/* The offset for a shape value at full depth (+Q15_MAX gives a depth of 32766). */
static q15 at_full(q15 shape)
{
    return q31_to_q15(q15_mul_q31(shape, 32766));
}

/* Each shape where the start phase puts it, without advancing. */
static void test_shapes(void)
{
    static const q15 quarter[4] = { 0, 8192, 16384, 24576 }; /* 0, 90, 180, 270 degrees */
    const q15 sine90 = jim_sine_q15_at(0x40000000u);
    const q15 want[6][4] = {
        { 0, sine90, jim_sine_q15_at(0x80000000u), jim_sine_q15_at(0xC0000000u) },
        { 0, Q15_MAX, 0, -32768 },      /* triangle */
        { 0, 16384, -32768, -16384 },   /* saw up */
        { 0, -16384, Q15_MAX, 16384 },  /* saw down */
        { Q15_MAX, Q15_MAX, -Q15_MAX, -Q15_MAX }, /* square */
    };
    for (uint32_t shape = 0; shape < 5u; shape++) {
        for (uint32_t q = 0; q < 4u; q++) {
            start(0);
            param(JIM_LFO_PARAM_DEPTH, Q15_MAX);
            param(JIM_LFO_PARAM_SHAPE, choice_value(shape, 6));
            param(JIM_LFO_PARAM_PHASE, quarter[q]);
            CHECK_EQ_I(modulate(0), at_full(want[shape][q]));
        }
    }
    CHECK(absolute(jim_sine_q15_at(0x80000000u)) <= 1);
}

/* 20 Hz is 2205 frames a cycle, 0.05 Hz 882000: count the square's falls over 10 s in 32-frame periods. */
static void test_period(void)
{
    start(0);
    param(JIM_LFO_PARAM_SHAPE, choice_value(JIM_LFO_SQUARE, 6));
    param(JIM_LFO_PARAM_RATE, Q15_MAX);
    q15 last = modulate(0);
    uint32_t falls = 0;
    for (uint32_t n = 0; n < 441000u / 32u; n++) {
        q15 now = modulate(32);
        falls += now < 0 && last > 0;
        last = now;
    }
    CHECK(falls >= 199u && falls <= 201u); /* 200 within one cycle (6e-5 from the exp2 table) */

    /* The slowest: the saw rises 32-frame step by step for 882000 frames; after half of it, at the middle. */
    start(0);
    param(JIM_LFO_PARAM_SHAPE, choice_value(JIM_LFO_SAW_UP, 6));
    param(JIM_LFO_PARAM_DEPTH, Q15_MAX);
    param(JIM_LFO_PARAM_RATE, 0);
    q15 v = 0;
    for (uint32_t n = 0; n < 441000u / 32u; n++) {
        v = modulate(32);
    }
    CHECK(v > 32000); /* just short of the top: 441000 / 882000 of a cycle is 0.5 */
    v = modulate(64);
    CHECK(v < -32000); /* and over it */
}

/* Depth: the middle is none; below it, inverted. */
static void test_depth(void)
{
    start(0);
    param(JIM_LFO_PARAM_DEPTH, 16384);
    for (uint32_t n = 0; n < 1000u; n++) {
        CHECK_EQ_I(modulate(32), 0);
    }
    for (int sign = 0; sign < 2; sign++) {
        static q15 up[200];
        start(0);
        param(JIM_LFO_PARAM_RATE, 25000);
        param(JIM_LFO_PARAM_DEPTH, sign ? 0 : Q15_MAX);
        for (uint32_t n = 0; n < 200u; n++) {
            q15 o = modulate(32);
            if (!sign) {
                up[n] = o;
            } else {
                CHECK(absolute(o + up[n]) <= 2);
            }
        }
    }
}

/* Retrigger "note": a note restarts the phase; "free": it doesn't. */
static void test_retrigger(void)
{
    for (int note = 0; note < 2; note++) {
        start(0);
        param(JIM_LFO_PARAM_DEPTH, Q15_MAX);
        param(JIM_LFO_PARAM_SHAPE, choice_value(JIM_LFO_SAW_UP, 6));
        param(JIM_LFO_PARAM_RETRIGGER, note ? Q15_MAX : 0);
        param(JIM_LFO_PARAM_RATE, 20000);
        for (uint32_t n = 0; n < 37u; n++) {
            modulate(32);
        }
        q15 before = modulate(0);
        jim_event on = { .type = JIM_EVENT_NOTE_ON, .note = 60, .velocity = 100 };
        jim_engine_lfo.handle_event(lfo_memory, &on);
        q15 after = modulate(0);
        if (note) {
            CHECK_EQ_I(after, 0); /* the saw's start */
            CHECK(before != 0);
        } else {
            CHECK_EQ_I(after, before);
        }
    }
}

/* However the host splits the frames, the same phase: periods of 32 against 7 + 25. */
static void test_split_invariance(void)
{
    static q15 whole[300];
    for (int split = 0; split < 2; split++) {
        start(0);
        param(JIM_LFO_PARAM_RATE, 30000);
        param(JIM_LFO_PARAM_SHAPE, choice_value(JIM_LFO_RANDOM, 6));
        param(JIM_LFO_PARAM_DEPTH, Q15_MAX);
        for (uint32_t n = 0; n < 300u; n++) {
            q15 o;
            if (split) {
                modulate(7);
                o = modulate(25);
                CHECK_EQ_I(o, whole[n]);
            } else {
                whole[n] = o = modulate(32);
            }
        }
    }
    /* random: a new held value each cycle; the 300 periods (0.22 s at 12 Hz) see two or three */
    uint32_t changes = 0;
    for (uint32_t n = 1; n < 300u; n++) {
        changes += whole[n] != whole[n - 1u];
    }
    CHECK(changes >= 2u && changes <= 3u);
}

/* Synced to a 120 BPM clock, a quarter-note cycle: the saw follows the clock's position in the beat, block by block. */
static void test_sync(void)
{
    start(&clock120);
    sync_to(4u); /* 1/4: 96 ticks */
    param(JIM_LFO_PARAM_SHAPE, choice_value(JIM_LFO_SAW_UP, 6));
    param(JIM_LFO_PARAM_DEPTH, Q15_MAX);
    uint64_t position = 0; /* the clock in ticks, Q32: frames x 65536 / frames_per_tick_q16 */
    for (uint32_t block = 0; block < 400u; block++) {
        clock120.tick = (uint32_t)(position >> 32);
        clock120.tick_fraction = (uint32_t)position;
        q15 first = 0;
        for (uint32_t period = 0; period < 16u; period++) { /* 512 frames, 32 at a time */
            q15 o = modulate(32);
            first = period == 0 ? o : first;
        }
        /* After the first period the saw is where the clock is, 32 frames into the block, in its beat. */
        uint64_t at = position + (((uint64_t)32u << 48) / clock120.frames_per_tick_q16);
        uint32_t in_beat = (uint32_t)(((at >> 16) % ((uint64_t)96u << 16)) * 65536u / ((uint64_t)96u << 16) >> 0);
        int32_t want = (int32_t)(int16_t)(uint16_t)in_beat; /* the beat's phase as the saw: 0 rising to the top */
        want = q31_to_q15(q15_mul_q31((q15)want, 32766));
        CHECK(absolute(first - want) < 64); /* within 0.2% of a cycle */
        position += ((uint64_t)512u << 48) / clock120.frames_per_tick_q16;
    }
}

/* Speed: endless, a hundredth of the range a detent, free; synced, a division a detent; save and load keep both. */
static void test_speed_kept(void)
{
    start(&clock120);
    char text[16];
    CHECK_EQ_I(jim_engine_lfo.show(lfo_memory, JIM_LFO_PARAM_SPEED, text, sizeof text) >= 0, 1);
    CHECK(text[0] == '0' && text[1] == '.'); /* about 0.9 Hz */
    jim_event turn = { .type = JIM_EVENT_TURN, .param = JIM_LFO_PARAM_SPEED, .value = 100 };
    jim_engine_lfo.handle_event(lfo_memory, &turn);
    CHECK_EQ_I(jim_engine_lfo.show(lfo_memory, JIM_LFO_PARAM_SPEED, text, sizeof text), 1000);
    CHECK(text[0] == '2' && text[1] == '0' && text[2] == 'h'); /* 20 Hz, the most */
    sync_to(7u);
    CHECK_EQ_I(jim_engine_lfo.show(lfo_memory, JIM_LFO_PARAM_SPEED, text, sizeof text), 1000);
    CHECK(text[0] == '1' && text[1] == '/' && text[2] == '3'); /* 1/32 */
    uint8_t saved[16];
    const uint32_t n = jim_engine_lfo.save(lfo_memory, saved, sizeof saved);
    CHECK(n > 0);
    start(&clock120);
    CHECK_EQ_I(jim_engine_lfo.load(lfo_memory, saved, n, jim_engine_lfo.state_version), 0);
    jim_engine_lfo.show(lfo_memory, JIM_LFO_PARAM_SPEED, text, sizeof text);
    CHECK(text[0] == '1' && text[1] == '/' && text[2] == '3');
    jim_event tap = { .type = JIM_EVENT_TAP, .param = JIM_LFO_TAP_SYNC }; /* free again: the rate kept */
    jim_engine_lfo.handle_event(lfo_memory, &tap);
    jim_engine_lfo.show(lfo_memory, JIM_LFO_PARAM_SPEED, text, sizeof text);
    CHECK(text[0] == '2' && text[1] == '0');
}

int main(void)
{
    test_print("test_lfo\n");
    RUN(test_descriptor);
    RUN(test_shapes);
    RUN(test_period);
    RUN(test_depth);
    RUN(test_retrigger);
    RUN(test_split_invariance);
    RUN(test_sync);
    RUN(test_speed_kept);
    return test_summary();
}
