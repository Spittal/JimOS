/*
 * The LFO (M5, docs/plans/m5-effects.md): a modulator (ABI 6). The host calls modulate() once a period (ADR 0009:
 * every 32 frames), adds the offset it returns to the parameter it targets (params 2 and 3, the host's), and sends the
 * sum as an ordinary parameter event. The LFO itself is a phase and a shape:
 *
 *   phase    advances `frames` x the rate's increment each call (2^32 a cycle); 0.05 Hz x 400^v: to 20 Hz
 *            synced (green's click), it follows the clock instead: at each new block of the clock, the phase is
 *            where the clock is in the cycle (a whole number of the division's ticks), and between, it advances at the
 *            tempo's rate. A note doesn't restart it.
 *   shape    of phase + the start phase: sine, triangle, saw up, saw down, square (each from 0 at phase 0, rising
 *            but the saw down, falling, and the square, high), random (a value each cycle, held: a hash of the
 *            cycle's number, so the picture can show the cycles before and after)
 *   offset   shape x depth, depth -1..+1 (the OP-1 tremolo's negative amounts, guide v2.2 p48)
 *
 * Speed is endless (the owner, 2026-12-07: green is speed, its click tempo sync): turned, it steps the free rate a
 * hundredth of its range a detent, or, synced, the division one a detent; the module keeps both (save, load).
 *
 * Retrigger "note": the phase restarts at each NOTE_ON (the host sends a channel's notes to its modulators); "free"
 * (the OP-1's "F", p50) doesn't. Everything here runs once a period, not per sample: tens of cycles a call.
 *
 * Its page (the owner, 2026-12-07): the UI kit's blocks, shape, speed, the host's target and its parameter, under a
 * picture of the wave scrolling right to left past a red line, where it is now; synced, the beats and bars scroll
 * past with it.
 */
#include "jim/engines/lfo.h"

#include <stddef.h>

#include "jim/dsp/osc_sine.h"
#include "jim/gfx.h"
#include "jim/path.h"
#include "jim/ui.h"

#define LOG2_INC_MIN 802786    /* log2(0.05 Hz as a phase increment a frame, 2^32 x 0.05 / 44100), Q16 */
#define RATE_PER_STEP 35405    /* log2(400) / 16, Q16: a control's v times it >> 11 is v x log2(400) >> 15 */
#define RATE_STEP 328          /* a detent of speed, free: a hundredth of the rate's range */
#define RATE_START 16000       /* about 0.9 Hz */
#define STATE_VERSION 1u

static const char *const division_names[JIM_LFO_DIVISIONS] = { "4 bars", "2 bars", "1 bar", "1/2", "1/4", "1/8",
                                                                "1/16", "1/32" };
static const uint16_t sync_ticks[JIM_LFO_DIVISIONS] = { 0, 0, 0, 192, 96, 48, 24, 12 }; /* bars: beats_per_bar x 96 x n */
static const uint8_t sync_bars[JIM_LFO_DIVISIONS] = { 4, 2, 1, 0, 0, 0, 0, 0 };
static const char *const shape_choices[] = { "sine", "triangle", "saw up", "saw down", "square", "random", NULL };
#define SHAPES 6
static const char *const retrigger_choices[] = { "free", "note", NULL };

typedef struct lfo_state {
    const jim_clock *clock;
    jim_phase phase;
    uint32_t increment;   /* a frame, free running */
    jim_phase start;      /* the start phase */
    q15 depth;            /* -Q15_MAX..Q15_MAX */
    q15 rate;             /* the free rate, 0..Q15_MAX (0.05 Hz to 20 Hz) */
    q15 held;             /* random's value this cycle */
    uint32_t cycle;       /* cycles begun: random's value is a hash of it */
    uint32_t seen_tick, seen_fraction; /* the clock when last read: a change is a new block */
    uint32_t synced_increment;
    uint32_t seen_frames_per_tick;
    uint8_t synced;       /* green's click: following the clock */
    uint8_t division;     /* synced: 0..JIM_LFO_DIVISIONS-1 */
    uint8_t shape, retrigger;
    uint8_t locked;       /* the phase has followed the clock at least once */
} lfo_state;

/* What save() keeps: what the host's values don't (speed is endless). */
typedef struct lfo_saved {
    int16_t rate;
    uint8_t synced, division;
} lfo_saved;

/* Random's value for a cycle: a hash of its number (lowbias32), the same in the picture as heard. */
static q15 random_of(uint32_t cycle)
{
    uint32_t x = cycle * 0x9E3779B9u + 22222u;
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    return (q15)(x >> 16);
}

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

static void set_rate(lfo_state *s, int32_t v)
{
    s->rate = (q15)(v < 0 ? 0 : v > Q15_MAX ? Q15_MAX : v);
    s->increment = exp2_u32(LOG2_INC_MIN + ((s->rate * RATE_PER_STEP) >> 11));
}

static void set_param(lfo_state *s, uint8_t index, q15 v)
{
    v = v < 0 ? 0 : v;
    switch (index) {
    case JIM_LFO_PARAM_SPEED: set_rate(s, v); break;
    case JIM_LFO_PARAM_DEPTH: {
        int32_t d = ((int32_t)v - 16384) * 2; /* the middle is 0 */
        s->depth = (q15)(d > Q15_MAX ? Q15_MAX : d < -Q15_MAX ? -Q15_MAX : d);
        break;
    }
    case JIM_LFO_PARAM_SHAPE: s->shape = choice(v, SHAPES); break;
    case JIM_LFO_PARAM_RETRIGGER: s->retrigger = choice(v, 2u); break;
    case JIM_LFO_PARAM_PHASE: s->start = (jim_phase)v << 17; break; /* Q15_MAX: just short of a whole cycle */
    default: break;
    }
}

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    lfo_state *s = state;
    s->clock = config->transport ? &config->transport->state->clock : NULL;
    s->division = JIM_LFO_DIVISION_START;
    set_rate(s, RATE_START);
    for (uint8_t i = 0; i < JIM_PARAM_COUNT; i++) {
        if (jim_engine_lfo.params[i].name != NULL && !(jim_engine_lfo.endless & (1u << i))) {
            set_param(s, i, jim_engine_lfo.params[i].initial);
        }
    }
    s->held = random_of(0);
}

static JIM_COLD uint32_t save(const void *state, void *out, uint32_t max)
{
    const lfo_state *s = state;
    if (max < sizeof(lfo_saved)) {
        return 0;
    }
    lfo_saved *o = out;
    o->rate = s->rate;
    o->synced = s->synced;
    o->division = s->division;
    return sizeof(lfo_saved);
}

static JIM_COLD int load(void *state, const void *in, uint32_t bytes, uint16_t version)
{
    lfo_state *s = state;
    if (version != STATE_VERSION || bytes < sizeof(lfo_saved) || in == NULL) {
        return -1;
    }
    const lfo_saved *i = in;
    set_rate(s, i->rate);
    s->synced = i->synced ? 1u : 0u;
    s->division = i->division < JIM_LFO_DIVISIONS ? i->division : JIM_LFO_DIVISION_START;
    s->locked = 0;
    return 0;
}

static void handle_event(void *state, const jim_event *event)
{
    lfo_state *s = state;
    if (event->type == JIM_EVENT_PARAM) {
        set_param(s, event->param, event->value);
    } else if (event->type == JIM_EVENT_TURN && event->param == JIM_LFO_PARAM_SPEED) {
        if (s->synced) { /* a division a detent, right faster */
            int32_t d = (int32_t)s->division + event->value;
            s->division = (uint8_t)(d < 0 ? 0 : d >= (int32_t)JIM_LFO_DIVISIONS ? JIM_LFO_DIVISIONS - 1u : (uint32_t)d);
            s->locked = 0;
        } else {
            set_rate(s, (int32_t)s->rate + (int32_t)event->value * RATE_STEP);
        }
    } else if (event->type == JIM_EVENT_TAP && event->param == JIM_LFO_TAP_SYNC) {
        s->synced = !s->synced;
        s->locked = 0;
    } else if (event->type == JIM_EVENT_NOTE_ON && s->retrigger && !(s->synced && s->clock != NULL)) {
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

/* The cycle in ticks of the division. */
static uint32_t cycle_ticks(const lfo_state *s, const jim_clock *c)
{
    uint32_t i = s->division;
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
    if (s->synced && c != NULL && c->frames_per_tick_q16 != 0u) {
        follow(s, c, frames);
    } else {
        s->phase += s->increment * frames;
    }
    if (s->phase < before) { /* a new cycle: random's new value */
        s->held = random_of(++s->cycle);
    }
    return q31_to_q15(q15_mul_q31(shape_at(s, s->phase + s->start), s->depth));
}

static void process(void *state, const q31 *in_l, const q31 *in_r, q31 *out_l, q31 *out_r, uint32_t frames)
{
    (void)state, (void)in_l, (void)in_r, (void)out_l, (void)out_r, (void)frames; /* no audio (jim/module.h) */
}

/* ---- the page (the owner, 2026-12-07): the wave scrolling past a red line, the UI kit's blocks below ---- */

#define BLUE JIM_RGB(0x5b, 0x8d, 0xff)       /* the shape's: blue (docs/drawing.md's tints) */
#define BLUE_FADED JIM_RGB(0x22, 0x35, 0x60) /* the same at 0.375: the shape at full depth, behind */
#define GREEN_FADED JIM_RGB(0x0b, 0x55, 0x3a) /* speed's green at 0.375: the bars, synced */
#define RED JIM_RGB(0xff, 0x3c, 0x3c)
#define CYCLES_MAX 10

/* A frame's phase step as mHz: x 44,100,000 / 2^32, which is x 10767 / 2^20 (within 0.01%), in 32 bits (the
 * increment is under 2^21 at 20 Hz; no 64-bit multiply: __muldi3 on the unit). */
static JIM_COLD uint32_t millihertz(uint32_t increment)
{
    return ((increment >> 4) * 10767u) >> 16;
}

static JIM_COLD int show(const void *state, uint32_t param, char *text, uint32_t max)
{
    const lfo_state *s = state;
    char n[12];
    if (param == JIM_LFO_PARAM_SPEED) {
        if (s->synced) {
            jim_str_copy(text, (int)max, division_names[s->division]);
            return (int)s->division * 1000 / (int)(JIM_LFO_DIVISIONS - 1u);
        }
        const uint32_t mhz = millihertz(s->increment); /* 0.05, 0.9, 4.5, 12: short enough to show large */
        if (mhz >= 9950u) {
            jim_decimal(text, (int32_t)((mhz + 500u) / 1000u));
        } else {
            const uint32_t step = mhz < 95u ? 10u : 100u; /* mHz: two places below 0.1 Hz, else one */
            const uint32_t r = (mhz + step / 2u) / step;  /* in steps */
            const uint32_t per = 1000u / step;
            jim_decimal(text, (int32_t)(r / per));
            jim_str_append(text, (int)max, step == 10u && r % per < 10u ? ".0" : ".");
            jim_decimal(n, (int32_t)(r % per));
            jim_str_append(text, (int)max, n);
        }
        jim_str_append(text, (int)max, "hz");
        return s->rate * 1000 / Q15_MAX;
    }
    if (param == JIM_LFO_PARAM_DEPTH) {
        const int32_t pc = s->depth * 100 / Q15_MAX;
        text[0] = pc > 0 ? '+' : pc < 0 ? '-' : 0;
        text[1] = 0;
        jim_decimal(n, pc < 0 ? -pc : pc);
        jim_str_append(text, (int)max, n);
        jim_str_append(text, (int)max, "%");
        return (s->depth + Q15_MAX) * 500 / Q15_MAX;
    }
    if (param == JIM_LFO_PARAM_PHASE) {
        jim_decimal(text, (int32_t)((s->start >> 16) * 360u >> 16));
        return (int)((s->start >> 16) * 1000u >> 16);
    }
    return -2;
}

/* A shape's corners over a cycle, at fixed points of it (docs/drawing.md, style 9: points fixed to the shape, on its
 * edges), as shape_at has them: x the place in the cycle (0..65536), y -Q15_MAX..Q15_MAX. Random: its cycle's value. */
typedef struct corner {
    int32_t x;
    int32_t y;
} corner;

static JIM_COLD int corners(const lfo_state *s, uint32_t cycle, int fine, corner *out)
{
    switch (s->shape) {
    case JIM_LFO_TRIANGLE:
        out[0] = (corner){ 0, 0 }, out[1] = (corner){ 16384, Q15_MAX }, out[2] = (corner){ 49152, -Q15_MAX };
        out[3] = (corner){ 65536, 0 };
        return 4;
    case JIM_LFO_SAW_UP:
    case JIM_LFO_SAW_DOWN: {
        const int32_t k = s->shape == JIM_LFO_SAW_UP ? 1 : -1;
        out[0] = (corner){ 0, 0 }, out[1] = (corner){ 32768, k * Q15_MAX }, out[2] = (corner){ 32768, -k * Q15_MAX };
        out[3] = (corner){ 65536, 0 };
        return 4;
    }
    case JIM_LFO_SQUARE:
        out[0] = (corner){ 0, Q15_MAX }, out[1] = (corner){ 32768, Q15_MAX }, out[2] = (corner){ 32768, -Q15_MAX };
        out[3] = (corner){ 65536, -Q15_MAX };
        return 4;
    case JIM_LFO_RANDOM: {
        const q15 v = random_of(cycle);
        out[0] = (corner){ 0, v }, out[1] = (corner){ 65536, v };
        return 2;
    }
    default: {
        const int n = fine ? 16 : 8;
        for (int i = 0; i <= n; i++) {
            out[i] = (corner){ i * 65536 / n, jim_sine_q15_at((jim_phase)i << (fine ? 28 : 29)) };
        }
        return n + 1;
    }
    }
}

/* A polyline clipped to xl..xr (JIM_SUB units), built a point at a time. */
typedef struct trace {
    jim_path path;
    int xl, xr, px, py, have, drawn;
} trace;

static JIM_COLD void trace_to(trace *t, int x, int y)
{
    if (t->have) {
        int ax = t->px, ay = t->py, bx = x, by = y;
        if (!(bx < t->xl || ax > t->xr)) {
            if (ax < t->xl && bx > ax) {
                ay += (by - ay) * (t->xl - ax) / (bx - ax), ax = t->xl;
            }
            if (bx > t->xr && bx > ax) {
                by = ay + (by - ay) * (t->xr - ax) / (bx - ax), bx = t->xr;
            }
            if (!t->drawn) {
                jim_move(&t->path, ax, ay);
                t->drawn = 1;
            }
            jim_line_to(&t->path, bx, by);
        }
    }
    t->px = x, t->py = y, t->have = 1;
}

static JIM_COLD void visual(const void *state, const struct jim_canvas *canvas, int x0, int y0, int x1, int y1)
{
    const lfo_state *s = state;
    const jim_canvas *c = canvas;
    const jim_clock *clock = s->clock;
    const int synced = s->synced && clock != NULL && clock->frames_per_tick_q16 != 0u;
    const int w = x1 - x0, mid = x0 + w / 2;
    const int ymid = (y0 + y1) / 2, half = (y1 - y0) / 2 - 5;
    /* the window: two cycles, more when fast (no faster than about half a cycle a frame: style 9), at most ten;
     * synced, at least two beats */
    uint32_t ticks = 0;
    int32_t cycles_q8;
    if (synced) {
        ticks = cycle_ticks(s, clock);
        cycles_q8 = (int32_t)(2u * JIM_PPQN * 256u / ticks);
    } else {
        cycles_q8 = (int32_t)(millihertz(s->increment) * 256u / 2000u); /* half a second's */
    }
    cycles_q8 = cycles_q8 < 512 ? 512 : cycles_q8 > CYCLES_MAX * 256 ? CYCLES_MAX * 256 : cycles_q8;
    const int32_t per_cycle = w * JIM_SUB * 256 / cycles_q8; /* JIM_SUB units a cycle */

    /* synced: the beats (dim) and the bars (speed's green, faded), scrolling with the wave */
    if (synced) {
        const uint32_t beats = clock->beats_per_bar ? clock->beats_per_bar : 4u;
        const int32_t beat_w = (int32_t)(JIM_PPQN * (uint32_t)per_cycle / ticks); /* JIM_SUB units */
        const uint32_t now = clock->tick, frac = clock->tick_fraction >> 16;
        const int32_t reach = (w / 2 + 2) * JIM_SUB;
        const uint32_t first = now / JIM_PPQN;
        for (int32_t b = -(reach / (beat_w > 0 ? beat_w : 1)) - 1; b <= reach / (beat_w > 0 ? beat_w : 1) + 1; b++) {
            if ((int32_t)first + b < 0) {
                continue;
            }
            const uint32_t beat = first + (uint32_t)b;
            const int32_t dt = (int32_t)(beat * JIM_PPQN - now) * 65536 - (int32_t)frac; /* ticks, Q16 */
            const int x = (mid * JIM_SUB + (int)((dt / (int32_t)ticks) * per_cycle / 65536)) / JIM_SUB;
            const int bar = beat % beats == 0u;
            if (x < x0 || x >= x1 || (!bar && beat_w < 6 * JIM_SUB)) {
                continue;
            }
            jim_fill(c, x, y0 + (bar ? 0 : 6), x + 1, y1 - (bar ? 0 : 6), bar ? GREEN_FADED : JIM_UI_LINE);
        }
    }
    jim_fill(c, x0, ymid, x1, ymid + 1, JIM_UI_LINE); /* none */

    /* the wave: corners of each cycle in the window, placed from where the phase is now */
    const jim_phase at = s->phase + s->start;
    const int32_t now = (int32_t)(at >> 16);
    const int32_t reach = cycles_q8 / 512 + 1;
    const int fine = cycles_q8 <= 4 * 256;
    static corner k[17];
    for (int pass = 0; pass < 2; pass++) { /* the shape at full depth, faded; then as heard, with the depth */
        const int32_t depth = pass ? s->depth : Q15_MAX;
        if (!pass && (s->depth == Q15_MAX || s->depth == -Q15_MAX)) {
            continue; /* the same line */
        }
        trace t = { .xl = x0 * JIM_SUB, .xr = x1 * JIM_SUB };
        jim_path_begin(&t.path, 0, 0);
        for (int32_t n = -reach; n <= reach; n++) {
            const int count = corners(s, s->cycle + (uint32_t)n, fine, k);
            for (int i = 0; i < count; i++) {
                const int32_t dx = (n * 65536 + k[i].x - now) * (per_cycle >> 4) >> 12;
                const int32_t v = k[i].y * depth >> 15;
                trace_to(&t, mid * JIM_SUB + dx, ymid * JIM_SUB + JIM_SUB / 2 - v * half * JIM_SUB / Q15_MAX);
            }
        }
        jim_style style = JIM_STYLE(pass ? BLUE : BLUE_FADED);
        style.width = pass ? 24 : 18;
        style.join = JIM_JOIN_BEVEL;
        jim_stroke(c, &t.path, &style);
    }

    /* now: the red line, and where the wave crosses it */
    jim_fill(c, mid - 1, y0, mid + 1, y1, RED);
    const int32_t v = q31_to_q15(q15_mul_q31(shape_at(s, at), s->depth));
    jim_path dot;
    jim_path_begin(&dot, 0, 0);
    jim_circle(&dot, mid * JIM_SUB, ymid * JIM_SUB + JIM_SUB / 2 - v * half * JIM_SUB / Q15_MAX, 3 * JIM_SUB);
    jim_fill_path(c, &dot, RED, 256);
    char text[12];
    jim_decimal(text, v * 100 / Q15_MAX);
    jim_ui_note("lfo.now", text, mid - 1, y0, 2, y1 - y0);
    jim_ui_note("lfo.window", synced ? "synced" : "free", x0, y0, w, y1 - y0);
}

static JIM_COLD int animating(const void *state)
{
    (void)state;
    return 1; /* the wave always moves */
}

const jim_module jim_engine_lfo = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_MODULATOR,
    .listed = { JIM_LFO_PARAM_SHAPE + 1, JIM_LFO_PARAM_DEPTH + 1, 0 }, /* the modulators list's bars: blue, green */
    .id = "org.jimos.lfo",
    .name = "lfo",
    .state_size = sizeof(lfo_state),
    .state_align = _Alignof(lfo_state),
    .endless = 1u << JIM_LFO_PARAM_SPEED,
    .state_version = STATE_VERSION,
    .params = {
        [JIM_LFO_PARAM_SHAPE] = { "shape", 0 },
        [JIM_LFO_PARAM_SPEED] = { "speed", 0 },
        [JIM_LFO_PARAM_PHASE] = { "phase", 0 },
        [JIM_LFO_PARAM_DEPTH] = { "depth", 24576 }, /* +50% */
        [JIM_LFO_PARAM_RETRIGGER] = { "retrigger", 0 },
    },
    .choices = {
        [JIM_LFO_PARAM_SHAPE] = shape_choices,
        [JIM_LFO_PARAM_RETRIGGER] = retrigger_choices,
    },
    .taps = { [JIM_LFO_TAP_SYNC] = "tempo sync" },
    .help = { "moves the parameter on white and orange", "depth: the middle is none, below it inverts" },
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .modulate = modulate,
    .save = save,
    .load = load,
    .animating = animating,
    .visual = visual,
    .show = show,
};
