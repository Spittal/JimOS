/* The drum channel's expression page (modules/drumstyle), with an expression as a host without the core keeps it
 * (jim/expression_host.h): what the page records for the state's values, and its turns asked of the service, a
 * detent a step of the grid of 101. */
#include "jim/engines/drumstyle.h"

#include "jim/dsp/drum_env.h"
#include "jim/gfx.h"
#include "jim/expression_host.h"
#include "jim/ui.h"
#include "support/test.h"

static jim_rgb565 pixels[320 * 160];
static const jim_canvas screen = { pixels, 320, 160, 320, 0, 0, 0 };
static uint64_t state[8];
static jim_expression_host style;

static void fresh(void)
{
    for (unsigned i = 0; i < sizeof state / sizeof state[0]; i++) {
        state[i] = 0;
    }
    CHECK(jim_engine_drumstyle.state_size <= sizeof state);
    jim_expression_host_init(&style, 1);
    jim_module_config config = { .max_frames = 64, .expression = &style.service };
    jim_engine_drumstyle.init(state, &config);
    jim_ui_set_safe((jim_rect){ 0, 0, 320, 160 });
}

static void turn(uint8_t setting, int detents)
{
    const jim_event e = { .type = JIM_EVENT_TURN, .param = setting, .value = (q15)detents };
    jim_engine_drumstyle.handle_event(state, &e);
}

static const char *recorded(const char *name)
{
    jim_ui_begin();
    jim_engine_drumstyle.visual(state, &screen, 6, 2, 314, 66);
    const jim_ui_item *item = jim_ui_find(name);
    return item ? item->value : "(none)";
}

static void test_descriptor(void)
{
    const jim_module *m = &jim_engine_drumstyle;
    CHECK_EQ_I(m->kind, JIM_MODULE_DRUM_EXPRESSION);
    CHECK(m->process == 0);
    CHECK_EQ_I(m->endless, 0xFu);
    for (unsigned s = 0; s < JIM_DRUM_ENV_SETTINGS; s++) {
        CHECK(m->params[s].name != 0);
    }
    CHECK(m->params[JIM_DRUM_ENV_SETTINGS].name == 0);
}

static void test_draw(void)
{
    fresh();
    jim_fill(&screen, 0, 0, 320, 160, JIM_BLACK);
    CHECK(jim_str_equal(recorded("drumenv.page"), "dynamic envelope"));
    CHECK(jim_str_equal(recorded("drumenv.attack"), "100%"));
    CHECK(jim_str_equal(recorded("drumenv.middle"), "100%"));
    CHECK(jim_str_equal(recorded("drumenv.release"), "100%"));
    CHECK(jim_str_equal(recorded("drumenv.region"), "33-67%"));
    jim_expression_host_set(&style, JIM_DRUM_ENV_ATTACK, (q15)(20 * Q15_MAX / 100));
    jim_expression_host_set(&style, JIM_DRUM_ENV_RELEASE, 0);
    jim_expression_host_set(&style, JIM_DRUM_ENV_REGION, 0);
    CHECK(jim_str_equal(recorded("drumenv.attack"), "20%"));
    CHECK(jim_str_equal(recorded("drumenv.release"), "0%"));
    CHECK(jim_str_equal(recorded("drumenv.region"), "0-33%"));
    jim_expression_host_set(&style, JIM_DRUM_ENV_REGION, Q15_MAX);
    CHECK(jim_str_equal(recorded("drumenv.region"), "67-100%"));
    /* the curve is drawn in the encoders' colours */
    jim_expression_host_set(&style, JIM_DRUM_ENV_REGION, JIM_DRUM_ENV_INITIAL_REGION);
    jim_fill(&screen, 0, 0, 320, 160, JIM_BLACK);
    (void)recorded("drumenv.page");
    int coloured[JIM_ENCODER_COUNT] = { 0 };
    for (int i = 0; i < 320 * 120; i++) {
        for (int e = 0; e < JIM_ENCODER_COUNT; e++) {
            coloured[e] += pixels[i] == jim_ui_encoder_colour((jim_encoder)e);
        }
    }
    for (int e = 0; e < JIM_ENCODER_COUNT; e++) {
        CHECK(coloured[e] > 0);
    }
}

static void test_turns(void)
{
    fresh();
    turn(JIM_DRUM_ENV_ATTACK, -1);
    CHECK_EQ_I(style.state.setting[JIM_DRUM_ENV_ATTACK], 99 * Q15_MAX / 100);
    turn(JIM_DRUM_ENV_ATTACK, -200);
    CHECK_EQ_I(style.state.setting[JIM_DRUM_ENV_ATTACK], 0);
    turn(JIM_DRUM_ENV_REGION, 10);
    CHECK_EQ_I(style.state.setting[JIM_DRUM_ENV_REGION], 60 * Q15_MAX / 100);
    const uint32_t serial = style.state.serial;
    turn(JIM_DRUM_ENV_MIDDLE, 1); /* at its end: nothing asked */
    turn(JIM_DRUM_ENV_SETTINGS, 1); /* no such setting */
    CHECK_EQ_I(style.state.serial, serial);
    /* without the service (a host that gives none) it draws and takes turns without a fault */
    jim_module_config none = { .max_frames = 64 };
    jim_engine_drumstyle.init(state, &none);
    turn(JIM_DRUM_ENV_ATTACK, 1);
    CHECK(jim_str_equal(recorded("drumenv.attack"), "100%"));
}

int main(void)
{
    test_print("test_drumstyle\n");
    RUN(test_descriptor);
    RUN(test_draw);
    RUN(test_turns);
    return test_summary();
}
