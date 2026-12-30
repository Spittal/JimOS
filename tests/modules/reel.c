/*
 * reel: the core's test multitrack (modules.h): a stand-in for a tape, where a core test needs the place filled. Four
 * tracks, all silent; the live sound passed on. It takes rec, play and stop (the core asks the transport for them
 * after each), and its picture says what the transport does and moves while it runs. Blue a value. Three settings
 * for the settings page (its speed, what its end does, kept in its state and said on its page; and an action, "clean
 * heads", done by a white press). With "history" (issue #127), a press of "clean heads" is a step, made from
 * background(): an undo puts it back to "ready", a redo cleans again; its page counts the steps that left the history.
 * Built with TEST_HUM ("reel hum", test.reel.hum): track 1 carries a 220 Hz square at -18 dBFS while the transport
 * runs, and nothing at rest: for a session that must hear a track (a mute scene, a send, a meter).
 * Built with TEST_PAIRS ("reel pairs", test.reel.pairs): eight tracks that link in pairs, for a session about a mixer's
 * linked strips. Track key n links or parts tracks 2n - 1 and 2n: it asks the tracks service (jim_tracks_link) and
 * asks again from background() until the core's word is its own, as a multitrack must. Its page says the word.
 * Built with TEST_NOISE ("reel noise", test.reel.noise): while the transport runs each of its four tracks carries
 * its own noise at half scale, the same from every start. With no mixer it sums them itself, as the tracks service
 * asks of a multitrack: the sum kept within 16 bits, added to the live sound. For a mixer's test that compares its
 * mix with a multitrack's own sum.
 */
#include "modules.h"

#include "jim/dsp/fixed.h"
#include "jim/gfx.h"
#include "jim/ui.h"

#ifndef TEST_ID
#define TEST_ID "test.reel"
#define TEST_NAME "reel"
#endif

typedef struct reel_state {
    const jim_transport_service *transport;
    const jim_tracks_service *tracks;
    const jim_history_service *history;
    uint32_t keys; /* rec, play and stop presses, counted */
    uint32_t hum; /* TEST_HUM: the square's phase; TEST_NOISE: the noise's last value */
    uint8_t setting[2];
    uint8_t cleaned; /* "clean heads" pressed */
    uint8_t step; /* cleaned, the step not yet made (background() makes it) */
    uint8_t gone; /* steps that left the history */
    uint8_t stereo; /* TEST_PAIRS: the pairs it wants linked (bit p: tracks 2p and 2p + 1) */
} reel_state;

static void init(void *state, const jim_module_config *config)
{
    reel_state *s = state;
    s->transport = config ? config->transport : 0;
    s->tracks = config ? config->tracks : 0;
    s->history = config ? config->history : 0;
}

static void handle_event(void *state, const jim_event *e)
{
    reel_state *s = state;
    s->keys += e->type == JIM_EVENT_KEY && e->velocity ? 1u : 0u;
    if (e->type == JIM_EVENT_SETTING && e->param < 2u) {
        s->setting[e->param] = (uint8_t)e->value;
    }
    if (e->type == JIM_EVENT_SETTING_PRESS && e->param == 2u && !s->cleaned) {
        s->cleaned = 1;
        s->step = 1;
    }
    if (e->type == JIM_EVENT_UNDO && (uint16_t)e->value == 1u) {
        s->cleaned = e->velocity ? 0u : 1u;
    }
    s->gone += e->type == JIM_EVENT_HISTORY_GONE ? 1u : 0u;
#ifdef TEST_PAIRS
    if (e->type == JIM_EVENT_KEY && e->velocity && e->param >= JIM_MKEY_T1 && e->param <= JIM_MKEY_T4) {
        s->stereo ^= (uint8_t)(1u << (e->param - JIM_MKEY_T1));
        (void)jim_tracks_link(s->tracks, s->stereo);
    }
#endif
}

static JIM_COLD void background(void *state)
{
    reel_state *s = state;
    if (s->step) { /* a step is made off the audio path */
        s->step = 0;
        (void)jim_history_step(s->history, 1, "clean heads");
    }
#ifdef TEST_PAIRS
    if (s->tracks && s->tracks->state->stereo != s->stereo) { /* an isolated one's request lands after the call */
        (void)jim_tracks_link(s->tracks, s->stereo);
    }
#endif
}

static const char *const speeds[] = { "slow", "fast", 0 };
static const char *const ends[] = { "stops", "loops", "falls off", 0 };
static const char *const cleans[] = { "ready", "cleaned", 0 };
static const jim_setting_info settings[] = {
    { "speed", speeds }, { "at the end", ends }, { "clean heads", cleans }, { 0, 0 }
};

static JIM_COLD uint32_t setting(const void *state, uint32_t index)
{
    const reel_state *s = state;
    return index < 2u ? s->setting[index] : index == 2u ? s->cleaned | JIM_SETTING_ACTION : 0u;
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *left, q31 *right, uint32_t frames)
{
    reel_state *s = state;
    const jim_tracks_status *tracks = s->tracks ? s->tracks->state : 0;
    uint16_t unsaid, *const silent = tracks && tracks->silent ? tracks->silent : &unsaid;
    *silent = tracks ? (uint16_t)((1u << tracks->lent) - 1u) : 0u;
    for (uint32_t t = 0; tracks && !tracks->silent && t < tracks->lent; t++) {
        for (uint32_t n = 0; n < frames; n++) {
            tracks->track[t][n] = 0;
        }
    }
#ifdef TEST_HUM
    if (tracks && tracks->lent && s->transport && s->transport->state->clock.running) {
        *silent &= 0xFFFEu;
        for (uint32_t n = 0; n < frames; n++) {
            s->hum += 21426275u; /* 220 Hz at 44.1 kHz */
            tracks->track[0][n] = (s->hum >> 31) ? (q31)0x10000000 : -(q31)0x10000000;
        }
    }
#else
    (void)s->hum;
#endif
#ifdef TEST_NOISE
    const int rolling = s->transport && s->transport->state->clock.running;
    const uint32_t lent = tracks ? tracks->lent : 0u;
    *silent &= rolling ? 0xFFF0u : 0xFFFFu;
    s->hum = rolling ? s->hum : 0u; /* at rest: the same noise from every start */
    for (uint32_t n = 0; n < frames; n++) {
        int32_t sum = 0;
        for (uint32_t t = 0; rolling && t < 4u; t++) {
            s->hum = s->hum * 1664525u + 1013904223u;
            const int32_t x = (int16_t)(s->hum >> 16) >> 1;
            if (t < lent) {
                tracks->track[t][n] = (q31)((uint32_t)x << 16);
            }
            sum += lent ? 0 : x; /* lent: a mixer sums them */
        }
        sum = sum > 32767 ? 32767 : sum < -32768 ? -32768 : sum;
        left[n] = q31_add_sat(in_left[n], (q31)((uint32_t)sum << 16));
        right[n] = q31_add_sat(in_right[n], (q31)((uint32_t)sum << 16));
    }
#else
    for (uint32_t n = 0; n < frames; n++) {
        left[n] = in_left[n];
        right[n] = in_right[n];
    }
#endif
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
    char gone[12];
    jim_decimal(gone, s->gone);
    jim_ui_note("reel.gone", gone, x0 + 4, y0 + 4, 1, 1);
#ifdef TEST_PAIRS
    char pairs[12];
    jim_decimal(pairs, s->tracks ? s->tracks->state->stereo : -1); /* the core's word, as a mixer reads it */
    jim_text(canvas, x0 + 4, y0 + 16, 1, pairs, JIM_UI_TEXT);
    jim_ui_note("reel.stereo", pairs, x0 + 4, y0 + 16, jim_text_width(1, pairs), JIM_GLYPH_H);
#endif
}

const jim_module jim_test_reel = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_MULTITRACK,
    .id = TEST_ID,
    .name = TEST_NAME,
    .state_size = sizeof(reel_state),
    .state_align = _Alignof(reel_state),
#ifdef TEST_PAIRS
    .keys = JIM_MKEY_BIT(JIM_MKEY_REC) | JIM_MKEY_BIT(JIM_MKEY_PLAY) | JIM_MKEY_BIT(JIM_MKEY_STOP) |
            JIM_MKEY_BIT(JIM_MKEY_T1) | JIM_MKEY_BIT(JIM_MKEY_T2) | JIM_MKEY_BIT(JIM_MKEY_T3) | JIM_MKEY_BIT(JIM_MKEY_T4),
    .tracks = 8,
#else
    .keys = JIM_MKEY_BIT(JIM_MKEY_REC) | JIM_MKEY_BIT(JIM_MKEY_PLAY) | JIM_MKEY_BIT(JIM_MKEY_STOP),
    .tracks = 4,
#endif
    .background = background,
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
