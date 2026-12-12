/*
 * An input service (ADR 0020, E246) for a test that calls its module itself: the state is the test's to set, and each
 * request is checked as the core checks it (a route outside JIM_ROUTE_*, a negative sample id: refused), counted, its
 * last value kept, and lands in the state at once: the route, the gain kept within -48..+80 half dB, monitoring. With
 * jim_test_input_lazy set the requests are only counted and the state stays (as on the unit within a chunk: the core
 * decides before the next). Someone else's request is the test writing the state.
 *
 *     jim_test_input_reset();
 *     const jim_module_config config = { .max_frames = 64, .input = &jim_test_input };
 *     jim_engine_hum.init(state, &config);
 *     CHECK_EQ_I(jim_test_input_asked[JIM_TEST_INPUT_ROUTE], 1);
 *     CHECK_EQ_I(jim_test_input_status.route, JIM_ROUTE_LINE);
 */
#ifndef JIM_TEST_INPUT_SERVICE_H
#define JIM_TEST_INPUT_SERVICE_H

#include "jim/module.h"

enum { JIM_TEST_INPUT_ROUTE, JIM_TEST_INPUT_GAIN, JIM_TEST_INPUT_MONITOR, JIM_TEST_INPUT_TAKE, JIM_TEST_INPUT_ASKS };

static jim_input_status jim_test_input_status;
static unsigned jim_test_input_asked[JIM_TEST_INPUT_ASKS]; /* requests taken since jim_test_input_reset */
static int32_t jim_test_input_last[JIM_TEST_INPUT_ASKS];   /* each kind's last value */
static int jim_test_input_lazy;                            /* the state doesn't follow the requests */

static inline int jim_test_input_ask(unsigned what, int32_t value)
{
    jim_test_input_asked[what]++;
    jim_test_input_last[what] = value;
    return 0;
}
static inline int jim_test_input_route(const jim_input_service *input, uint32_t route)
{
    (void)input;
    if (route >= JIM_ROUTES) {
        return -1;
    }
    if (!jim_test_input_lazy) {
        jim_test_input_status.route = (uint8_t)route;
    }
    return jim_test_input_ask(JIM_TEST_INPUT_ROUTE, (int32_t)route);
}
static inline int jim_test_input_gain(const jim_input_service *input, int32_t half_db)
{
    (void)input;
    if (!jim_test_input_lazy) {
        jim_test_input_status.gain_half_db = (int16_t)(half_db < -48 ? -48 : half_db > 80 ? 80 : half_db);
    }
    return jim_test_input_ask(JIM_TEST_INPUT_GAIN, half_db);
}
static inline int jim_test_input_monitor(const jim_input_service *input, int on)
{
    (void)input;
    if (!jim_test_input_lazy) {
        jim_test_input_status.monitor = on != 0;
    }
    return jim_test_input_ask(JIM_TEST_INPUT_MONITOR, on != 0);
}
static inline int jim_test_input_take(const jim_input_service *input, int32_t id)
{
    (void)input;
    return id >= 0 ? jim_test_input_ask(JIM_TEST_INPUT_TAKE, id) : -1;
}
static const jim_input_service jim_test_input = { &jim_test_input_status, jim_test_input_route, jim_test_input_gain,
                                                  jim_test_input_monitor, jim_test_input_take };

/* The state as the core starts it (nothing heard, 0 dB), nothing asked, the state following. */
static inline void jim_test_input_reset(void)
{
    jim_test_input_status = (jim_input_status){ 0 };
    for (unsigned i = 0; i < JIM_TEST_INPUT_ASKS; i++) {
        jim_test_input_asked[i] = 0;
        jim_test_input_last[i] = 0;
    }
    jim_test_input_lazy = 0;
}

#endif
