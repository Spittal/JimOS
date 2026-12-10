/*
 * swell's tests (docs/modules.md, "Testing"): an expression with its own envelope, against an expression as a host
 * without the core keeps it (jim/expression_host.h, the four settings the module's own). The curve it asks for is
 * one the voices can play; played (jim/dsp/curve.h, as every instrument's voices do), the level is nothing through
 * the delay, rises to full, falls to a quarter and comes back while the key is held, and ends after the release.
 * The same on the Mac and in the Blackfin simulator.
 */
#include "jim/engines/swell.h"

#include "jim/dsp/curve.h"
#include "jim/expression_host.h"
#include "support/test.h"

static uint64_t state[32];
static jim_expression_host style;

static void fresh(void)
{
    for (unsigned i = 0; i < sizeof state / sizeof state[0]; i++) {
        state[i] = 0;
    }
    CHECK(jim_engine_swell.state_size <= sizeof state);
    jim_expression_host_init(&style, 0);
    style.own = 1; /* the first four settings are the module's: the host makes no curve from them */
    const jim_module_config config = { .max_frames = 64, .expression = &style.service };
    jim_engine_swell.init(state, &config);
}

static void set(uint32_t setting, int percent)
{
    jim_expression_host_set(&style, setting, percent * Q15_MAX / 100);
}

static void turn(uint8_t setting, int detents)
{
    const jim_event e = { .type = JIM_EVENT_TURN, .param = setting, .value = (q15)detents };
    jim_engine_swell.handle_event(state, &e);
}

static void test_descriptor(void)
{
    const jim_module *m = &jim_engine_swell;
    CHECK_EQ_I(m->kind, JIM_MODULE_SYNTH_EXPRESSION);
    CHECK(m->process == 0 && m->draw == 0);
    CHECK_EQ_I(m->endless, 0xFu);
    CHECK(m->params[SWELL_RELEASE].name != 0 && m->params[SWELL_RELEASE + 1].name == 0);
}

/* The curve arrives a main-loop pass after the module starts, and again after a change; nothing is asked when
 * nothing changed. */
static void test_asks(void)
{
    fresh();
    CHECK_EQ_I(style.curves_set, 0);
    jim_engine_swell.background(state);
    CHECK_EQ_I(style.curves_set, 1);
    CHECK_EQ_I(style.refused, 0);
    CHECK(jim_curve_ok(&style.curve));
    CHECK_EQ_I(style.curve.held, 4);
    CHECK_EQ_I(style.curve.released, 1);
    CHECK_EQ_I(style.curve.loop, 3);
    CHECK_EQ_I(style.curve.segment[0].kind, JIM_CURVE_HOLD);
    CHECK_EQ_I(style.curve.segment[1].kind, JIM_CURVE_EASE);
    CHECK_EQ_I(style.curve.segment[4].kind, JIM_CURVE_FALL);
    for (int pass = 0; pass < 4; pass++) {
        jim_engine_swell.background(state);
    }
    CHECK_EQ_I(style.curves_set, 1);
    /* a turn asks for the setting, a detent a step of the grid of 101; the curve follows on the next pass */
    const q15 before = style.state.setting[SWELL_RISE];
    const q31 rate = style.curve.segment[1].rate;
    turn(SWELL_RISE, -10);
    CHECK(style.state.setting[SWELL_RISE] < before);
    jim_engine_swell.background(state);
    CHECK_EQ_I(style.curves_set, 2);
    CHECK(style.curve.segment[1].rate < rate); /* a shorter rise: a smaller factor */
    jim_engine_swell.background(state);
    CHECK_EQ_I(style.curves_set, 2);
    /* a sound loaded changes the settings as a request does: the curve follows */
    set(SWELL_DELAY, 0);
    jim_engine_swell.background(state);
    CHECK_EQ_I(style.curves_set, 3);
    CHECK_EQ_I(style.curve.segment[0].rate, 1); /* a HOLD is at least a tick */
    /* a setting that is not one of its four is nothing to it */
    const uint32_t serial = style.state.serial;
    turn(4, 1);
    CHECK_EQ_I(style.state.serial, serial);
}

/* The curve played: delay 100 ms, rise and pulse 50 ms, release 20 ms. */
static void test_plays(void)
{
    fresh();
    set(SWELL_DELAY, 10);
    set(SWELL_RISE, 30);
    set(SWELL_PULSE, 30);
    set(SWELL_RELEASE, 18);
    jim_engine_swell.background(state);
    CHECK(jim_curve_ok(&style.curve));
    static jim_curve_play play;
    jim_curve_play_set(&play, &style.curve);
    jim_curve_at at = { 0 };
    jim_curve_gate_on(&at, JIM_CURVE_SPEED_ONE);
    /* the delay: 100 ms is 137 ticks of nothing */
    const uint32_t delay = (uint32_t)style.curve.segment[0].rate;
    CHECK(delay >= 136u && delay <= 138u);
    for (uint32_t t = 0; t < delay; t++) {
        jim_curve_play_tick(&play);
        CHECK_EQ_I(jim_curve_tick(&at, &play), 0);
    }
    /* then the rise to full, and the pulse: down to a quarter and back to full, twice over while the key is held */
    q31 last = 0;
    uint32_t ticks = 0;
    for (; ticks < 2000u && last != Q31_MAX; ticks++) {
        const q31 level = jim_curve_tick(&at, &play);
        CHECK(level >= last); /* a rise never falls */
        last = level;
    }
    CHECK_EQ_I(last, Q31_MAX);
    CHECK(ticks > 20u && ticks < 400u);
    for (int round = 0; round < 2; round++) {
        for (ticks = 0; ticks < 2000u && last != Q31_MAX / 4; ticks++) {
            const q31 level = jim_curve_tick(&at, &play);
            CHECK(level <= last);
            last = level;
        }
        CHECK_EQ_I(last, Q31_MAX / 4);
        for (ticks = 0; ticks < 2000u && last != Q31_MAX; ticks++) {
            const q31 level = jim_curve_tick(&at, &play);
            CHECK(level >= last);
            last = level;
        }
        CHECK_EQ_I(last, Q31_MAX);
    }
    CHECK(!jim_curve_silent(&at));
    /* released, from wherever it is: down to nothing, and the voice ends */
    (void)jim_curve_tick(&at, &play);
    jim_curve_gate_off(&at, &play);
    last = at.level;
    for (ticks = 0; ticks < 2000u && !jim_curve_silent(&at); ticks++) {
        const q31 level = jim_curve_tick(&at, &play);
        CHECK(level <= last);
        last = level;
    }
    CHECK(jim_curve_silent(&at));
    CHECK_EQ_I(last, 0);
    /* released during the delay: silent at once (nothing was sounding) */
    jim_curve_gate_on(&at, JIM_CURVE_SPEED_ONE);
    (void)jim_curve_tick(&at, &play);
    jim_curve_gate_off(&at, &play);
    (void)jim_curve_tick(&at, &play);
    CHECK(jim_curve_silent(&at));
}

/* Its blocks' words, and a host that gives no expression. */
static void test_words(void)
{
    fresh();
    char text[16];
    set(SWELL_DELAY, 50);
    CHECK_EQ_I(jim_engine_swell.show(state, SWELL_DELAY, text, sizeof text), 499);
    CHECK(text[0] == '5' && text[1] == '0' && text[2] == '0' && text[3] == ' ' && text[4] == 'm');
    set(SWELL_RELEASE, 100);
    CHECK_EQ_I(jim_engine_swell.show(state, SWELL_RELEASE, text, sizeof text), 1000);
    CHECK(text[0] == '1' && text[1] == '0' && text[2] == '.' && text[3] == '0' && text[4] == ' ' && text[5] == 's');
    CHECK_EQ_I(jim_engine_swell.show(state, 4, text, sizeof text), -2);
    const jim_module_config none = { .max_frames = 64 };
    jim_engine_swell.init(state, &none);
    turn(SWELL_DELAY, 1);
    jim_engine_swell.background(state);
    CHECK_EQ_I(jim_engine_swell.show(state, SWELL_DELAY, text, sizeof text), -2);
}

/* The two curves docs/modules.md writes out ("The envelope's curve"), as written there: both are curves the voices
 * can play, and the first is the classic shape. */
static void test_documented(void)
{
    jim_curve c = { .held = 2, .released = 1 };
    c.segment[0] = (jim_curve_segment){ Q31_MAX, jim_curve_line_step(10000), JIM_CURVE_LINE, { 0 } };
    c.segment[1] = (jim_curve_segment){ Q31_MAX / 10 * 6, jim_curve_fall_factor(300000), JIM_CURVE_FALL, { 0 } };
    c.segment[2] = (jim_curve_segment){ 0, jim_curve_fall_factor(500000), JIM_CURVE_FALL, { 0 } };
    CHECK(jim_curve_ok(&c));
    /* the attack: full on the 13th tick (10 ms is 13.8 of them), then the fall to 60 % and the wait there */
    static jim_curve_play play;
    jim_curve_play_set(&play, &c);
    jim_curve_at at = { 0 };
    jim_curve_gate_on(&at, JIM_CURVE_SPEED_ONE);
    uint32_t ticks = 0;
    while (ticks < 100u && jim_curve_tick(&at, &play) != Q31_MAX) {
        ticks++;
    }
    CHECK_EQ_I(ticks, 12);
    for (ticks = 0; ticks < 2000u; ticks++) {
        (void)jim_curve_tick(&at, &play);
    }
    CHECK_EQ_I(at.level, Q31_MAX / 10 * 6);

    const q31 pulse = jim_curve_fall_factor(150000);
    c = (jim_curve){ .held = 4, .released = 1, .loop = 3 };
    c.segment[0] = (jim_curve_segment){ 0, jim_curve_hold_ticks(200000), JIM_CURVE_HOLD, { 0 } };
    c.segment[1] = (jim_curve_segment){ Q31_MAX, jim_curve_fall_factor(400000), JIM_CURVE_EASE, { 0 } };
    c.segment[2] = (jim_curve_segment){ Q31_MAX / 4, pulse, JIM_CURVE_EASE, { 0 } };
    c.segment[3] = (jim_curve_segment){ Q31_MAX, pulse, JIM_CURVE_EASE, { 0 } };
    c.segment[4] = (jim_curve_segment){ 0, jim_curve_fall_factor(800000), JIM_CURVE_FALL, { 0 } };
    CHECK(jim_curve_ok(&c));
    /* what the format refuses: a wait on a HOLD, a last target that isn't nothing, too many segments */
    jim_curve bad = c;
    bad.loop = 0;
    bad.held = 1;
    bad.released = 4;
    CHECK(!jim_curve_ok(&bad));
    bad = c;
    bad.segment[4].target = 1;
    CHECK(!jim_curve_ok(&bad));
    bad = c;
    bad.released = 5;
    CHECK(!jim_curve_ok(&bad));
}

int main(void)
{
    test_print("test_swell\n");
    RUN(test_documented);
    RUN(test_descriptor);
    RUN(test_asks);
    RUN(test_plays);
    RUN(test_words);
    return test_summary();
}
