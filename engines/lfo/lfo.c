/*
 * The LFO (M5, docs/plans/m5-effects.md): a modulator (ABI 6). The host calls modulate() once a period (ADR 0009:
 * every 32 frames), adds the offset it returns to the parameter it targets (params 2 and 3, the host's), and sends the
 * sum as an ordinary parameter event. The LFO itself is a phase and a shape:
 *
 *   phase    advances `frames` x the rate's increment each call (2^32 a cycle); 0.05 Hz x 400^v: to 20 Hz
 *            synced (a clock and sync on), it follows the clock instead: at each new block of the clock, the phase is
 *            where the clock is in the cycle (a whole number of the division's ticks), and between, it advances at the
 *            tempo's rate. A note doesn't restart it.
 *   shape    of phase + the start phase: sine, triangle, saw up, saw down, square (each from 0 at phase 0, rising
 *            but the saw down, falling, and the square, high), random (a new value each cycle, held)
 *   offset   shape x depth, depth -1..+1 (the OP-1 tremolo's negative amounts, guide v2.2 p48)
 *
 * Retrigger "note": the phase restarts at each NOTE_ON (the host sends a channel's notes to its modulators); "free"
 * (the OP-1's "F", p50) doesn't. Everything here runs once a period, not per sample: tens of cycles a call.
 */
#include "jim/engines/lfo.h"

#include <stddef.h>

#include "jim/dsp/osc_sine.h"

#define LOG2_INC_MIN 802786    /* log2(0.05 Hz as a phase increment a frame, 2^32 x 0.05 / 44100), Q16 */
#define RATE_PER_STEP 35405    /* log2(400) / 16, Q16: a control's v times it >> 11 is v x log2(400) >> 15 */
#define RANDOM_A 1664525u
#define RANDOM_C 1013904223u

static const char *const sync_choices[] = { "off", "4 bars", "2 bars", "1 bar", "1/2", "1/4", "1/8", "1/16", "1/32",
                                            NULL };
#define SYNC_STEPS 8 /* after "off" */
static const uint16_t sync_ticks[SYNC_STEPS] = { 0, 0, 0, 192, 96, 48, 24, 12 }; /* bars: beats_per_bar x 96 x n */
static const uint8_t sync_bars[SYNC_STEPS] = { 4, 2, 1, 0, 0, 0, 0, 0 };
static const char *const shape_choices[] = { "sine", "triangle", "saw up", "saw down", "square", "random", NULL };
#define SHAPES 6
static const char *const retrigger_choices[] = { "free", "note", NULL };

typedef struct lfo_state {
    const jim_clock *clock;
    jim_phase phase;
    uint32_t increment;   /* a frame, free running */
    jim_phase start;      /* the start phase */
    q15 depth;            /* -Q15_MAX..Q15_MAX */
    q15 held;             /* random's value this cycle */
    uint32_t seed;
    uint32_t seen_tick, seen_fraction; /* the clock when last read: a change is a new block */
    uint32_t synced_increment;
    uint32_t seen_frames_per_tick;
    uint8_t sync, shape, retrigger;
    uint8_t locked;       /* the phase has followed the clock at least once */
} lfo_state;

/* ---- exp2 (as the drumsynth's: a 33-point table, interpolated) ---- */

static const uint32_t exp2_table[33] = {
    1073741824, 1097253708, 1121280436, 1145833280, 1170923762, 1196563654, 1222764986, 1249540052, 1276901417,
    1304861917, 1333434672, 1362633090, 1392470869, 1422962010, 1454120821, 1485961921, 1518500250, 1551751076,
    1585730000, 1620452965, 1655936265, 1692196547, 1729250827, 1767116489, 1805811301, 1845353420, 1885761398,
    1927054196, 1969251188, 2012372174, 2056437387, 2101467502, 2147483648u,
};

/* 2^(x / 65536) as an integer, x in [0, 31 << 16) (within 6e-5). */
static uint32_t exp2_u32(int32_t x)
{
    x = x < 0 ? 0 : x > (31 << 16) - 1 ? (31 << 16) - 1 : x;
    uint32_t f = (uint32_t)x & 0xFFFFu, i = f >> 11, r = f & 2047u;
    uint32_t v = exp2_table[i] + ((((exp2_table[i + 1u] - exp2_table[i]) >> 5) * r) >> 6);
    uint32_t octave = (uint32_t)x >> 16;
    return octave >= 30u ? v << (octave - 30u) : v >> (30u - octave);
}

/* ---- the controls ---- */

/* A choice's index from its value: the host sends i * Q15_MAX / (n - 1) for the i-th of n (jim/module.h). */
static uint8_t choice(q15 v, uint32_t n)
{
    return (uint8_t)(((uint32_t)v * (n - 1u) + 16384u) >> 15);
}

static void set_param(lfo_state *s, uint8_t index, q15 v)
{
    v = v < 0 ? 0 : v;
    switch (index) {
    case JIM_LFO_PARAM_RATE: s->increment = exp2_u32(LOG2_INC_MIN + ((v * RATE_PER_STEP) >> 11)); break;
    case JIM_LFO_PARAM_DEPTH: {
        int32_t d = ((int32_t)v - 16384) * 2; /* the middle is 0 */
        s->depth = (q15)(d > Q15_MAX ? Q15_MAX : d < -Q15_MAX ? -Q15_MAX : d);
        break;
    }
    case JIM_LFO_PARAM_SYNC:
        s->sync = choice(v, SYNC_STEPS + 1u);
        s->locked = 0;
        break;
    case JIM_LFO_PARAM_SHAPE: s->shape = choice(v, SHAPES); break;
    case JIM_LFO_PARAM_RETRIGGER: s->retrigger = choice(v, 2u); break;
    case JIM_LFO_PARAM_PHASE: s->start = (jim_phase)v << 17; break; /* Q15_MAX: just short of a whole cycle */
    default: break;
    }
}

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    lfo_state *s = state;
    s->clock = config->state ? &config->state->transport.clock : NULL;
    s->seed = 22222u;
    for (uint8_t i = 0; i < JIM_PARAM_COUNT; i++) {
        if (jim_engine_lfo.params[i].name != NULL) {
            set_param(s, i, jim_engine_lfo.params[i].initial);
        }
    }
}

static void handle_event(void *state, const jim_event *event)
{
    lfo_state *s = state;
    if (event->type == JIM_EVENT_PARAM) {
        set_param(s, event->param, event->value);
    } else if (event->type == JIM_EVENT_NOTE_ON && s->retrigger && !(s->sync && s->clock != NULL)) {
        s->phase = 0;
    }
}

/* ---- the shapes ---- */

/* The shape at phase p, Q15. */
static q15 shape_at(const lfo_state *s, jim_phase p)
{
    switch (s->shape) {
    case JIM_LFO_TRIANGLE: {
        uint32_t q = p + 0x40000000u; /* from 0, rising: fold a quarter on */
        uint32_t a = (q & 0x80000000u) ? 0u - q : q;
        int32_t v = (int32_t)(a >> 15) - 32768;
        return (q15)(v > Q15_MAX ? Q15_MAX : v);
    }
    case JIM_LFO_SAW_UP: return (q15)((int32_t)p >> 16);
    case JIM_LFO_SAW_DOWN: {
        int32_t v = -((int32_t)p >> 16);
        return (q15)(v > Q15_MAX ? Q15_MAX : v);
    }
    case JIM_LFO_SQUARE: return p < 0x80000000u ? Q15_MAX : -Q15_MAX;
    case JIM_LFO_RANDOM: return s->held;
    default: return jim_sine_q15_at(p);
    }
}

/* ---- the clock ---- */

/* The cycle in ticks of the sync choice (0: none). */
static uint32_t cycle_ticks(const lfo_state *s, const jim_clock *c)
{
    uint32_t i = s->sync - 1u;
    uint32_t beats = c->beats_per_bar != 0u ? c->beats_per_bar : 4u;
    return sync_bars[i] != 0u ? (uint32_t)sync_bars[i] * beats * JIM_PPQN : sync_ticks[i];
}

/* Synced: at a new block of the clock, the phase is where the clock is in the cycle; between, it moves at the
 * tempo's rate. Two divisions at a new block (a few hundred cycles; once a block at most). */
static void follow(lfo_state *s, const jim_clock *c, uint32_t frames)
{
    uint32_t ticks = cycle_ticks(s, c);
    uint32_t per_tick = 0xFFFFFFFFu / ticks; /* a tick's share of a cycle, 2^32 a cycle */
    if (c->frames_per_tick_q16 != s->seen_frames_per_tick) {
        s->seen_frames_per_tick = c->frames_per_tick_q16;
        uint32_t frames_per_tick_q8 = c->frames_per_tick_q16 >> 8;
        s->synced_increment = frames_per_tick_q8 != 0u ? (per_tick / frames_per_tick_q8) << 8 : 0u;
    }
    if (!s->locked || c->tick != s->seen_tick || c->tick_fraction != s->seen_fraction) {
        s->seen_tick = c->tick;
        s->seen_fraction = c->tick_fraction;
        s->locked = 1;
        s->phase = (c->tick % ticks) * per_tick + (c->tick_fraction >> 16) * (per_tick >> 16);
    }
    s->phase += s->synced_increment * frames;
}

static q15 modulate(void *state, uint32_t frames)
{
    lfo_state *s = state;
    jim_phase before = s->phase;
    const jim_clock *c = s->clock;
    if (s->sync != 0u && c != NULL && c->frames_per_tick_q16 != 0u) {
        follow(s, c, frames);
    } else {
        s->phase += s->increment * frames;
    }
    if (s->phase < before) { /* a new cycle: random's new value */
        s->seed = s->seed * RANDOM_A + RANDOM_C;
        s->held = (q15)(s->seed >> 16);
    }
    return q31_to_q15(q15_mul_q31(shape_at(s, s->phase + s->start), s->depth));
}

static void process(void *state, const q31 *in_l, const q31 *in_r, q31 *out_l, q31 *out_r, uint32_t frames)
{
    (void)state, (void)in_l, (void)in_r, (void)out_l, (void)out_r, (void)frames; /* no audio (jim/module.h) */
}

const jim_module jim_engine_lfo = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_MODULATOR,
    .listed = { JIM_LFO_PARAM_RATE + 1, JIM_LFO_PARAM_DEPTH + 1, 0 }, /* the modulators list's bars: blue, green */
    .id = "org.jimos.lfo",
    .name = "lfo",
    .state_size = sizeof(lfo_state),
    .state_align = _Alignof(lfo_state),
    .params = {
        [JIM_LFO_PARAM_RATE] = { "rate", 16000 },   /* about 0.9 Hz */
        [JIM_LFO_PARAM_DEPTH] = { "depth", 24576 }, /* +50% */
        [JIM_LFO_PARAM_SYNC] = { "sync", 0 },
        [JIM_LFO_PARAM_SHAPE] = { "shape", 0 },
        [JIM_LFO_PARAM_RETRIGGER] = { "retrigger", 0 },
        [JIM_LFO_PARAM_PHASE] = { "phase", 0 },
    },
    .choices = {
        [JIM_LFO_PARAM_SYNC] = sync_choices,
        [JIM_LFO_PARAM_SHAPE] = shape_choices,
        [JIM_LFO_PARAM_RETRIGGER] = retrigger_choices,
    },
    .help = { "moves the parameter on white and orange", "depth: the middle is none, below it inverts" },
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .modulate = modulate,
};
