/* The synth channel's play-style page (modules/playstyle), with a play style as a host without the core keeps it
 * (jim/play_style_host.h): what each value reads as, the page's record in both layers, and its turns asked of the
 * service, a detent a step of the grid of 101 (play mode: a choice). */
#include "jim/engines/playstyle.h"

#include "jim/dsp/voice.h"
#include "jim/gfx.h"
#include "jim/play_style_host.h"
#include "jim/ui.h"
#include "support/test.h"

static jim_rgb565 pixels[320 * 160];
static const jim_canvas screen = { pixels, 320, 160, 320, 0, 0, 0 };
static uint64_t state[8];
static jim_play_style_host style;

static void fresh(void)
{
    for (unsigned i = 0; i < sizeof state / sizeof state[0]; i++) {
        state[i] = 0;
    }
    CHECK(jim_engine_playstyle.state_size <= sizeof state);
    jim_play_style_host_init(&style, 0);
    jim_module_config config = { .max_frames = 64, .play_style = &style.service };
    jim_engine_playstyle.init(state, &config);
    jim_ui_set_safe((jim_rect){ 0, 0, 320, 160 });
}

static void send(uint8_t type, uint8_t velocity, uint8_t param, q15 value)
{
    const jim_event e = { .type = type, .velocity = velocity, .param = param, .value = value };
    jim_engine_playstyle.handle_event(state, &e);
}

static void shift(int down)
{
    send(JIM_EVENT_KEY, (uint8_t)down, JIM_MKEY_SHIFT, 0);
}

static const char *recorded(const char *name)
{
    const jim_ui_item *item = jim_ui_find(name);
    return item ? item->value : "(none)";
}

/* The page drawn with `setting` at `value`: what it shows for it. */
static int shows(unsigned setting, const char *name, q15 value, const char *want)
{
    jim_play_style_host_set(&style, setting, value);
    shift(setting >= JIM_PARAM_SHIFT);
    jim_ui_begin();
    jim_engine_playstyle.draw(state, &screen);
    const char *got = recorded(name);
    if (!jim_str_equal(got, want)) {
        test_print("     got \"");
        test_print(got);
        test_print("\", want \"");
        test_print(want);
        test_print("\"\n");
        return 0;
    }
    return 1;
}

static void test_format(void)
{
    fresh();
    CHECK(shows(JIM_VOICE_ATTACK, "voice.attack", 0, "1.0 ms"));
    CHECK(shows(JIM_VOICE_ATTACK, "voice.attack", JIM_VOICE_INITIAL_ATTACK, "4.8 ms"));
    CHECK(shows(JIM_VOICE_ATTACK, "voice.attack", Q15_MAX, "10 s"));
    CHECK(shows(JIM_VOICE_DECAY, "voice.decay", JIM_VOICE_INITIAL_DECAY, "2.4 s"));
    CHECK(shows(JIM_VOICE_RELEASE, "voice.release", JIM_VOICE_INITIAL_RELEASE, "1.7 s"));
    CHECK(shows(JIM_VOICE_RELEASE, "voice.release", JIM_VOICE_BAR(30), "49 ms"));
    CHECK(shows(JIM_VOICE_SUSTAIN, "voice.sustain", JIM_VOICE_INITIAL_SUSTAIN, "70%"));
    CHECK(shows(JIM_VOICE_SUSTAIN, "voice.sustain", Q15_MAX, "100%"));
    CHECK(shows(JIM_VOICE_MODE, "voice.play mode", 0, "poly"));
    CHECK(shows(JIM_VOICE_MODE, "voice.play mode", 10922, "mono"));
    CHECK(shows(JIM_VOICE_MODE, "voice.play mode", 21845, "legato"));
    CHECK(shows(JIM_VOICE_MODE, "voice.play mode", Q15_MAX, "unison"));
    CHECK(shows(JIM_VOICE_GLIDE, "voice.glide", 0, "off"));
    CHECK(shows(JIM_VOICE_GLIDE, "voice.glide", 16384, "100 ms"));
    CHECK(shows(JIM_VOICE_DETUNE, "voice.unison", JIM_VOICE_INITIAL_DETUNE, "15 cents"));
    CHECK(shows(JIM_VOICE_BEND_RANGE, "voice.bend range", JIM_VOICE_INITIAL_BEND_RANGE, "2 st"));
    CHECK(shows(JIM_VOICE_BEND_RANGE, "voice.bend range", Q15_MAX, "24 st"));
}

/* The descriptor: a page of its type, every setting named and endless (the core keeps the values), no sound. */
static void test_descriptor(void)
{
    const jim_module *m = &jim_engine_playstyle;
    CHECK_EQ_I(m->kind, JIM_MODULE_SYNTH_PLAY_STYLE);
    CHECK(m->process == 0);
    CHECK_EQ_I(m->endless, 0xFFu);
    for (unsigned s = 0; s < JIM_VOICE_SETTINGS; s++) {
        const char *name = m->params[s].name;
        CHECK(name != 0);
        unsigned length = 0;
        while (name && name[length]) {
            length++;
        }
        CHECK(length <= JIM_NAME_MAX);
    }
}

static void test_draw(void)
{
    fresh();
    jim_fill(&screen, 0, 0, 320, 160, JIM_BLACK);
    jim_ui_begin();
    jim_engine_playstyle.draw(state, &screen);
    CHECK(jim_str_equal(recorded("voice.layer"), "envelope"));
    CHECK(jim_str_equal(recorded("voice.attack"), "4.8 ms"));
    CHECK(jim_str_equal(recorded("voice.sustain"), "70%"));
    CHECK(jim_str_equal(recorded("voice.release"), "1.7 s"));
    /* the curve is drawn in each encoder's colour */
    int coloured[JIM_ENCODER_COUNT] = { 0 };
    for (int i = 0; i < 320 * 120; i++) {
        for (int e = 0; e < JIM_ENCODER_COUNT; e++) {
            coloured[e] += pixels[i] == jim_ui_encoder_colour((jim_encoder)e);
        }
    }
    for (int e = 0; e < JIM_ENCODER_COUNT; e++) {
        CHECK(coloured[e] > 0);
    }
    jim_play_style_host_set(&style, JIM_VOICE_MODE, 21845);
    shift(1);
    jim_ui_begin();
    jim_engine_playstyle.draw(state, &screen);
    CHECK(jim_str_equal(recorded("voice.layer"), "play mode"));
    CHECK(jim_str_equal(recorded("voice.play mode"), "legato"));
    CHECK(jim_str_equal(recorded("voice.glide"), "off"));
    CHECK(jim_str_equal(recorded("voice.unison"), "15 cents"));
    CHECK(jim_str_equal(recorded("voice.bend range"), "2 st"));
    shift(0);
    /* the extremes draw without leaving the screen's rows (the canvas clips; nothing to see but no fault) */
    for (unsigned s = 0; s < JIM_VOICE_SETTINGS; s++) {
        jim_play_style_host_set(&style, s, s == JIM_VOICE_SUSTAIN ? 0 : Q15_MAX);
    }
    jim_ui_begin();
    jim_engine_playstyle.draw(state, &screen);
    CHECK(jim_str_equal(recorded("voice.attack"), "10 s"));
}

/* A turn asks the service: a detent a step of the grid of 101 from where the state stands, play mode a choice a
 * detent, both stopping at their ends; the page keeps nothing. */
static void test_turns(void)
{
    fresh();
    jim_play_style_host_set(&style, JIM_VOICE_SUSTAIN, (q15)(70 * Q15_MAX / 100));
    send(JIM_EVENT_TURN, 0, JIM_VOICE_SUSTAIN, 1);
    CHECK_EQ_I(style.state.setting[JIM_VOICE_SUSTAIN], 71 * Q15_MAX / 100);
    send(JIM_EVENT_TURN, 0, JIM_VOICE_SUSTAIN, -3);
    CHECK_EQ_I(style.state.setting[JIM_VOICE_SUSTAIN], 68 * Q15_MAX / 100);
    send(JIM_EVENT_TURN, 0, JIM_VOICE_SUSTAIN, 100);
    CHECK_EQ_I(style.state.setting[JIM_VOICE_SUSTAIN], Q15_MAX);
    send(JIM_EVENT_TURN, 0, JIM_VOICE_SUSTAIN, -120);
    CHECK_EQ_I(style.state.setting[JIM_VOICE_SUSTAIN], 0);
    CHECK_EQ_I(style.state.setting[JIM_VOICE_MODE], 0);
    send(JIM_EVENT_TURN, 0, JIM_VOICE_MODE, 1);
    CHECK_EQ_I(style.state.setting[JIM_VOICE_MODE], Q15_MAX / 3);
    send(JIM_EVENT_TURN, 0, JIM_VOICE_MODE, 1);
    CHECK_EQ_I(style.state.setting[JIM_VOICE_MODE], 2 * Q15_MAX / 3);
    send(JIM_EVENT_TURN, 0, JIM_VOICE_MODE, 5);
    CHECK_EQ_I(style.state.setting[JIM_VOICE_MODE], Q15_MAX);
    const uint32_t serial = style.state.serial;
    send(JIM_EVENT_TURN, 0, JIM_VOICE_MODE, 1); /* at its end: nothing asked */
    send(JIM_EVENT_TURN, 0, JIM_VOICE_SETTINGS, 1); /* no such setting */
    CHECK_EQ_I(style.state.serial, serial);
    /* without the service (a host that gives none) it draws and takes turns without a fault */
    jim_module_config none = { .max_frames = 64 };
    jim_engine_playstyle.init(state, &none);
    send(JIM_EVENT_TURN, 0, JIM_VOICE_ATTACK, 1);
    jim_ui_begin();
    jim_engine_playstyle.draw(state, &screen);
    CHECK(jim_str_equal(recorded("voice.layer"), "envelope"));
}

int main(void)
{
    test_print("test_playstyle\n");
    RUN(test_format);
    RUN(test_descriptor);
    RUN(test_draw);
    RUN(test_turns);
    return test_summary();
}
