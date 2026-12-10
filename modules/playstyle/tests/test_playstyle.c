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
static uint64_t state[24];
static jim_play_style_host style;
#define PAGE_SETTINGS 8u /* the first page's and its shift layer's */

static void fresh(void)
{
    for (unsigned i = 0; i < sizeof state / sizeof state[0]; i++) {
        state[i] = 0;
    }
    CHECK(jim_engine_playstyle.state_size <= sizeof state);
    jim_play_style_host_init(&style, 0);
    style.own = 1; /* the four knobs are this module's: the host makes no curve from them, the module asks */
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
    CHECK(shows(JIM_HOST_ATTACK, "voice.attack", 0, "1.0 ms"));
    CHECK(shows(JIM_HOST_ATTACK, "voice.attack", JIM_CURVE_INITIAL_RISE, "4.8 ms"));
    CHECK(shows(JIM_HOST_ATTACK, "voice.attack", Q15_MAX, "10 s"));
    CHECK(shows(JIM_HOST_DECAY, "voice.decay", JIM_CURVE_INITIAL_FALL, "2.4 s"));
    CHECK(shows(JIM_HOST_RELEASE, "voice.release", JIM_CURVE_INITIAL_END, "1.7 s"));
    CHECK(shows(JIM_HOST_RELEASE, "voice.release", JIM_VOICE_BAR(30), "49 ms"));
    CHECK(shows(JIM_HOST_SUSTAIN, "voice.sustain", JIM_CURVE_INITIAL_LEVEL, "70%"));
    CHECK(shows(JIM_HOST_SUSTAIN, "voice.sustain", Q15_MAX, "100%"));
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
    for (unsigned s = 0; s < PAGE_SETTINGS; s++) {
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
    for (unsigned s = 0; s < PAGE_SETTINGS; s++) {
        jim_play_style_host_set(&style, s, s == JIM_HOST_SUSTAIN ? 0 : Q15_MAX);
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
    jim_play_style_host_set(&style, JIM_HOST_SUSTAIN, (q15)(70 * Q15_MAX / 100));
    send(JIM_EVENT_TURN, 0, JIM_HOST_SUSTAIN, 1);
    CHECK_EQ_I(style.state.setting[JIM_HOST_SUSTAIN], 71 * Q15_MAX / 100);
    send(JIM_EVENT_TURN, 0, JIM_HOST_SUSTAIN, -3);
    CHECK_EQ_I(style.state.setting[JIM_HOST_SUSTAIN], 68 * Q15_MAX / 100);
    send(JIM_EVENT_TURN, 0, JIM_HOST_SUSTAIN, 100);
    CHECK_EQ_I(style.state.setting[JIM_HOST_SUSTAIN], Q15_MAX);
    send(JIM_EVENT_TURN, 0, JIM_HOST_SUSTAIN, -120);
    CHECK_EQ_I(style.state.setting[JIM_HOST_SUSTAIN], 0);
    CHECK_EQ_I(style.state.setting[JIM_VOICE_MODE], 0);
    send(JIM_EVENT_TURN, 0, JIM_VOICE_MODE, 1);
    CHECK_EQ_I(style.state.setting[JIM_VOICE_MODE], Q15_MAX / 3);
    send(JIM_EVENT_TURN, 0, JIM_VOICE_MODE, 1);
    CHECK_EQ_I(style.state.setting[JIM_VOICE_MODE], 2 * Q15_MAX / 3);
    send(JIM_EVENT_TURN, 0, JIM_VOICE_MODE, 5);
    CHECK_EQ_I(style.state.setting[JIM_VOICE_MODE], Q15_MAX);
    const uint32_t serial = style.state.serial;
    send(JIM_EVENT_TURN, 0, JIM_VOICE_MODE, 1); /* at its end: nothing asked */
    send(JIM_EVENT_TURN, 0, PAGE_SETTINGS, 1); /* no such setting */
    CHECK_EQ_I(style.state.serial, serial);
    /* without the service (a host that gives none) it draws and takes turns without a fault */
    jim_module_config none = { .max_frames = 64 };
    jim_engine_playstyle.init(state, &none);
    send(JIM_EVENT_TURN, 0, JIM_HOST_ATTACK, 1);
    jim_ui_begin();
    jim_engine_playstyle.draw(state, &screen);
    CHECK(jim_str_equal(recorded("voice.layer"), "envelope"));
}

/* E292: the envelope is the page's idea. Whenever the play style changed (a knob turned, a sound loaded) the page
 * makes the classic curve from its four values at the next background() and, if the core plays another, asks for
 * it; the curve asked for is the one the four-stage envelope was (jim_curve_classic of the knobs as they are). */
static void test_curve(void)
{
    fresh();
    jim_curve want;
    jim_engine_playstyle.background(state);
    CHECK_EQ_I(style.curves_set, 0); /* the channel's curve is already the one its four make: nothing asked */
    jim_engine_playstyle.background(state);
    CHECK_EQ_I(style.curves_set, 0);
    /* a sound loaded with another curve (saved between a turn and its curve, or made by another play-style module):
     * the page's four rule, at the next pass */
    jim_curve other = style.curve;
    other.segment[0].rate = JIM_CURVE_STEP_MIN;
    CHECK_EQ_I(jim_play_style_host_set_curve(&style, &other), 0);
    style.curves_set = 0;
    jim_engine_playstyle.background(state);
    CHECK_EQ_I(style.curves_set, 1);
    jim_curve_classic(&want, style.state.setting[0], style.state.setting[1], style.state.setting[2],
                      style.state.setting[3]);
    CHECK(jim_curve_same(&style.curve, &want));
    jim_engine_playstyle.background(state);
    jim_engine_playstyle.background(state);
    CHECK_EQ_I(style.curves_set, 1);
    style.curves_set = 0;
    send(JIM_EVENT_TURN, 0, JIM_HOST_ATTACK, 5);
    CHECK_EQ_I(style.curves_set, 0); /* not from an event: a shape is asked from the main loop */
    jim_engine_playstyle.background(state);
    CHECK_EQ_I(style.curves_set, 1);
    jim_curve_classic(&want, style.state.setting[0], style.state.setting[1], style.state.setting[2],
                      style.state.setting[3]);
    CHECK(jim_curve_same(&style.curve, &want));
    CHECK(!jim_curve_same(&style.curve, &(jim_curve){ .held = 2, .released = 1 }));
    CHECK_EQ_I(style.state.setting[0], 22 * Q15_MAX / 100);
    jim_engine_playstyle.background(state);
    CHECK_EQ_I(style.curves_set, 1); /* once a turn */
    send(JIM_EVENT_TURN, 0, JIM_HOST_SUSTAIN, -70);
    send(JIM_EVENT_TURN, 0, JIM_HOST_RELEASE, -200);
    jim_engine_playstyle.background(state);
    CHECK_EQ_I(style.curves_set, 2);
    jim_curve_classic(&want, (q15)(22 * Q15_MAX / 100), JIM_CURVE_INITIAL_FALL, 0, 0);
    CHECK(jim_curve_same(&style.curve, &want));
    CHECK_EQ_I(style.curve.segment[1].target, 0);
    send(JIM_EVENT_TURN, 0, JIM_HOST_RELEASE, -1); /* at its end: nothing changed, nothing asked */
    send(JIM_EVENT_TURN, 0, JIM_VOICE_MODE, 1);    /* not the envelope's */
    send(JIM_EVENT_TURN, 0, JIM_VOICE_GLIDE, 9);
    jim_engine_playstyle.background(state);
    CHECK_EQ_I(style.curves_set, 2);
    CHECK_EQ_I(style.refused, 0);
    /* over the knobs' whole travel the curve is one the core takes */
    for (int e = 0; e < 4; e++) {
        for (int step = 0; step < 101; step++) {
            send(JIM_EVENT_TURN, 0, (uint8_t)e, 1);
            jim_engine_playstyle.background(state);
        }
        for (int step = 0; step < 101; step += 7) {
            send(JIM_EVENT_TURN, 0, (uint8_t)e, -7);
            jim_engine_playstyle.background(state);
        }
    }
    CHECK_EQ_I(style.refused, 0);
    CHECK(style.curves_set > 300);
}

int main(void)
{
    test_print("test_playstyle\n");
    RUN(test_curve);
    RUN(test_format);
    RUN(test_descriptor);
    RUN(test_draw);
    RUN(test_turns);
    return test_summary();
}
