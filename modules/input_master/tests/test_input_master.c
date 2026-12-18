/*
 * The master (modules/input_master, issue #84): what it is handed passed through, bit for bit, whatever the blocks (in
 * place too), silence for none; it asks for the master's route at init and when its page is shown. The input service
 * is the test support's (support/input_service.h): each request counted, the state following.
 */
#include "jim/engines/input_master.h"
#include "support/input_service.h"
#include "support/module_checks.h"
#include "support/test.h"

#define FRAMES 4096u
static q31 in_l[FRAMES], in_r[FRAMES], out_l[FRAMES], out_r[FRAMES];
static _Alignas(16) uint8_t state[1024];
static const jim_module *const m = &jim_engine_input_master;

static uint32_t rng = 777u;
static q31 noise(void)
{
    rng = rng * 1664525u + 1013904223u;
    return (q31)rng;
}

static void put(void)
{
    jim_test_input_reset();
    for (unsigned i = 0; i < sizeof state; i++) {
        state[i] = 0;
    }
    CHECK(m->state_size <= sizeof state);
    jim_module_config config = { 0 };
    config.max_frames = 256u;
    config.input = &jim_test_input;
    m->init(state, &config);
}

/* Bit for bit, in blocks of every size and in place. */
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
    put();
    for (uint32_t i = 0; i < FRAMES; i++) {
        out_l[i] = in_l[i];
        out_r[i] = in_r[i];
    }
    m->process(state, out_l, out_r, out_l, out_r, FRAMES);
    CHECK_EQ_I(test_hash_stereo(TEST_HASH_START, out_l, out_r, FRAMES), want);
    CHECK(m->animating(state));
    put(); /* nothing handed over: silence, and a still page */
    out_l[0] = out_r[0] = 5;
    m->process(state, 0, 0, out_l, out_r, 2048u);
    for (uint32_t i = 0; i < 2048u; i++) {
        CHECK_EQ_I(out_l[i], 0);
        CHECK_EQ_I(out_r[i], 0);
    }
    CHECK(!m->animating(state));
}

/* It asks for the master at init, and again when its page is shown. */
static void test_route(void)
{
    put();
    CHECK_EQ_I(jim_test_input_asked[JIM_TEST_INPUT_ROUTE], 1);
    CHECK_EQ_I(jim_test_input_last[JIM_TEST_INPUT_ROUTE], JIM_ROUTE_MASTER);
    CHECK_EQ_I(jim_test_input_status.route, JIM_ROUTE_MASTER);
    const jim_event shown = { 0, JIM_EVENT_SHOWN, 0, 0, 0, 1 }, gone = { 0, JIM_EVENT_SHOWN, 0, 0, 0, 0 };
    m->handle_event(state, &gone);
    CHECK_EQ_I(jim_test_input_asked[JIM_TEST_INPUT_ROUTE], 1);
    m->handle_event(state, &shown);
    CHECK_EQ_I(jim_test_input_asked[JIM_TEST_INPUT_ROUTE], 2);
}

static void test_descriptor(void)
{
    jim_test_descriptor(m, JIM_MODULE_INPUT, sizeof state);
}

int main(void)
{
    RUN(test_descriptor);
    RUN(test_pass_through);
    RUN(test_route);
    return test_summary();
}
