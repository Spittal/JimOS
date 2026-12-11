/*
 * The follower (E356): an envelope follower, a modulator (docs/modules.md, the modulator type). Once a chunk the core
 * calls modulate(); the follower reads how loud its source was from the levels service (config->levels, the capability
 * "levels": a peak a chunk of the live sound and of each tape track), follows it with an envelope, and returns the
 * envelope times the amount as the offset the core adds to its target (white and orange: the core's, as for the LFO).
 *
 *   level     the source's peak (0-32767), times the gain (0 to +24 dB), at most full scale
 *   envelope  a one-pole follower in Q31: toward the level at the attack's speed while below it, at the release's while
 *             above. Over `frames` frames at a constant level it moves (level - envelope) x (1 - 2^(-frames x rate)),
 *             with rate = log2(e) / (the time in frames): the time is the time constant (63 % of the way). Computed
 *             once a call, not per frame, so the result is the same however the frames are cut into calls (within a
 *             rounding of the exponent: tests).
 *   offset    envelope x amount, -Q15_MAX..Q15_MAX: 0 in silence, the whole amount at full level
 *
 * The service's levels are the chunk before's (the core measures a chunk after making it; a modulator runs at a chunk's
 * start): 1.5 ms late, below the shortest attack.
 *
 * Its page (docs/drawing.md): the UI kit's blocks under a picture of the last 2.2 s scrolling right to left, the
 * source's level as faded blue columns (blue chooses the source) and the envelope as a green line (green its amount),
 * on a decibel scale (48 dB), the newest on the right with a dot where it is now.
 */
#include "jim/engines/follower.h"

#include "jim/dsp/curve.h"
#include "jim/gfx.h"
#include "jim/path.h"
#include "jim/ui.h"

#define STATE_VERSION 1u
#define SOURCES (JIM_TRACKS_MAX + 1u) /* the live sound and up to 16 tracks */
/* The times (log2 of frames at 44.1 kHz, Q16): the attack 1 ms (44.1 frames) x 1000, the release 10 ms x 500 */
#define ATTACK_LOG2_BASE 358003u  /* log2(44.1) */
#define ATTACK_LOG2_RANGE 653117u /* log2(1000) */
#define RELEASE_LOG2_BASE 575710u /* log2(441) */
#define RELEASE_LOG2_RANGE 587580u /* log2(500) */
#define LOG2_LOG2_E 34653u        /* log2(log2(e)), Q16 */
#define GAIN_OCTAVES 261247u      /* 24 dB in octaves (24 / 6.0206), Q16 */
#define CALL_MAX 256u             /* frames a step at most: frames x the fastest rate stays within 32 bits */

typedef struct follower_state {
    const jim_levels_status *levels; /* the core's (not into this state): kept from init */
    q31 envelope;                    /* 0..Q31_MAX */
    uint32_t attack_rate, release_rate; /* octaves a frame, Q28 */
    uint32_t gain_q12;               /* 4096 = 0 dB */
    q15 amount;                      /* -Q15_MAX..Q15_MAX */
    q15 attack, release, gain;       /* the knobs, as sent */
    uint8_t source;                  /* FOLLOWER_LIVE, or the track's number */
    uint8_t head;                    /* the picture's next point */
    uint16_t level;                  /* the last level read, gained */
    uint16_t held;                   /* the loudest since the picture's last point */
    uint16_t step;                   /* frames since the picture's last point */
    uint16_t history_level[FOLLOWER_HISTORY]; /* the picture's: written here, read by visual() behind it */
    uint16_t history_envelope[FOLLOWER_HISTORY];
} follower_state;

/* What save() keeps: what the host's values don't (the source is endless). */
typedef struct follower_saved {
    uint8_t source;
    uint8_t reserved[3];
} follower_saved;

/* 2^(x / 65536) as an integer, x below 32 << 16 (jim_curve_exp2_q16's fraction, shifted by the whole octaves). */
static uint32_t exp2_int(uint32_t x)
{
    const uint32_t e = jim_curve_exp2_q16(x & 0xFFFFu), octaves = x >> 16; /* 65536..131071 */
    return octaves >= 16u ? e << (octaves - 16u) : e >> (16u - octaves);
}

/* A knob's place along an exponential range, log2 Q16: base + range x v / Q15_MAX. */
static uint32_t along(uint32_t base, uint32_t range, q15 v)
{
    const uint32_t k = v < 0 ? 0u : (uint32_t)v;
    return base + ((k * (range >> 4) / (uint32_t)Q15_MAX) << 4); /* range under 2^20: within 32 bits */
}

/* A time (log2 of its frames, Q16) as a rate: log2(e) / frames, octaves a frame, Q28. */
static uint32_t rate_of(uint32_t log2_frames)
{
    return exp2_int((28u << 16) + LOG2_LOG2_E - log2_frames);
}

/* 2^(-x), x octaves in Q16, as Q31: 1 at 0, nothing past 31 octaves. */
static q31 fall(uint32_t x)
{
    if (x == 0u) {
        return Q31_MAX;
    }
    const uint32_t whole = (x + 0xFFFFu) >> 16; /* at least 1 */
    if (whole > 31u) {
        return 0;
    }
    const uint32_t e = jim_curve_exp2_q16((whole << 16) - x); /* 2^(whole - x) x 65536, 65536..131071 */
    return (q31)((e << 15) >> whole);
}

static void set_param(follower_state *s, uint8_t index, q15 v)
{
    v = v < 0 ? 0 : v;
    switch (index) {
    case FOLLOWER_PARAM_SOURCE: s->source = (uint8_t)(((uint32_t)v * JIM_TRACKS_MAX + 16383u) / (uint32_t)Q15_MAX); break;
    case FOLLOWER_PARAM_AMOUNT: {
        const int32_t d = ((int32_t)v - 16384) * 2; /* the middle is none */
        s->amount = (q15)(d > Q15_MAX ? Q15_MAX : d < -Q15_MAX ? -Q15_MAX : d);
        break;
    }
    case FOLLOWER_PARAM_ATTACK:
        s->attack = v;
        s->attack_rate = rate_of(along(ATTACK_LOG2_BASE, ATTACK_LOG2_RANGE, v));
        break;
    case FOLLOWER_PARAM_RELEASE:
        s->release = v;
        s->release_rate = rate_of(along(RELEASE_LOG2_BASE, RELEASE_LOG2_RANGE, v));
        break;
    case FOLLOWER_PARAM_GAIN:
        s->gain = v;
        s->gain_q12 = exp2_int(along(12u << 16, GAIN_OCTAVES, v));
        break;
    default: break;
    }
}

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    follower_state *s = state;
    s->levels = config->levels ? config->levels->state : 0;
    for (uint8_t i = 0; i < JIM_PARAM_COUNT; i++) {
        if (jim_engine_follower.params[i].name != 0 && !(jim_engine_follower.endless & (1u << i))) {
            set_param(s, i, jim_engine_follower.params[i].initial);
        }
    }
}

static JIM_COLD uint32_t save(const void *state, void *out, uint32_t max)
{
    const follower_state *s = state;
    if (max < sizeof(follower_saved)) {
        return 0;
    }
    *(follower_saved *)out = (follower_saved){ .source = s->source };
    return sizeof(follower_saved);
}

static JIM_COLD int load(void *state, const void *in, uint32_t bytes, uint16_t version)
{
    follower_state *s = state;
    if (version != STATE_VERSION || bytes < sizeof(follower_saved) || in == 0) {
        return -1;
    }
    const follower_saved *i = in;
    s->source = i->source < SOURCES ? i->source : (uint8_t)FOLLOWER_LIVE;
    return 0;
}

/* The tracks the source may be: the tape's, as the service measures them (0: none placed, or no mixer). */
static uint32_t tracks_of(const follower_state *s)
{
    return s->levels ? s->levels->tracks : 0u;
}

static void handle_event(void *state, const jim_event *event)
{
    follower_state *s = state;
    if (event->type == JIM_EVENT_PARAM) {
        set_param(s, event->param, event->value);
    } else if (event->type == JIM_EVENT_TURN && event->param == FOLLOWER_PARAM_SOURCE) {
        const int32_t tracks = (int32_t)tracks_of(s), top = tracks > s->source ? tracks : s->source;
        const int32_t to = (int32_t)s->source + event->value; /* a source a detent: live, track 1, 2 ... */
        s->source = (uint8_t)(to < 0 ? 0 : to > top ? top : to);
    }
}

/* The source's level now, gained: 0..32767. */
static uint32_t level_of(const follower_state *s)
{
    const jim_levels_status *l = s->levels;
    if (!l) {
        return 0;
    }
    const uint32_t raw = s->source == FOLLOWER_LIVE ? l->live : s->source <= l->tracks ? l->track[s->source - 1u] : 0u;
    const uint32_t gained = (raw * s->gain_q12) >> 12; /* 32767 x 16.0 x 4096: within 32 bits */
    return gained > 32767u ? 32767u : gained;
}

static q15 modulate(void *state, uint32_t frames)
{
    follower_state *s = state;
    const uint32_t level = level_of(s);
    const q31 target = (q31)(level << 16);
    const uint32_t rate = target > s->envelope ? s->attack_rate : s->release_rate; /* it never crosses the target */
    for (uint32_t left = frames; left;) {
        const uint32_t n = left < CALL_MAX ? left : CALL_MAX;
        s->envelope = target + q31_mul_q31(s->envelope - target, fall((n * rate) >> 12));
        left -= n;
    }
    /* the picture's points: the loudest level and the envelope every FOLLOWER_STEP frames */
    s->level = (uint16_t)level;
    s->held = (uint16_t)(level > s->held ? level : s->held);
    s->step = (uint16_t)(s->step + frames);
    if (s->step >= FOLLOWER_STEP) {
        s->step = (uint16_t)(s->step - FOLLOWER_STEP < FOLLOWER_STEP ? s->step - FOLLOWER_STEP : 0u);
        s->history_level[s->head] = s->held;
        s->history_envelope[s->head] = (uint16_t)(s->envelope >> 16);
        s->head = (uint8_t)(s->head + 1u < FOLLOWER_HISTORY ? s->head + 1u : 0u);
        s->held = 0;
    }
    return q31_to_q15(q31_mul_q15(s->envelope, s->amount));
}

/* ---- the page ---- */

#define BLUE_FADED JIM_RGB(0x22, 0x35, 0x60) /* blue (the source's) at 0.375 (docs/drawing.md's tints) */
#define GREEN JIM_RGB(0x1f, 0xe3, 0x9a)      /* green: the amount's */
#define GREEN_FADED JIM_RGB(0x0b, 0x55, 0x3a)
#define DECIBELS_OCTAVES 8                   /* the picture's scale: 48 dB, 8 octaves of level */

/* log2 of a level (1..32767), Q8; 0 for silence. */
static JIM_COLD int32_t log2_q8(uint32_t x)
{
    if (!x) {
        return 0;
    }
    int32_t b = 0;
    while (x >> (b + 1)) {
        b++;
    }
    return b * 256 + (int32_t)(((x << (31 - b)) >> 23) & 0xFFu);
}

/* A level's height in a picture `h` (JIM_SUB units) tall, on a scale of 48 dB below full. */
static JIM_COLD int32_t height_of(uint32_t level, int32_t h)
{
    const int32_t above = log2_q8(level) - (15 - DECIBELS_OCTAVES) * 256;
    return above <= 0 ? 0 : above * h / (DECIBELS_OCTAVES * 256);
}

static JIM_COLD void time_text(char *text, uint32_t max, uint32_t us)
{
    char n[12];
    const uint32_t tenths_ms = (us + 50u) / 100u;
    if (tenths_ms < 100u) { /* 1.0ms .. 9.9ms */
        jim_decimal(text, (int32_t)(tenths_ms / 10u));
        jim_str_append(text, (int)max, ".");
        jim_decimal(n, (int32_t)(tenths_ms % 10u));
        jim_str_append(text, (int)max, n);
        jim_str_append(text, (int)max, "ms");
    } else if ((tenths_ms + 5u) / 10u < 1000u) { /* 10ms .. 999ms */
        jim_decimal(text, (int32_t)((tenths_ms + 5u) / 10u));
        jim_str_append(text, (int)max, "ms");
    } else { /* 1.0s .. 5.0s */
        const uint32_t tenths_s = (tenths_ms + 500u) / 1000u;
        jim_decimal(text, (int32_t)(tenths_s / 10u));
        jim_str_append(text, (int)max, ".");
        jim_decimal(n, (int32_t)(tenths_s % 10u));
        jim_str_append(text, (int)max, n);
        jim_str_append(text, (int)max, "s");
    }
}

/* A time knob in microseconds: base_us x 2^(range x v / Q15_MAX). */
static JIM_COLD uint32_t knob_us(uint32_t base_us, uint32_t range, q15 v)
{
    const uint32_t x = along(0u, range, v);
    const uint32_t us = base_us * jim_curve_exp2_q16(x & 0xFFFFu); /* 10 ms x 2^17 at most: within 32 bits */
    return us >> (16u - (x >> 16));                                  /* at most 9 octaves */
}

static JIM_COLD int show(const void *state, uint32_t param, char *text, uint32_t max)
{
    const follower_state *s = state;
    char n[12];
    switch (param) {
    case FOLLOWER_PARAM_SOURCE: {
        if (s->source == FOLLOWER_LIVE) {
            jim_str_copy(text, (int)max, "live");
        } else {
            jim_str_copy(text, (int)max, "track ");
            jim_decimal(n, s->source);
            jim_str_append(text, (int)max, n);
        }
        const uint32_t tracks = tracks_of(s), top = tracks > s->source ? tracks : s->source;
        return top ? (int)(s->source * 1000u / top) : 0;
    }
    case FOLLOWER_PARAM_AMOUNT: {
        const int32_t pc = s->amount * 100 / Q15_MAX;
        text[0] = pc > 0 ? '+' : pc < 0 ? '-' : 0;
        text[1] = 0;
        jim_decimal(n, pc < 0 ? -pc : pc);
        jim_str_append(text, (int)max, n);
        jim_str_append(text, (int)max, "%");
        return (s->amount + Q15_MAX) * 500 / Q15_MAX;
    }
    case FOLLOWER_PARAM_ATTACK:
        time_text(text, max, knob_us(1000u, ATTACK_LOG2_RANGE, s->attack));
        return s->attack * 1000 / Q15_MAX;
    case FOLLOWER_PARAM_RELEASE:
        time_text(text, max, knob_us(10000u, RELEASE_LOG2_RANGE, s->release));
        return s->release * 1000 / Q15_MAX;
    case FOLLOWER_PARAM_GAIN:
        text[0] = '+';
        jim_decimal(text + 1, (s->gain * 24 + Q15_MAX / 2) / Q15_MAX);
        jim_str_append(text, (int)max, "db");
        return s->gain * 1000 / Q15_MAX;
    default: return -2;
    }
}

static JIM_COLD void visual(const void *state, const struct jim_canvas *canvas, int x0, int y0, int x1, int y1)
{
    const follower_state *s = state;
    const jim_canvas *c = canvas;
    const int top = y0 + 6, bottom = y1 - 4; /* the scale's 0 dB and -48 dB */
    const int32_t h = (bottom - top) * JIM_SUB;
    const int w = x1 - x0 - 12;              /* room on the right for the dot */
    const int column = w / (int)FOLLOWER_HISTORY > 1 ? w / (int)FOLLOWER_HISTORY : 1;
    const int left = x1 - 12 - column * (int)FOLLOWER_HISTORY;
    const uint32_t head = s->head; /* the oldest point: modulate() writes ahead of it */
    jim_fill(c, left, bottom, x1 - 6, bottom + 1, JIM_UI_LINE); /* -48 dB and below */
    for (int db = 1; db < 4; db++) {                          /* -12, -24, -36 dB, faint */
        const int y = top + (bottom - top) * db / 4;
        for (int x = left; x < x1 - 8; x += 6) {
            jim_fill(c, x, y, x + 2, y + 1, JIM_UI_LINE);
        }
    }
    /* the source's level: a column a point, oldest on the left */
    for (uint32_t i = 0; i < FOLLOWER_HISTORY; i++) {
        const uint32_t k = (head + i) % FOLLOWER_HISTORY;
        const int32_t y = height_of(s->history_level[k], h) / JIM_SUB;
        if (y > 0) {
            const int x = left + (int)i * column;
            jim_fill(c, x, bottom - y, x + (column > 1 ? column - 1 : 1), bottom, BLUE_FADED);
        }
    }
    /* the envelope: a green line through the points, on to where it is now */
    jim_path p;
    jim_path_begin(&p, 0, 0);
    for (uint32_t i = 0; i < FOLLOWER_HISTORY; i++) {
        const uint32_t k = (head + i) % FOLLOWER_HISTORY;
        const int x = (left + (int)i * column) * JIM_SUB + column * JIM_SUB / 2;
        const int y = bottom * JIM_SUB - height_of(s->history_envelope[k], h);
        if (i) {
            jim_line_to(&p, x, y);
        } else {
            jim_move(&p, x, y);
        }
    }
    const int now_x = (x1 - 6) * JIM_SUB, now_y = bottom * JIM_SUB - height_of((uint32_t)s->envelope >> 16, h);
    jim_line_to(&p, now_x, now_y);
    jim_style style = JIM_STYLE(s->amount ? GREEN : GREEN_FADED); /* no amount: it moves nothing */
    style.width = 22;
    style.join = JIM_JOIN_BEVEL;
    jim_stroke(c, &p, &style);
    jim_path dot;
    jim_path_begin(&dot, 0, 0);
    jim_circle(&dot, now_x, now_y, 3 * JIM_SUB);
    jim_fill_path(c, &dot, s->amount ? GREEN : GREEN_FADED, 256);
    char text[12];
    jim_decimal(text, (int32_t)(((uint32_t)s->envelope >> 16) * 100u / 32767u));
    jim_ui_note("follower.envelope", text, x1 - 12, y0, 12, y1 - y0);
    jim_decimal(text, s->level);
    jim_ui_note("follower.level", text, left, y0, x1 - left, y1 - y0);
}

static JIM_COLD int animating(const void *state)
{
    (void)state;
    return 1; /* the picture scrolls */
}

const jim_module jim_engine_follower = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_MODULATOR,
    .listed = { FOLLOWER_PARAM_ATTACK + 1, FOLLOWER_PARAM_AMOUNT + 1, 0 }, /* the modulators list's bars: blue, green */
    .id = "org.jimos.follower",
    .name = "follower",
    .state_size = sizeof(follower_state),
    .state_align = _Alignof(follower_state),
    .endless = 1u << FOLLOWER_PARAM_SOURCE,
    .state_version = STATE_VERSION,
    .params = {
        [FOLLOWER_PARAM_SOURCE] = { "source", 0 },
        [FOLLOWER_PARAM_AMOUNT] = { "amount", 24576 },  /* +50% */
        [FOLLOWER_PARAM_ATTACK] = { "attack", 9487 },   /* 7.4 ms */
        [FOLLOWER_PARAM_RELEASE] = { "release", 13107 }, /* 120 ms */
        [FOLLOWER_PARAM_GAIN] = { "gain", 0 },          /* 0 dB */
    },
    .help = { "moves the parameter on white and orange", "by how loud the live sound or a tape track is",
              "amount: the middle is none, below it inverts" },
    .init = init,
    .handle_event = handle_event,
    .modulate = modulate,
    .save = save,
    .load = load,
    .animating = animating,
    .visual = visual,
    .show = show,
};
