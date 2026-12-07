/* The T2 voice page (core/os/src/voice_page.c): what each value reads as, the page's record in both layers, and its
 * help. */
#include "../core/os/src/voice_page.h"
#include "support/test.h"

static jim_rgb565 pixels[320 * 160];
static const jim_canvas screen = { pixels, 320, 160, 320, 0, 0, 0 };

static int shows(unsigned setting, q15 value, const char *want)
{
    char got[24];
    jim_voice_page_format(setting, value, got, (int)sizeof got);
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
    CHECK(shows(JIM_VOICE_ATTACK, 0, "1.0 ms"));
    CHECK(shows(JIM_VOICE_ATTACK, JIM_VOICE_INITIAL_ATTACK, "4.8 ms"));
    CHECK(shows(JIM_VOICE_ATTACK, Q15_MAX, "10 s"));
    CHECK(shows(JIM_VOICE_DECAY, JIM_VOICE_INITIAL_DECAY, "2.4 s"));
    CHECK(shows(JIM_VOICE_RELEASE, JIM_VOICE_INITIAL_RELEASE, "1.7 s"));
    CHECK(shows(JIM_VOICE_RELEASE, JIM_VOICE_BAR(30), "49 ms"));
    CHECK(shows(JIM_VOICE_SUSTAIN, JIM_VOICE_INITIAL_SUSTAIN, "70%"));
    CHECK(shows(JIM_VOICE_SUSTAIN, Q15_MAX, "100%"));
    CHECK(shows(JIM_VOICE_MODE, 0, "poly"));
    CHECK(shows(JIM_VOICE_MODE, 10922, "mono"));
    CHECK(shows(JIM_VOICE_MODE, 21845, "legato"));
    CHECK(shows(JIM_VOICE_MODE, Q15_MAX, "unison"));
    CHECK(shows(JIM_VOICE_GLIDE, 0, "off"));
    CHECK(shows(JIM_VOICE_GLIDE, 16384, "100 ms"));
    CHECK(shows(JIM_VOICE_DETUNE, JIM_VOICE_INITIAL_DETUNE, "15 cents"));
    CHECK(shows(JIM_VOICE_BEND_RANGE, JIM_VOICE_INITIAL_BEND_RANGE, "2 st"));
    CHECK(shows(JIM_VOICE_BEND_RANGE, Q15_MAX, "24 st"));
    CHECK(shows(JIM_VOICE_SETTINGS, 0, ""));
}

/* The bank as a module's controls: every name fits the screen's labels, the initial values are the library's, play
 * mode a choice of the library's four. */
static void test_bank(void)
{
    for (unsigned s = 0; s < JIM_VOICE_SETTINGS; s++) {
        const char *name = jim_voice_bank.params[s].name;
        CHECK(name != 0);
        unsigned length = 0;
        while (name && name[length]) {
            length++;
        }
        CHECK(length <= JIM_NAME_MAX);
        CHECK_EQ_I(jim_voice_bank.params[s].initial, jim_voice_initial[s]);
    }
    unsigned choices = 0;
    while (jim_voice_bank.choices[JIM_VOICE_MODE][choices]) {
        choices++;
    }
    CHECK_EQ_I(choices, JIM_VOICE_MODES);
}

static const char *recorded(const char *name)
{
    const jim_ui_item *item = jim_ui_find(name);
    return item ? item->value : "(none)";
}

static void test_draw(void)
{
    jim_ui_set_safe((jim_rect){ 0, 0, 320, 160 });
    q15 values[JIM_VOICE_SETTINGS];
    for (unsigned s = 0; s < JIM_VOICE_SETTINGS; s++) {
        values[s] = jim_voice_initial[s];
    }
    jim_fill(&screen, 0, 0, 320, 160, JIM_BLACK);
    jim_ui_begin();
    jim_voice_page_draw(&screen, values, 0);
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
    values[JIM_VOICE_MODE] = 21845;
    jim_ui_begin();
    jim_voice_page_draw(&screen, values, 1);
    CHECK(jim_str_equal(recorded("voice.layer"), "play mode"));
    CHECK(jim_str_equal(recorded("voice.play mode"), "legato"));
    CHECK(jim_str_equal(recorded("voice.glide"), "off"));
    CHECK(jim_str_equal(recorded("voice.unison"), "15 cents"));
    CHECK(jim_str_equal(recorded("voice.bend range"), "2 st"));
    /* the extremes draw without leaving the screen's rows (the canvas clips; nothing to see but no fault) */
    for (unsigned s = 0; s < JIM_VOICE_SETTINGS; s++) {
        values[s] = s == JIM_VOICE_SUSTAIN ? 0 : Q15_MAX;
    }
    jim_ui_begin();
    jim_voice_page_draw(&screen, values, 0);
    CHECK(jim_str_equal(recorded("voice.attack"), "10 s"));
}

static void test_hints(void)
{
    jim_ui_hint hints[8];
    CHECK_EQ_I(jim_voice_page_hints(hints, 8), 6);
    CHECK(jim_str_equal(hints[0].text, "attack") && jim_str_equal(hints[0].shifted, "play mode"));
    CHECK(jim_str_equal(hints[3].text, "release") && jim_str_equal(hints[3].shifted, "bend range"));
    CHECK_EQ_I(hints[4].key, JIM_UI_KEY_LEFT);
    CHECK_EQ_I(jim_voice_page_hints(hints, 2), 2);
}

int main(void)
{
    test_print("test_voice_page\n");
    RUN(test_format);
    RUN(test_bank);
    RUN(test_draw);
    RUN(test_hints);
    return test_summary();
}
