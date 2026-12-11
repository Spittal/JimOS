/* The synth channel's expression page (modules/playstyle), with an expression as a host without the core keeps it
 * (jim/expression_host.h): what each value reads as, the page's record in both layers, and its turns asked of the
 * service, a detent a step of the grid of 101 (play mode: a choice). */
#include "jim/engines/playstyle.h"

#include "jim/dsp/voice.h"
#include "jim/gfx.h"
#include "jim/expression_host.h"
#include "jim/ui.h"
#include "support/test.h"

static jim_rgb565 pixels[320 * 160];
static const jim_canvas screen = { pixels, 320, 160, 320, 0, 0, 0 };
static uint64_t state[24];
static jim_expression_host style;
#define PAGE_SETTINGS 8u /* the first page's and its shift layer's */

static void fresh(void)
{
    for (unsigned i = 0; i < sizeof state / sizeof state[0]; i++) {
        state[i] = 0;
    }
    CHECK(jim_engine_playstyle.state_size <= sizeof state);
    jim_expression_host_init(&style, 0);
    style.own = 1; /* the four knobs are this module's: the host makes no curve from them, the module asks */
    jim_module_config config = { .max_frames = 64, .expression = &style.service };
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
    jim_expression_host_set(&style, setting, value);
    shift(setting >= JIM_PARAM_SHIFT);
    jim_ui_begin();
    jim_engine_playstyle.visual(state, &screen, 6, 2, 314, 66);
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
    CHECK(shows(JIM_VOICE_MODE, "voice.play_mode", 0, "poly"));
    CHECK(shows(JIM_VOICE_MODE, "voice.play_mode", 10922, "mono"));
    CHECK(shows(JIM_VOICE_MODE, "voice.play_mode", 21845, "legato"));
    CHECK(shows(JIM_VOICE_MODE, "voice.play_mode", Q15_MAX, "unison"));
    CHECK(shows(JIM_VOICE_GLIDE, "voice.glide", 0, "off"));
    CHECK(shows(JIM_VOICE_GLIDE, "voice.glide", 16384, "100 ms"));
    CHECK(shows(JIM_VOICE_DETUNE, "voice.unison", JIM_VOICE_INITIAL_DETUNE, "15 cents"));
    CHECK(shows(JIM_VOICE_BEND_RANGE, "voice.bend_range", JIM_VOICE_INITIAL_BEND_RANGE, "2 st"));
    CHECK(shows(JIM_VOICE_BEND_RANGE, "voice.bend_range", Q15_MAX, "24 st"));
}

/* The descriptor: a page of its type, every setting named and endless (the core keeps the values), no sound. */
static void test_descriptor(void)
{
    const jim_module *m = &jim_engine_playstyle;
    CHECK_EQ_I(m->kind, JIM_MODULE_SYNTH_EXPRESSION);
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
    jim_engine_playstyle.visual(state, &screen, 6, 2, 314, 66);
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
    jim_expression_host_set(&style, JIM_VOICE_MODE, 21845);
    shift(1);
    jim_ui_begin();
    jim_engine_playstyle.visual(state, &screen, 6, 2, 314, 66);
    CHECK(jim_str_equal(recorded("voice.layer"), "play mode"));
    CHECK(jim_str_equal(recorded("voice.play_mode"), "legato"));
    CHECK(jim_str_equal(recorded("voice.glide"), "off"));
    CHECK(jim_str_equal(recorded("voice.unison"), "15 cents"));
    CHECK(jim_str_equal(recorded("voice.bend_range"), "2 st"));
    shift(0);
    /* the extremes draw without leaving the screen's rows (the canvas clips; nothing to see but no fault) */
    for (unsigned s = 0; s < PAGE_SETTINGS; s++) {
        jim_expression_host_set(&style, s, s == JIM_HOST_SUSTAIN ? 0 : Q15_MAX);
    }
    jim_ui_begin();
    jim_engine_playstyle.visual(state, &screen, 6, 2, 314, 66);
    CHECK(jim_str_equal(recorded("voice.attack"), "10 s"));
}

/* A turn asks the service: a detent a step of the grid of 101 from where the state stands, play mode a choice a
 * detent, both stopping at their ends; the page keeps nothing. */
static void test_turns(void)
{
    fresh();
    jim_expression_host_set(&style, JIM_HOST_SUSTAIN, (q15)(70 * Q15_MAX / 100));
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
    jim_engine_playstyle.visual(state, &screen, 6, 2, 314, 66);
    CHECK(jim_str_equal(recorded("voice.layer"), "envelope"));
}

/* E292: the envelope is the page's idea. Whenever the expression changed (a knob turned, a sound loaded) the page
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
    /* a sound loaded with another curve (saved between a turn and its curve, or made by another expression module):
     * the page's four rule, at the next pass */
    jim_curve other = style.curve;
    other.segment[0].rate = JIM_CURVE_STEP_MIN;
    CHECK_EQ_I(jim_expression_host_set_curve(&style, &other), 0);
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

static const char *drawn(const char *name)
{
    jim_ui_begin();
    jim_engine_playstyle.visual(state, &screen, 6, 2, 314, 66);
    return recorded(name);
}

/* E295: the pages. An orange click goes on, a blue click back; the notes page's two rows are the settings since
 * E293, each a request to the core as the first page's; the page opened is the first again. */
static void test_pages(void)
{
    fresh();
    CHECK(jim_str_equal(drawn("voice.page"), "envelope"));
    CHECK(jim_str_equal(jim_engine_playstyle.controls(state)->taps[3], "notes"));
    send(JIM_EVENT_TAP, 0, 0, 0); /* nowhere to go back to */
    CHECK(jim_str_equal(drawn("voice.page"), "envelope"));
    send(JIM_EVENT_TAP, 0, 3, 0);
    CHECK(jim_str_equal(drawn("voice.page"), "notes"));
    CHECK(jim_str_equal(recorded("voice.layer"), "notes"));
    CHECK(jim_str_equal(jim_engine_playstyle.controls(state)->params[0].name, "voices"));
    CHECK(jim_str_equal(jim_engine_playstyle.controls(state)->taps[0], "envelope"));
    CHECK(jim_str_equal(recorded("voice.voices"), "8"));
    CHECK(jim_str_equal(recorded("voice.priority"), "last"));
    CHECK(jim_str_equal(recorded("voice.glide_on"), "always"));
    CHECK(jim_str_equal(recorded("voice.glide_by"), "time"));
    send(JIM_EVENT_TURN, 0, 0, -3);
    send(JIM_EVENT_TURN, 0, 1, 1);
    send(JIM_EVENT_TURN, 0, 2, 5); /* past its end: the end */
    send(JIM_EVENT_TURN, 0, 3, 1);
    CHECK_EQ_I(style.state.setting[JIM_VOICE_COUNT], 4 * Q15_MAX / 7);
    CHECK_EQ_I(style.state.setting[JIM_VOICE_PRIORITY], Q15_MAX / 2);
    CHECK_EQ_I(style.state.setting[JIM_VOICE_GLIDE_WHEN], Q15_MAX);
    CHECK_EQ_I(style.state.setting[JIM_VOICE_GLIDE_KIND], Q15_MAX);
    CHECK_EQ_I(style.state.setting[JIM_HOST_ATTACK], jim_voice_initial[0]); /* not the first page's */
    CHECK(jim_str_equal(drawn("voice.voices"), "5"));
    CHECK(jim_str_equal(recorded("voice.priority"), "lowest"));
    CHECK(jim_str_equal(recorded("voice.glide_on"), "legato"));
    CHECK(jim_str_equal(recorded("voice.glide_by"), "rate"));
    shift(1);
    CHECK(jim_str_equal(drawn("voice.layer"), "touch"));
    CHECK(jim_str_equal(recorded("voice.velocity"), "100%"));
    CHECK(jim_str_equal(recorded("voice.vel_times"), "off"));
    CHECK(jim_str_equal(recorded("voice.key_level"), "off"));
    CHECK(jim_str_equal(recorded("voice.key_times"), "off"));
    send(JIM_EVENT_TURN, 0, 4, -30);
    send(JIM_EVENT_TURN, 0, 5, 20);
    send(JIM_EVENT_TURN, 0, 6, -25);
    send(JIM_EVENT_TURN, 0, 7, 50);
    CHECK(jim_str_equal(drawn("voice.velocity"), "70%"));
    CHECK(jim_str_equal(recorded("voice.vel_times"), "+40%"));
    CHECK(jim_str_equal(recorded("voice.key_level"), "-50%"));
    CHECK(jim_str_equal(recorded("voice.key_times"), "+100%"));
    CHECK_EQ_I(style.state.setting[JIM_VOICE_KEY_TIME], Q15_MAX);
    send(JIM_EVENT_TURN, 0, 5, -20); /* back to none: the centre exactly */
    CHECK_EQ_I(style.state.setting[JIM_VOICE_VELOCITY_TIME], JIM_VOICE_CENTRE);
    shift(0);
    send(JIM_EVENT_TAP, 0, 3, 0);
    CHECK(jim_str_equal(drawn("voice.page"), "tuning"));
    send(JIM_EVENT_TAP, 0, 3, 0); /* E325: the per-note page, a note's own bend and pressure */
    CHECK(jim_str_equal(drawn("voice.page"), "per-note"));
    CHECK(jim_str_equal(recorded("voice.note_bend"), "48 st"));
    CHECK(jim_str_equal(recorded("voice.pressure"), "level"));
    CHECK(jim_str_equal(jim_engine_playstyle.controls(state)->params[2].name, "bend glide")); /* E352 */
    CHECK(jim_engine_playstyle.controls(state)->params[3].name == 0); /* orange unused */
    CHECK(jim_str_equal(recorded("voice.bend_glide"), "11 ms")); /* the default: 1/16 a tick, as ever */
    send(JIM_EVENT_TURN, 0, 0, -36); /* a semitone a detent */
    CHECK_EQ_I(style.state.setting[JIM_VOICE_NOTE_BEND_RANGE], 12 * Q15_MAX / 96);
    send(JIM_EVENT_TURN, 0, 0, 100); /* to its end: 96 */
    CHECK_EQ_I(style.state.setting[JIM_VOICE_NOTE_BEND_RANGE], Q15_MAX);
    CHECK(jim_str_equal(drawn("voice.note_bend"), "96 st"));
    send(JIM_EVENT_TURN, 0, 1, -1); /* pressure: off */
    CHECK_EQ_I(style.state.setting[JIM_VOICE_PRESSURE], 0);
    CHECK(jim_str_equal(drawn("voice.pressure"), "off"));
    send(JIM_EVENT_TURN, 0, 1, 3);
    CHECK_EQ_I(style.state.setting[JIM_VOICE_PRESSURE], Q15_MAX);
    const uint32_t serial = style.state.serial;
    send(JIM_EVENT_TURN, 0, 3, 1); /* an unused control: nothing asked */
    shift(1);
    send(JIM_EVENT_TURN, 0, 4, 1);
    shift(0);
    CHECK_EQ_I(style.state.serial, serial);
    /* E352: the bend glide, free (a step of the grid a detent) and, with white's click, synced (a division a
     * detent), each half remembered as the LFO's speed keeps its rate and its division */
    send(JIM_EVENT_TURN, 0, 2, -40);
    CHECK_EQ_I(style.state.setting[JIM_VOICE_BEND_GLIDE], 0);
    CHECK(jim_str_equal(drawn("voice.bend_glide"), "off"));
    send(JIM_EVENT_TURN, 0, 2, 60);
    CHECK_EQ_I(style.state.setting[JIM_VOICE_BEND_GLIDE], JIM_VOICE_BEND_FREE(60));
    CHECK(jim_str_equal(drawn("voice.bend_glide"), "95 ms"));
    send(JIM_EVENT_TURN, 0, 2, 100); /* the free half's end, never into the synced one */
    CHECK_EQ_I(style.state.setting[JIM_VOICE_BEND_GLIDE], JIM_VOICE_BEND_FREE(100));
    send(JIM_EVENT_TURN, 0, 2, -40);
    send(JIM_EVENT_TAP, 0, 2, 0); /* synced: 1/16 to start */
    CHECK_EQ_I(style.state.setting[JIM_VOICE_BEND_GLIDE], JIM_VOICE_BEND_SYNCED(1));
    CHECK(jim_str_equal(drawn("voice.bend_glide"), "1/16"));
    CHECK(jim_str_equal(drawn("voice.page"), "per-note")); /* white's click doesn't change the page */
    send(JIM_EVENT_TURN, 0, 2, 2);
    CHECK_EQ_I(style.state.setting[JIM_VOICE_BEND_GLIDE], JIM_VOICE_BEND_SYNCED(3));
    CHECK(jim_str_equal(drawn("voice.bend_glide"), "1/4"));
    send(JIM_EVENT_TURN, 0, 2, 9);
    CHECK(jim_str_equal(drawn("voice.bend_glide"), "1 bar"));
    send(JIM_EVENT_TURN, 0, 2, -9);
    CHECK(jim_str_equal(drawn("voice.bend_glide"), "1/32"));
    send(JIM_EVENT_TAP, 0, 2, 0); /* free again: where it was */
    CHECK_EQ_I(style.state.setting[JIM_VOICE_BEND_GLIDE], JIM_VOICE_BEND_FREE(60));
    send(JIM_EVENT_TAP, 0, 2, 0); /* and synced: where that was */
    CHECK(jim_str_equal(drawn("voice.bend_glide"), "1/32"));
    send(JIM_EVENT_TAP, 0, 2, 0);
    send(JIM_EVENT_TURN, 0, 2, -28); /* back to the default exactly */
    CHECK_EQ_I(style.state.setting[JIM_VOICE_BEND_GLIDE], JIM_VOICE_INITIAL_BEND_GLIDE);
    CHECK(jim_str_equal(drawn("voice.bend_glide"), "11 ms"));
    send(JIM_EVENT_TAP, 0, 3, 0); /* the last page */
    CHECK(jim_str_equal(drawn("voice.page"), "per-note"));
    send(JIM_EVENT_TAP, 0, 0, 0);
    CHECK(jim_str_equal(drawn("voice.page"), "tuning"));
    send(JIM_EVENT_TAP, 0, 0, 0);
    CHECK(jim_str_equal(drawn("voice.page"), "notes"));
    send(JIM_EVENT_TAP, 0, 3, 0);
    send(JIM_EVENT_SHOWN, 0, 0, 1); /* opened again: the first page */
    CHECK(jim_str_equal(drawn("voice.page"), "envelope"));
    CHECK_EQ_I(style.refused, 0);
}

/* E295: the tuning page. A scale is written into the twelve offsets from its root; a note's cents change it alone;
 * A's frequency is the reference; each change is asked of the core at the next background(), and a tuning that
 * comes from the core (a sound loaded) is the one shown. */
static void test_tuning(void)
{
    static const int16_t just[12] = { 0, 117, 39, 156, -137, -20, -98, 20, 137, -156, 176, -117 };
    fresh();
    jim_engine_playstyle.background(state);
    send(JIM_EVENT_TAP, 0, 3, 0);
    send(JIM_EVENT_TAP, 0, 3, 0);
    CHECK(jim_str_equal(drawn("voice.scale"), "equal"));
    CHECK(jim_str_equal(recorded("voice.note"), "a"));
    CHECK(jim_str_equal(recorded("voice.cents"), "0.0"));
    CHECK(jim_str_equal(recorded("voice.a"), "440.0 hz"));
    const uint32_t asked = style.curves_set;
    send(JIM_EVENT_TURN, 0, 3, 1);
    CHECK_EQ_I(style.curves_set, asked); /* not from an event */
    jim_engine_playstyle.background(state);
    CHECK_EQ_I(style.curves_set, asked + 1);
    for (int i = 0; i < 12; i++) {
        CHECK_EQ_I(style.tuning.offset[i], just[i]);
    }
    CHECK(jim_str_equal(drawn("voice.scale"), "just"));
    CHECK(jim_str_equal(recorded("voice.cents"), "-15.6"));
    shift(1);
    send(JIM_EVENT_TURN, 0, 7, 2); /* the root: d */
    shift(0);
    jim_engine_playstyle.background(state);
    for (int i = 0; i < 12; i++) {
        CHECK_EQ_I(style.tuning.offset[(i + 2) % 12], just[i]);
    }
    jim_engine_playstyle.background(state);
    jim_engine_playstyle.background(state);
    CHECK_EQ_I(style.curves_set, asked + 2); /* asked once a change */
    send(JIM_EVENT_TURN, 0, 0, -9); /* the note: c */
    send(JIM_EVENT_TURN, 0, 1, 3);  /* three cents up */
    shift(1);
    send(JIM_EVENT_TURN, 0, 5, -4); /* and four tenths down */
    shift(0);
    jim_engine_playstyle.background(state);
    CHECK_EQ_I(style.tuning.offset[0], just[10] + 26);
    CHECK(jim_str_equal(drawn("voice.scale"), "custom"));
    CHECK(jim_str_equal(recorded("voice.note"), "c"));
    CHECK(jim_str_equal(recorded("voice.cents"), "+20.2"));
    send(JIM_EVENT_TURN, 0, 1, -500); /* a semitone either way at most */
    jim_engine_playstyle.background(state);
    CHECK_EQ_I(style.tuning.offset[0], -1000);
    send(JIM_EVENT_TURN, 0, 3, 1); /* from custom, a turn up: the first scale */
    jim_engine_playstyle.background(state);
    CHECK(jim_str_equal(drawn("voice.scale"), "equal"));
    for (int i = 0; i < 12; i++) {
        CHECK_EQ_I(style.tuning.offset[i], 0);
    }
    /* A: a hertz a detent, a tenth with shift; 432 Hz is a reference of -31.8 cents */
    send(JIM_EVENT_TURN, 0, 2, -8);
    jim_engine_playstyle.background(state);
    CHECK(jim_str_equal(drawn("voice.a"), "432.0 hz"));
    CHECK(style.tuning.reference >= -319 && style.tuning.reference <= -317);
    shift(1);
    send(JIM_EVENT_TURN, 0, 6, 5);
    CHECK(jim_str_equal(drawn("voice.fine_a"), "432.5 hz"));
    send(JIM_EVENT_TURN, 0, 6, -5);
    shift(0);
    send(JIM_EVENT_TURN, 0, 2, 8);
    jim_engine_playstyle.background(state);
    CHECK_EQ_I(style.tuning.reference, 0);
    send(JIM_EVENT_TURN, 0, 2, -100); /* its ends */
    CHECK(jim_str_equal(drawn("voice.a"), "400.0 hz"));
    send(JIM_EVENT_TURN, 0, 2, 200);
    CHECK(jim_str_equal(drawn("voice.a"), "480.0 hz"));
    send(JIM_EVENT_TURN, 0, 2, -40);
    jim_engine_playstyle.background(state);
    CHECK_EQ_I(style.tuning.reference, 0);
    CHECK_EQ_I(style.refused, 0);
    /* a tuning from the core (a sound loaded): shown, its scale and root found */
    jim_tuning loaded = { { 0 }, 79, 0 };
    static const int16_t pythagorean[12] = { 0, 137, 39, -59, 78, -20, 117, 20, 156, 59, -39, 98 };
    for (int i = 0; i < 12; i++) {
        loaded.offset[(i + 7) % 12] = pythagorean[i];
    }
    CHECK_EQ_I(jim_expression_host_set_tuning(&style, &loaded), 0);
    const uint32_t before = style.curves_set;
    jim_engine_playstyle.background(state);
    CHECK_EQ_I(style.curves_set, before); /* taken, not asked back */
    CHECK(jim_str_equal(drawn("voice.scale"), "pythagorean"));
    CHECK(jim_str_equal(recorded("voice.a"), "442.0 hz"));
    shift(1);
    CHECK(jim_str_equal(drawn("voice.root"), "g"));
    shift(0);
}

int main(void)
{
    test_print("test_playstyle\n");
    RUN(test_curve);
    RUN(test_pages);
    RUN(test_tuning);
    RUN(test_format);
    RUN(test_descriptor);
    RUN(test_draw);
    RUN(test_turns);
    return test_summary();
}
