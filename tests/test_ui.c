/* The drawing, control-name and UI-record basics, on the host and on the Blackfin (same bits). */
#include "jim/gfx.h"
#include "jim/input.h"
#include "jim/ui.h"
#include "support/test.h"

static jim_rgb565 pixels[64 * 32];
static const jim_canvas canvas = { pixels, 64, 32, 64, 0, 0, 0 };

static void test_fill_clips(void)
{
    jim_fill(&canvas, 0, 0, 64, 32, JIM_BLACK);
    jim_fill(&canvas, -5, -5, 2, 2, JIM_WHITE);
    jim_fill(&canvas, 62, 30, 100, 100, JIM_RED);
    CHECK_EQ_I(pixels[0], JIM_WHITE);
    CHECK_EQ_I(pixels[1 * 64 + 1], JIM_WHITE);
    CHECK_EQ_I(pixels[2 * 64 + 2], JIM_BLACK);
    CHECK_EQ_I(pixels[31 * 64 + 63], JIM_RED);
    CHECK_EQ_I(pixels[29 * 64 + 63], JIM_BLACK);
}

static void test_text(void)
{
    jim_fill(&canvas, 0, 0, 64, 32, JIM_BLACK);
    CHECK_EQ_I(jim_text(&canvas, 1, 1, 1, "I", JIM_WHITE), 7);
    /* 'I' row 0 is 0x0E: columns 1-3 lit. */
    CHECK_EQ_I(pixels[1 * 64 + 1], JIM_BLACK);
    CHECK_EQ_I(pixels[1 * 64 + 2], JIM_WHITE);
    CHECK_EQ_I(pixels[1 * 64 + 4], JIM_WHITE);
    CHECK_EQ_I(pixels[1 * 64 + 5], JIM_BLACK);
    CHECK(jim_glyph('a') == jim_glyph('A'));
    CHECK_EQ_I(jim_text_width(2, "ab"), 22);
    CHECK_EQ_I(jim_text_width(1, ""), 0);
}

static void test_format(void)
{
    char s[16];
    CHECK_EQ_I(jim_decimal(s, 0), 1);
    CHECK(s[0] == '0' && s[1] == 0);
    CHECK_EQ_I(jim_decimal(s, -2147483647 - 1), 11);
    CHECK(jim_str_equal(s, "-2147483648"));
    jim_hex(s, 0x327F3EA7u, 8);
    CHECK(jim_str_equal(s, "327F3EA7"));
    CHECK_EQ_I(jim_str_copy(s, 4, "abcdef"), 3);
    CHECK(jim_str_equal(s, "abc"));
    CHECK_EQ_I(jim_str_append(s, 16, "de"), 5);
    CHECK(jim_str_equal(s, "abcde"));
}

static void test_names(void)
{
    for (int k = JIM_KEY_NONE + 1; k < JIM_KEY_COUNT; k++) {
        CHECK(jim_key_name((jim_key)k)[0] != 0);
        CHECK_EQ_I(jim_key_from_name(jim_key_name((jim_key)k)), k);
    }
    CHECK_EQ_I(jim_key_from_name("e5"), JIM_KEY_NOTE_LAST);
    CHECK_EQ_I(jim_key_from_name("nope"), JIM_KEY_NONE);
    CHECK_EQ_I(jim_key_from_name("f3#"), JIM_KEY_NOTE_0 + 1);
    CHECK_EQ_I(jim_key_from_name("enc1"), JIM_KEY_ENC1);
    CHECK_EQ_I(jim_encoder_from_name("enc4"), JIM_ENCODER_4);
    CHECK_EQ_I(jim_encoder_from_name("red"), JIM_ENCODER_COUNT);
}

static void test_record(void)
{
    jim_ui_begin();
    const jim_ui_block block = { "cutoff", "7", JIM_UI_GAUGE_BAR, 7, 10, 0, "block.enc2" };
    jim_ui_block_draw(&canvas, 0, 0, 60, 40, JIM_ENCODER_2, &block, 0);
    jim_ui_note("custom", "a value longer than the record keeps, which is forty-seven characters", 1, 2, 3, 4);
    CHECK_EQ_I(jim_ui_count(), 3);
    const jim_ui_item *bar = jim_ui_find("block.enc2");
    CHECK(bar != 0 && jim_str_equal(bar->value, "7"));
    const jim_ui_item *label = jim_ui_find("block.enc2.label");
    CHECK(label != 0 && jim_str_equal(label->value, "cutoff"));
    const jim_ui_item *custom = jim_ui_find("custom");
    CHECK(custom != 0 && custom->value[JIM_UI_VALUE_MAX - 1] == 0 && custom->h == 4);
    CHECK(jim_ui_find("nothing") == 0);
    jim_ui_begin();
    CHECK_EQ_I(jim_ui_count(), 0);
}

int main(void)
{
    RUN(test_fill_clips);
    RUN(test_text);
    RUN(test_format);
    RUN(test_names);
    RUN(test_record);
    return test_summary();
}
