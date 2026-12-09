/*
 * The input modules (E212): the mic, the line in, the USB in and the FM radio pass the platform's input through,
 * bit for bit, whatever the blocks (in place too), silence for none; each asks for its route at init and when its page
 * is shown; gain turns ask for the input's gain, 1 dB a detent, within -24..+40 dB; the radio's tuning and seeking ask
 * the core, from where the receiver says it is, within the band. Their pages' words (show) follow the state.
 */
#include "jim/engines/input_line.h"
#include "jim/engines/input_mic.h"
#include "jim/engines/input_radio.h"
#include "jim/engines/input_usb.h"
#include "jim/gfx.h"
#include "support/state_host.h"
#include "support/test.h"

#define FRAMES 4096u
static q31 in_l[FRAMES], in_r[FRAMES], out_l[FRAMES], out_r[FRAMES];
static _Alignas(16) uint8_t state[1024];

static const jim_module *const inputs[] = { &jim_engine_input_mic, &jim_engine_input_line, &jim_engine_input_usb,
                                            &jim_engine_input_radio };
static const uint8_t routes[] = { JIM_ROUTE_MIC, JIM_ROUTE_LINE, JIM_ROUTE_USB, JIM_ROUTE_RADIO };
static const uint8_t gains[] = { JIM_INPUT_MIC_GAIN, JIM_INPUT_LINE_GAIN, JIM_INPUT_USB_GAIN, JIM_INPUT_RADIO_GAIN };

static uint32_t rng = 777u;
static q31 noise(void)
{
    rng = rng * 1664525u + 1013904223u;
    return (q31)rng;
}

static void put(const jim_module *m)
{
    host_reset(0, 0, 0);
    for (unsigned i = 0; i < sizeof state; i++) {
        state[i] = 0;
    }
    CHECK(m->state_size <= sizeof state);
    jim_module_config config = { 0 };
    config.max_frames = 256u;
    config.state = &host_state;
    config.post = host_post;
    config.input = &host_input; /* the input service (E246) */
    config.radio = &host_radio; /* the radio service (E243): the radio module's; the others ignore it */
    m->init(state, &config);
}

/* Silence through the module for `ms`: time for its requests to land (it then follows the state again). */
static void settle(const jim_module *m, uint32_t ms)
{
    for (uint32_t done = 0; done < ms * 441u / 10u; done += 1024u) {
        m->process(state, 0, 0, out_l, out_r, 1024u);
    }
}

static void turn(const jim_module *m, uint8_t param, int detents)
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
    for (unsigned k = 0; k < sizeof inputs / sizeof inputs[0]; k++) {
        const jim_module *m = inputs[k];
        for (uint32_t block = 1; block <= 256u; block = block * 3u + 1u) {
            put(m);
            for (uint32_t at = 0; at < FRAMES; at += block) {
                const uint32_t n = FRAMES - at < block ? FRAMES - at : block;
                m->process(state, in_l + at, in_r + at, out_l + at, out_r + at, n);
            }
            CHECK_EQ_I(test_hash_stereo(TEST_HASH_START, out_l, out_r, FRAMES), want);
        }
        put(m); /* in place */
        for (uint32_t i = 0; i < FRAMES; i++) {
            out_l[i] = in_l[i];
            out_r[i] = in_r[i];
        }
        m->process(state, out_l, out_r, out_l, out_r, FRAMES); /* in place: each frame read before written */
        CHECK_EQ_I(test_hash_stereo(TEST_HASH_START, out_l, out_r, FRAMES), want);
        CHECK(m->animating(state)); /* the scope holds sound */
        put(m); /* no input: silence, and a still page */
        out_l[0] = out_r[0] = 5;
        m->process(state, 0, 0, out_l, out_r, 2048u);
        for (uint32_t i = 0; i < 2048u; i++) {
            CHECK_EQ_I(out_l[i], 0);
            CHECK_EQ_I(out_r[i], 0);
        }
        CHECK(!m->animating(state));
    }
}

/* Each asks for its route at init, and again when its page is shown. */
static void test_routes(void)
{
    for (unsigned k = 0; k < sizeof inputs / sizeof inputs[0]; k++) {
        put(inputs[k]);
        int32_t route = -1;
        CHECK_EQ_I(host_posted(JIM_ACTION_HOST_INPUT_ROUTE, &route), 1);
        CHECK_EQ_I(route, routes[k]);
        CHECK_EQ_I(host_input_status.route, routes[k]);
        const jim_event shown = { 0, JIM_EVENT_SHOWN, 0, 0, 0, 1 }, gone = { 0, JIM_EVENT_SHOWN, 0, 0, 0, 0 };
        inputs[k]->handle_event(state, &gone);
        CHECK_EQ_I(host_posted(JIM_ACTION_HOST_INPUT_ROUTE, 0), 1);
        inputs[k]->handle_event(state, &shown);
        CHECK_EQ_I(host_posted(JIM_ACTION_HOST_INPUT_ROUTE, 0), 2);
    }
    CHECK(jim_engine_input_line.flags & JIM_FLAG_INPUT_JACK); /* the line in's role: the jack's */
    CHECK(!(jim_engine_input_mic.flags & JIM_FLAG_INPUT_JACK));
}

/* Gain: 1 dB a detent from the state's, kept within -24..+40 dB; shown as the state has it. */
static void test_gain(void)
{
    for (unsigned k = 0; k < sizeof inputs / sizeof inputs[0]; k++) {
        const jim_module *m = inputs[k];
        put(m);
        char text[16];
        CHECK_EQ_I(m->show(state, gains[k], text, sizeof text), 375); /* 0 dB of -24..+40 */
        CHECK(jim_str_equal(text, "0 dB"));
        turn(m, gains[k], 3);
        CHECK_EQ_I(host_input_status.gain_half_db, 6);
        m->show(state, gains[k], text, sizeof text);
        CHECK(jim_str_equal(text, "+3 dB"));
        settle(m, 10); /* ours landed (a chunk saw the state hold it): the state's from now */
        const jim_action other = { JIM_ACTION_HOST_INPUT_GAIN, 0, 0, -7 }; /* asked by someone else: from there */
        host_post(0, &other);
        settle(m, 10);
        turn(m, gains[k], -1);
        CHECK_EQ_I(host_input_status.gain_half_db, -9);
        m->show(state, gains[k], text, sizeof text);
        CHECK(jim_str_equal(text, "-4.5 dB"));
        turn(m, gains[k], -100);
        CHECK_EQ_I(host_input_status.gain_half_db, -48);
        turn(m, gains[k], 100);
        CHECK_EQ_I(host_input_status.gain_half_db, 80);
        CHECK_EQ_I(m->show(state, gains[k], text, sizeof text), 1000);
    }
}

/* An input service that only keeps the requests (the state not caught up yet, as on the unit within a chunk). */
static int lazy_gain(const jim_input_service *input, int32_t half_db)
{
    (void)input;
    return host_log_request(JIM_ACTION_HOST_INPUT_GAIN, half_db);
}
static const jim_input_service lazy_input = { &host_input_status, host_input_set_route, lazy_gain,
                                              host_input_set_monitor, host_input_take_sample };

/* Turns quicker than the state: each counts from the module's own last request. */
static void test_quick_turns(void)
{
    host_reset(0, 0, 0);
    jim_module_config config = { 0 };
    config.input = &lazy_input;
    config.radio = &host_radio;
    jim_engine_input_radio.init(state, &config);
    int32_t v = 0;
    turn(&jim_engine_input_radio, JIM_INPUT_RADIO_GAIN, 1);
    turn(&jim_engine_input_radio, JIM_INPUT_RADIO_GAIN, 1);
    CHECK_EQ_I(host_posted(JIM_ACTION_HOST_INPUT_GAIN, &v), 2);
    CHECK_EQ_I(v, 4);
    turn(&jim_engine_input_radio, JIM_INPUT_RADIO_TUNE, 1);
    turn(&jim_engine_input_radio, JIM_INPUT_RADIO_TUNE, 1);
    CHECK_EQ_I(host_posted(JIM_ACTION_HOST_RADIO_TUNE, &v), 2);
    CHECK_EQ_I(v, JIM_INPUT_RADIO_START + 20);
}

/* The radio: tuning from where the receiver says (or the start before it has), 100 kHz a detent, 10 kHz with shift;
 * the band's ends; a seek each way; the frequency in words. */
static void test_radio(void)
{
    const jim_module *m = &jim_engine_input_radio;
    put(m);
    int32_t v = 0;
    char text[16];
    CHECK_EQ_I(m->show(state, JIM_INPUT_RADIO_TUNE, text, sizeof text), (8750 - 6400) * 1000 / 4400);
    CHECK(jim_str_equal(text, "87.50"));
    turn(m, JIM_INPUT_RADIO_TUNE, 2);
    CHECK_EQ_I(host_posted(JIM_ACTION_HOST_RADIO_TUNE, &v), 1);
    CHECK_EQ_I(v, 8770);
    host_radio_status.freq = 9370; /* the receiver says */
    host_radio_status.rssi = 45;
    host_radio_status.snr = 24;
    settle(m, 600); /* ours never landed: after half a second, the receiver's */
    m->show(state, JIM_INPUT_RADIO_TUNE, text, sizeof text);
    CHECK(jim_str_equal(text, "93.70"));
    turn(m, JIM_INPUT_RADIO_TUNE, 1);
    host_posted(JIM_ACTION_HOST_RADIO_TUNE, &v);
    CHECK_EQ_I(v, 9380);
    turn(m, JIM_INPUT_RADIO_FINE, -3);
    host_posted(JIM_ACTION_HOST_RADIO_TUNE, &v);
    CHECK_EQ_I(v, 9377);
    m->show(state, JIM_INPUT_RADIO_FINE, text, sizeof text);
    CHECK(jim_str_equal(text, "93.70")); /* what the receiver says, until it says otherwise */
    turn(m, JIM_INPUT_RADIO_TUNE, 500);
    host_posted(JIM_ACTION_HOST_RADIO_TUNE, &v);
    CHECK_EQ_I(v, 10800);
    turn(m, JIM_INPUT_RADIO_TUNE, -1000);
    host_posted(JIM_ACTION_HOST_RADIO_TUNE, &v);
    CHECK_EQ_I(v, 6400);
    host_radio_status.freq = 6405;
    m->show(state, JIM_INPUT_RADIO_TUNE, text, sizeof text);
    CHECK(jim_str_equal(text, "64.05"));
    turn(m, JIM_INPUT_RADIO_SEEK, 2);
    CHECK_EQ_I(host_posted(JIM_ACTION_HOST_RADIO_SEEK, &v), 1);
    CHECK_EQ_I(v, 1);
    turn(m, JIM_INPUT_RADIO_SEEK, -1);
    CHECK_EQ_I(host_posted(JIM_ACTION_HOST_RADIO_SEEK, &v), 2);
    CHECK_EQ_I(v, -1);
    m->show(state, JIM_INPUT_RADIO_SEEK, text, sizeof text);
    CHECK(jim_str_equal(text, "turn")); /* not busy */
    host_radio_status.busy = 1;
    m->show(state, JIM_INPUT_RADIO_SEEK, text, sizeof text);
    CHECK(jim_str_equal(text, "seeking"));
    /* the band is the service's to say: a narrower one is kept to */
    put(m);
    host_radio_status.freq_min = 8750;
    host_radio_status.freq_max = 8800;
    turn(m, JIM_INPUT_RADIO_TUNE, 3);
    CHECK_EQ_I(host_posted(JIM_ACTION_HOST_RADIO_TUNE, &v), 1);
    CHECK_EQ_I(v, 8780);
    turn(m, JIM_INPUT_RADIO_TUNE, 3);
    host_posted(JIM_ACTION_HOST_RADIO_TUNE, &v);
    CHECK_EQ_I(v, 8800);
    /* without the service (no receiver here, or the capability not declared): nothing asked, a still page */
    host_reset(0, 0, 0);
    jim_module_config none = { 0 };
    none.state = &host_state;
    none.post = host_post;
    m->init(state, &none);
    turn(m, JIM_INPUT_RADIO_TUNE, 3);
    turn(m, JIM_INPUT_RADIO_SEEK, 1);
    CHECK_EQ_I(host_posted(JIM_ACTION_HOST_RADIO_TUNE, 0), 0);
    CHECK_EQ_I(host_posted(JIM_ACTION_HOST_RADIO_SEEK, 0), 0);
    m->show(state, JIM_INPUT_RADIO_TUNE, text, sizeof text);
    CHECK(jim_str_equal(text, "87.50"));
    m->show(state, JIM_INPUT_RADIO_SEEK, text, sizeof text);
    CHECK(jim_str_equal(text, "turn"));
}

int main(void)
{
    RUN(test_pass_through);
    RUN(test_routes);
    RUN(test_gain);
    RUN(test_quick_turns);
    RUN(test_radio);
    return test_summary();
}
