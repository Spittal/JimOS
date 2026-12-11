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

static jim_input key(jim_key k)
{
    return (jim_input){ JIM_INPUT_KEY_DOWN, (uint8_t)k, 0 };
}

static jim_input turn(jim_encoder e, int delta)
{
    return (jim_input){ JIM_INPUT_TURN, (uint8_t)e, (int8_t)delta };
}

/* E355: text entry, the keys and their edges. */
static void test_text_entry(void)
{
    jim_ui_text t;
    jim_ui_text_begin(&t, "gears 01", 12); /* E363: put in capitals */
    CHECK(jim_str_equal(t.text, "GEARS 01") && t.cursor == 8 && t.length == 8 && t.choosing == -1);
    jim_input e = turn(JIM_ENCODER_1, 1); /* at the end a turn adds a character: blue's first, 'A' */
    CHECK_EQ_I(jim_ui_text_input(&t, &e, 0), JIM_UI_TEXT_USED);
    CHECK(jim_str_equal(t.text, "GEARS 01A") && t.cursor == 8 && t.choosing == JIM_ENCODER_1);
    e = turn(JIM_ENCODER_1, -2); /* round the set: A, Z, Y */
    jim_ui_text_input(&t, &e, 0);
    CHECK(jim_str_equal(t.text, "GEARS 01Y"));
    e = key(JIM_KEY_RIGHT); /* commits and moves on */
    jim_ui_text_input(&t, &e, 0);
    CHECK(t.cursor == 9 && t.choosing == -1);
    jim_ui_text_input(&t, &e, 0); /* at the end: a space */
    CHECK(jim_str_equal(t.text, "GEARS 01Y ") && t.cursor == 10);
    e = turn(JIM_ENCODER_2, 1); /* green: the digits */
    jim_ui_text_input(&t, &e, 0);
    CHECK(jim_str_equal(t.text, "GEARS 01Y 0"));
    e = turn(JIM_ENCODER_2, -1); /* past '0' backwards: the set's last, '_' */
    jim_ui_text_input(&t, &e, 0);
    CHECK(jim_str_equal(t.text, "GEARS 01Y _"));
    e = key(JIM_KEY_LEFT); /* delete with shift: the character being chosen */
    jim_ui_text_input(&t, &e, 1);
    CHECK(jim_str_equal(t.text, "GEARS 01Y ") && t.cursor == 10);
    jim_ui_text_input(&t, &e, 1); /* then the one before the cursor */
    CHECK(jim_str_equal(t.text, "GEARS 01Y") && t.cursor == 9);
    for (int i = 0; i < 9; i++) { /* left to the start, and no further */
        e = key(JIM_KEY_LEFT);
        jim_ui_text_input(&t, &e, 0);
    }
    CHECK_EQ_I(t.cursor, 0);
    e = turn(JIM_ENCODER_1, 1); /* blue on 'G': 'H' */
    jim_ui_text_input(&t, &e, 0);
    CHECK(jim_str_equal(t.text, "HEARS 01Y"));
    e = turn(JIM_ENCODER_2, 2); /* green on a letter: its set from the start, '0' then '1' */
    jim_ui_text_input(&t, &e, 0);
    CHECK(jim_str_equal(t.text, "1EARS 01Y"));
    e = key(JIM_KEY_RIGHT); /* shift + right: a space in at the cursor */
    jim_ui_text_input(&t, &e, 1);
    CHECK(jim_str_equal(t.text, " 1EARS 01Y") && t.cursor == 0);
    for (int i = 0; i < 5; i++) { /* full at 12: the rest refused */
        jim_ui_text_input(&t, &e, 1);
    }
    CHECK_EQ_I(t.length, 12);
    CHECK(jim_str_equal(t.text, "   1EARS 01Y"));
    e = key(JIM_KEY_NOTE_0); /* the keyboard isn't the entry's */
    CHECK_EQ_I(jim_ui_text_input(&t, &e, 0), JIM_UI_TEXT_IGNORED);
    e = key(JIM_KEY_SHIFT);
    CHECK_EQ_I(jim_ui_text_input(&t, &e, 0), JIM_UI_TEXT_IGNORED);
    e = key(JIM_KEY_ENC4); /* done: trimmed */
    CHECK_EQ_I(jim_ui_text_input(&t, &e, 0), JIM_UI_TEXT_DONE);
    CHECK(jim_str_equal(t.text, "1EARS 01Y") && t.length == 9);
    e = key(JIM_KEY_ENC1);
    CHECK_EQ_I(jim_ui_text_input(&t, &e, 0), JIM_UI_TEXT_CANCEL);
    jim_ui_text_begin(&t, "  ", 12); /* nothing but spaces: not done */
    e = key(JIM_KEY_ENC4);
    CHECK_EQ_I(jim_ui_text_input(&t, &e, 0), JIM_UI_TEXT_USED);
    CHECK_EQ_I(t.length, 0);
    jim_ui_text_begin(&t, "abcdefghijklmnopqrstuvwxyz", 40); /* cut to the most */
    CHECK_EQ_I(t.length, JIM_UI_TEXT_MAX);
    CHECK(jim_glyph('a') == jim_glyph('A')); /* E363: no small letters in the font */
    jim_ui_begin();
    jim_ui_text_begin(&t, "Ab", 12);
    jim_ui_text_draw(&canvas, &t, "name");
    const jim_ui_item *text = jim_ui_find("text"), *cursor = jim_ui_find("text.cursor");
    CHECK(text != 0 && jim_str_equal(text->value, "AB"));
    CHECK(cursor != 0 && jim_str_equal(cursor->value, "2"));
    CHECK(jim_ui_animated());
}

int main(void)
{
    RUN(test_fill_clips);
    RUN(test_text);
    RUN(test_format);
    RUN(test_names);
    RUN(test_record);
    RUN(test_text_entry);
    return test_summary();
}
