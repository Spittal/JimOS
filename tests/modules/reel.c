/*
 * reel: the core's test multitrack (modules.h): a stand-in for a tape, where a core test needs the place filled. Four
 * tracks, all silent; the live sound passed on. It takes rec, play and stop (the core asks the transport for them
 * after each), and its picture says what the transport does and moves while it runs. Blue a value. Two settings
 * for the settings page (its speed, what its end does), kept in its state and said on its page.
 * Built with TEST_HUM ("reel hum", test.reel.hum): track 1 carries a 220 Hz square at -18 dBFS while the transport
 * runs, and nothing at rest: for a session that must hear a track (a mute scene, a send, a meter).
 */
#include "modules.h"

#include "jim/gfx.h"
#include "jim/ui.h"

#ifndef TEST_ID
#define TEST_ID "test.reel"
#define TEST_NAME "reel"
#endif

typedef struct reel_state {
    const jim_transport_service *transport;
    const jim_tracks_service *tracks;
    uint32_t keys; /* rec, play and stop presses, counted */
    uint32_t hum; /* TEST_HUM: the square's phase */
    uint8_t setting[2];
} reel_state;

static void init(void *state, const jim_module_config *config)
{
    reel_state *s = state;
    s->transport = config ? config->transport : 0;
    s->tracks = config ? config->tracks : 0;
}

static void handle_event(void *state, const jim_event *e)
{
    reel_state *s = state;
    s->keys += e->type == JIM_EVENT_KEY && e->velocity ? 1u : 0u;
    if (e->type == JIM_EVENT_SETTING && e->param < 2u) {
        s->setting[e->param] = (uint8_t)e->value;
    }
}

static const char *const speeds[] = { "slow", "fast", 0 };
static const char *const ends[] = { "stops", "loops", "falls off", 0 };
static const jim_setting_info settings[] = { { "speed", speeds }, { "at the end", ends }, { 0, 0 } };

static JIM_COLD uint32_t setting(const void *state, uint32_t index)
{
    return index < 2u ? ((const reel_state *)state)->setting[index] : 0u;
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *left, q31 *right, uint32_t frames)
{
    reel_state *s = state;
    const jim_tracks_status *tracks = s->tracks ? s->tracks->state : 0;
    for (uint32_t t = 0; tracks && t < tracks->lent; t++) {
        for (uint32_t n = 0; n < frames; n++) {
            tracks->track[t][n] = 0;
        }
    }
#ifdef TEST_HUM
    if (tracks && tracks->lent && s->transport && s->transport->state->clock.running) {
        for (uint32_t n = 0; n < frames; n++) {
            s->hum += 21426275u; /* 220 Hz at 44.1 kHz */
            tracks->track[0][n] = (s->hum >> 31) ? (q31)0x10000000 : -(q31)0x10000000;
        }
    }
#else
    (void)s->hum;
#endif
    for (uint32_t n = 0; n < frames; n++) {
        left[n] = in_left[n];
        right[n] = in_right[n];
    }
}

static JIM_COLD int animating(const void *state)
{
    const reel_state *s = state;
    return s->transport && s->transport->state->clock.running;
}

static JIM_COLD void visual(const void *state, const struct jim_canvas *canvas, int x0, int y0, int x1, int y1)
{
    const reel_state *s = state;
    const int on = animating(s);
    const char *word = on ? "rolling" : "stopped";
    char keys[12];
    jim_decimal(keys, (int32_t)s->keys);
    const int travel = x1 - x0 - 12, x = x0 + 4 + (on ? (int)(s->transport->state->clock.tick / 8u) % travel : 0);
    jim_fill(canvas, x, (y0 + y1) / 2, x + 4, (y0 + y1) / 2 + 4, jim_ui_encoder_colour(JIM_ENCODER_1));
    jim_text(canvas, x0 + 4, y0 + 4, 1, word, on ? JIM_UI_TEXT : JIM_UI_DIM);
    jim_ui_note("reel.state", word, x0 + 4, y0 + 4, jim_text_width(1, word), JIM_GLYPH_H);
    jim_ui_note("reel.keys", keys, x0 + 4, y0 + 4, 1, 1);
    jim_ui_note("reel.end", ends[s->setting[1]], x0 + 4, y0 + 4, 1, 1);
}

const jim_module jim_test_reel = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_TAPE,
    .id = TEST_ID,
    .name = TEST_NAME,
    .state_size = sizeof(reel_state),
    .state_align = _Alignof(reel_state),
    .keys = JIM_MKEY_BIT(JIM_MKEY_REC) | JIM_MKEY_BIT(JIM_MKEY_PLAY) | JIM_MKEY_BIT(JIM_MKEY_STOP),
    .tracks = 4,
    .params = { { "value", 16384 } },
    .help = { "the core's test multitrack" },
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .animating = animating,
    .visual = visual,
    .settings = settings,
    .setting = setting,
};
