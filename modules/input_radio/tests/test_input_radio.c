/*
 * The FM radio (modules/input_radio, E212): the platform's input passed through, bit for bit, whatever the blocks (in
 * place too), silence for none; it asks for its route at init and when its page is shown; gain turns ask for the
 * input's gain, 1 dB a detent, within -24..+40 dB; tuning and seeking ask the core, from where the receiver says it
 * is, within the band. Its page's words (show) follow the state. The input service is the test support's
 * (support/input_service.h): each request counted, the state following; the radio service is this test's own.
 */
#include "jim/engines/input_radio.h"
#include "jim/gfx.h"
#include "support/input_service.h"
#include "support/module_checks.h"
#include "support/test.h"

#define FRAMES 4096u
static q31 in_l[FRAMES], in_r[FRAMES], out_l[FRAMES], out_r[FRAMES];
static _Alignas(16) uint8_t state[1024];
static const jim_module *const m = &jim_engine_input_radio;

static uint32_t rng = 777u;
static q31 noise(void)
{
    rng = rng * 1664525u + 1013904223u;
    return (q31)rng;
}

/* The radio service (E243), the test's own: the band's limits as the core's, the rest the test's to set; a tune inside
 * the band and a seek are taken and counted, their last values kept. */
static jim_radio_status radio_status;
static unsigned tunes, seeks, deemphases;
static int32_t tuned, sought, deemphasis;
static int radio_tune(const jim_radio_service *radio, uint32_t freq)
{
    (void)radio;
    if (freq < 6400u || freq > 10800u) {
        return -1;
    }
    tunes++;
    tuned = (int32_t)freq;
    return 0;
}
static int radio_seek(const jim_radio_service *radio, int direction)
{
    (void)radio;
    if (!direction) {
        return -1;
    }
    seeks++;
    sought = direction > 0 ? 1 : -1;
    return 0;
}
static int radio_deemphasis(const jim_radio_service *radio, uint32_t us)
{
    (void)radio;
    if (us != 50u && us != 75u) {
        return -1;
    }
    deemphases++;
    deemphasis = (int32_t)us;
    return 0;
}
static const jim_radio_service radio_service = { &radio_status, radio_tune, radio_seek, radio_deemphasis };

static void radio_reset(void)
{
    radio_status = (jim_radio_status){ 0, 6400, 10800, 0, 0, 0, 75 }; /* 64 to 108 MHz, nothing tuned yet; 75 us */
    tunes = seeks = deemphases = 0;
    tuned = sought = deemphasis = 0;
}

static void put(void)
{
    jim_test_input_reset();
    radio_reset();
    for (unsigned i = 0; i < sizeof state; i++) {
        state[i] = 0;
    }
    CHECK(m->state_size <= sizeof state);
    jim_module_config config = { 0 };
    config.max_frames = 256u;
    config.input = &jim_test_input; /* the input service (E246) */
    config.radio = &radio_service; /* the radio service (E243) */
    m->init(state, &config);
}

/* Silence through the module for `ms`: time for its requests to land (it then follows the state again). */
static void settle(uint32_t ms)
{
    for (uint32_t done = 0; done < ms * 441u / 10u; done += 1024u) {
        m->process(state, 0, 0, out_l, out_r, 1024u);
    }
}

static void turn(uint8_t param, int detents)
{
    const jim_event e = { 0, JIM_EVENT_TURN, 0, 0, param, (q15)detents };
    m->handle_event(state, &e);
}

/* Bit for bit, in blocks of every size and in place; the golden hash is the input's own. */
static void test_pass_through(void)
{
    for (uint32_t i = 0; i < FRAMES; i++) {
        in_l[i] = noise();
        in_r[i] = noise();
    }
    const uint32_t want = test_hash_stereo(TEST_HASH_START, in_l, in_r, FRAMES);
    for (uint32_t block = 1; block <= 256u; block = block * 3u + 1u) {
        put();
        for (uint32_t at = 0; at < FRAMES; at += block) {
            const uint32_t n = FRAMES - at < block ? FRAMES - at : block;
            m->process(state, in_l + at, in_r + at, out_l + at, out_r + at, n);
        }
        CHECK_EQ_I(test_hash_stereo(TEST_HASH_START, out_l, out_r, FRAMES), want);
    }
    put(); /* in place */
    for (uint32_t i = 0; i < FRAMES; i++) {
        out_l[i] = in_l[i];
        out_r[i] = in_r[i];
    }
    m->process(state, out_l, out_r, out_l, out_r, FRAMES); /* in place: each frame read before written */
    CHECK_EQ_I(test_hash_stereo(TEST_HASH_START, out_l, out_r, FRAMES), want);
    CHECK(m->animating(state)); /* the scope holds sound */
    put(); /* no input: silence, and a still page */
    out_l[0] = out_r[0] = 5;
    m->process(state, 0, 0, out_l, out_r, 2048u);
    for (uint32_t i = 0; i < 2048u; i++) {
        CHECK_EQ_I(out_l[i], 0);
        CHECK_EQ_I(out_r[i], 0);
    }
    CHECK(!m->animating(state));
}

/* It asks for its route at init, and again when its page is shown. */
static void test_route(void)
{
    put();
    CHECK_EQ_I(jim_test_input_asked[JIM_TEST_INPUT_ROUTE], 1);
    CHECK_EQ_I(jim_test_input_last[JIM_TEST_INPUT_ROUTE], JIM_ROUTE_RADIO);
    CHECK_EQ_I(jim_test_input_status.route, JIM_ROUTE_RADIO);
    const jim_event shown = { 0, JIM_EVENT_SHOWN, 0, 0, 0, 1 }, gone = { 0, JIM_EVENT_SHOWN, 0, 0, 0, 0 };
    m->handle_event(state, &gone);
    CHECK_EQ_I(jim_test_input_asked[JIM_TEST_INPUT_ROUTE], 1);
    m->handle_event(state, &shown);
    CHECK_EQ_I(jim_test_input_asked[JIM_TEST_INPUT_ROUTE], 2);
}

/* Gain: 1 dB a detent from the state's, kept within -24..+40 dB; shown as the state has it. */
static void test_gain(void)
{
    put();
    char text[16];
    CHECK_EQ_I(m->show(state, JIM_INPUT_RADIO_GAIN, text, sizeof text), 375); /* 0 dB of -24..+40 */
    CHECK(jim_str_equal(text, "0 dB"));
    turn(JIM_INPUT_RADIO_GAIN, 3);
    CHECK_EQ_I(jim_test_input_status.gain_half_db, 6);
    m->show(state, JIM_INPUT_RADIO_GAIN, text, sizeof text);
    CHECK(jim_str_equal(text, "+3 dB"));
    settle(10); /* ours landed (a chunk saw the state hold it): the state's from now */
    jim_test_input_status.gain_half_db = -7; /* asked by someone else: from there */
    settle(10);
    turn(JIM_INPUT_RADIO_GAIN, -1);
    CHECK_EQ_I(jim_test_input_status.gain_half_db, -9);
    m->show(state, JIM_INPUT_RADIO_GAIN, text, sizeof text);
    CHECK(jim_str_equal(text, "-4.5 dB"));
    turn(JIM_INPUT_RADIO_GAIN, -100);
    CHECK_EQ_I(jim_test_input_status.gain_half_db, -48);
    turn(JIM_INPUT_RADIO_GAIN, 100);
    CHECK_EQ_I(jim_test_input_status.gain_half_db, 80);
    CHECK_EQ_I(m->show(state, JIM_INPUT_RADIO_GAIN, text, sizeof text), 1000);
}

static void test_descriptor(void)
{
    jim_test_descriptor(m, JIM_MODULE_INPUT, sizeof state);
    jim_test_named(m, JIM_INPUT_RADIO_TUNE, 3);
    jim_test_named(m, JIM_INPUT_RADIO_FINE, 1);
    CHECK(jim_str_equal(m->settings[0].name, "de-emphasis")); /* issue #66: its one setting */
    CHECK(m->settings[1].name == 0);
}

/* Issue #66: the de-emphasis setting shows the radio service's state and asks for a change; nothing without one. */
static void test_deemphasis(void)
{
    put();
    CHECK_EQ_I(m->setting(state, 0), 1); /* "75 us", the core's */
    CHECK(jim_str_equal(m->settings[0].choices[1], "75 us"));
    const jim_event to_50 = { 0, JIM_EVENT_SETTING, 0, 0, 0, 0 }, to_75 = { 0, JIM_EVENT_SETTING, 0, 0, 0, 1 };
    m->handle_event(state, &to_50);
    CHECK_EQ_I(deemphases, 1);
    CHECK_EQ_I(deemphasis, 50);
    CHECK_EQ_I(m->setting(state, 0), 1); /* asked: the state hasn't moved yet */
    radio_status.deemphasis = 50;        /* the core took it */
    CHECK_EQ_I(m->setting(state, 0), 0);
    CHECK(jim_str_equal(m->settings[0].choices[0], "50 us"));
    m->handle_event(state, &to_75);
    CHECK_EQ_I(deemphases, 2);
    CHECK_EQ_I(deemphasis, 75);
    const jim_event press = { 0, JIM_EVENT_SETTING_PRESS, 0, 0, 0, 0 }; /* not an action: ignored */
    m->handle_event(state, &press);
    CHECK_EQ_I(deemphases, 2);
    CHECK_EQ_I(tunes + seeks, 0);
    /* no receiver here: the chip's default shown, nothing asked */
    jim_module_config config = { 0 };
    config.max_frames = 256u;
    config.input = &jim_test_input;
    m->init(state, &config);
    CHECK_EQ_I(m->setting(state, 0), 1);
    m->handle_event(state, &to_50);
    CHECK_EQ_I(deemphases, 2);
}

/* Turns quicker than the state (an input service that only keeps the requests, as on the unit within a chunk): each
 * counts from the module's own last request. */
static void test_quick_turns(void)
{
    put();
    jim_test_input_lazy = 1;
    const unsigned before = jim_test_input_asked[JIM_TEST_INPUT_GAIN];
    turn(JIM_INPUT_RADIO_GAIN, 1);
    turn(JIM_INPUT_RADIO_GAIN, 1);
    CHECK_EQ_I(jim_test_input_asked[JIM_TEST_INPUT_GAIN] - before, 2);
    CHECK_EQ_I(jim_test_input_last[JIM_TEST_INPUT_GAIN], 4);
    turn(JIM_INPUT_RADIO_TUNE, 1);
    turn(JIM_INPUT_RADIO_TUNE, 1);
    CHECK_EQ_I(tunes, 2);
    CHECK_EQ_I(tuned, JIM_INPUT_RADIO_START + 20);
}

/* The radio: tuning from where the receiver says (or the start before it has), 100 kHz a detent, 10 kHz with shift;
 * the band's ends; a seek each way; the frequency in words. */
static void test_radio(void)
{
    put();
    char text[16];
    CHECK_EQ_I(m->show(state, JIM_INPUT_RADIO_TUNE, text, sizeof text), (8750 - 6400) * 1000 / 4400);
    CHECK(jim_str_equal(text, "87.50"));
    turn(JIM_INPUT_RADIO_TUNE, 2);
    CHECK_EQ_I(tunes, 1);
    CHECK_EQ_I(tuned, 8770);
    radio_status.freq = 9370; /* the receiver says */
    radio_status.rssi = 45;
    radio_status.snr = 24;
    settle(600); /* ours never landed: after half a second, the receiver's */
    m->show(state, JIM_INPUT_RADIO_TUNE, text, sizeof text);
    CHECK(jim_str_equal(text, "93.70"));
    turn(JIM_INPUT_RADIO_TUNE, 1);
    CHECK_EQ_I(tuned, 9380);
    turn(JIM_INPUT_RADIO_FINE, -3);
    CHECK_EQ_I(tuned, 9377);
    m->show(state, JIM_INPUT_RADIO_FINE, text, sizeof text);
    CHECK(jim_str_equal(text, "93.70")); /* what the receiver says, until it says otherwise */
    turn(JIM_INPUT_RADIO_TUNE, 500);
    CHECK_EQ_I(tuned, 10800);
    turn(JIM_INPUT_RADIO_TUNE, -1000);
    CHECK_EQ_I(tuned, 6400);
    radio_status.freq = 6405;
    m->show(state, JIM_INPUT_RADIO_TUNE, text, sizeof text);
    CHECK(jim_str_equal(text, "64.05"));
    turn(JIM_INPUT_RADIO_SEEK, 2);
    CHECK_EQ_I(seeks, 1);
    CHECK_EQ_I(sought, 1);
    turn(JIM_INPUT_RADIO_SEEK, -1);
    CHECK_EQ_I(seeks, 2);
    CHECK_EQ_I(sought, -1);
    m->show(state, JIM_INPUT_RADIO_SEEK, text, sizeof text);
    CHECK(jim_str_equal(text, "turn")); /* not busy */
    radio_status.busy = 1;
    m->show(state, JIM_INPUT_RADIO_SEEK, text, sizeof text);
    CHECK(jim_str_equal(text, "seeking"));
    /* the band is the service's to say: a narrower one is kept to */
    put();
    radio_status.freq_min = 8750;
    radio_status.freq_max = 8800;
    turn(JIM_INPUT_RADIO_TUNE, 3);
    CHECK_EQ_I(tunes, 1);
    CHECK_EQ_I(tuned, 8780);
    turn(JIM_INPUT_RADIO_TUNE, 3);
    CHECK_EQ_I(tuned, 8800);
    /* without the service (no receiver here, or the capability not declared): nothing asked, a still page */
    radio_reset();
    jim_module_config none = { 0 };
    m->init(state, &none);
    turn(JIM_INPUT_RADIO_TUNE, 3);
    turn(JIM_INPUT_RADIO_SEEK, 1);
    CHECK_EQ_I(tunes, 0);
    CHECK_EQ_I(seeks, 0);
    m->show(state, JIM_INPUT_RADIO_TUNE, text, sizeof text);
    CHECK(jim_str_equal(text, "87.50"));
    m->show(state, JIM_INPUT_RADIO_SEEK, text, sizeof text);
    CHECK(jim_str_equal(text, "turn"));
}

int main(void)
{
    RUN(test_descriptor);
    RUN(test_pass_through);
    RUN(test_route);
    RUN(test_gain);
    RUN(test_quick_turns);
    RUN(test_radio);
    RUN(test_deemphasis);
    return test_summary();
}
