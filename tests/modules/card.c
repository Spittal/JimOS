/*
 * card: the core's test utility with its own draw() (modules.h): the whole screen is its own. A word, and under it
 * the last key of its own it was given (left or right) and blue's detents.
 */
#include "modules.h"

#include "jim/gfx.h"
#include "jim/ui.h"

#ifndef TEST_ID
#define TEST_ID "test.card"
#define TEST_NAME "card"
#endif

typedef struct card_state {
    int32_t turns;
    uint8_t key; /* 0: none yet; 1 left, 2 right */
} card_state;

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    (void)state, (void)config;
}

static JIM_COLD void handle_event(void *state, const jim_event *e)
{
    card_state *s = state;
    if (e->type == JIM_EVENT_TURN && e->param == 0) {
        s->turns += e->value;
    } else if (e->type == JIM_EVENT_KEY && e->velocity) {
        s->key = e->param == JIM_MKEY_LEFT ? 1 : e->param == JIM_MKEY_RIGHT ? 2 : s->key;
    }
}

static JIM_COLD void draw(const void *state, const struct jim_canvas *canvas)
{
    const card_state *s = state;
    const char *key = s->key == 1 ? "left" : s->key == 2 ? "right" : "no key";
    char turns[12];
    jim_decimal(turns, s->turns);
    jim_text(canvas, 40, 40, 3, "card", JIM_UI_TEXT);
    jim_text(canvas, 40, 80, 1, key, JIM_UI_DIM);
    jim_text(canvas, 120, 80, 1, turns, jim_ui_encoder_colour(JIM_ENCODER_1));
    jim_ui_note("card", "shown", 40, 40, 100, 21);
    jim_ui_note("card.key", key, 40, 80, 60, JIM_GLYPH_H);
    jim_ui_note("card.turns", turns, 120, 80, 40, JIM_GLYPH_H);
}

static const jim_key_help key_help[] = { { JIM_MKEY_LEFT, "left", 0 }, { JIM_MKEY_RIGHT, "right", 0 }, { 0, 0, 0 } };

const jim_module jim_test_card = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_UTILITY,
    .id = TEST_ID,
    .name = TEST_NAME,
    .state_size = sizeof(card_state),
    .state_align = _Alignof(card_state),
    .keys = JIM_MKEY_BIT(JIM_MKEY_LEFT) | JIM_MKEY_BIT(JIM_MKEY_RIGHT),
    .endless = 1u,
    .params = { { "turns", 0 } },
    .key_help = key_help,
    .help = { "the core's test utility: a draw()" },
    .init = init,
    .handle_event = handle_event,
    .draw = draw,
};
