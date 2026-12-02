/*
 * EQ: six fixed bands and a dry/wet mix (M4.3's second effect).
 *
 *   band   kind         centre                            Q
 *   1      low shelf    100 Hz                            0.71
 *   2-5    bells        250 Hz, 700 Hz, 2 kHz, 5 kHz      1
 *   6      high shelf   10 kHz                            0.71
 *
 * Each band is a state-variable filter in Simper's trapezoidal form (as jim/dsp/svf.h) with his gain-dependent
 * designs, so a cut is the mirror image of the same boost (the RBJ cookbook's shelves and bells). With A = 10^(dB/40),
 * g = tan(pi fc / fs), k = 1/Q, the band's output is m0 v0 + m1 v1 + m2 v2 (v0 the input, v1 the band-pass, v2 the
 * low-pass):
 *   low shelf    g / sqrt(A), k          m0 1    m1 k (A - 1)     m2 A^2 - 1
 *   bell         g, k / A                m0 1    m1 k (A^2 - 1)   m2 0
 *   high shelf   g sqrt(A), k            m0 A^2  m1 k (1 - A) A   m2 1 - A^2
 * computed as the input plus a correction (m0 - 1) v0 + m1 v1 + m2 v2, which is exactly 0 at 0 dB: a band in the
 * middle passes its input bit for bit. Gains run from -12 dB to +12 dB across the encoder.
 *
 * Control rate. The gains glide on a 16-frame tick on the absolute frame count (time constant 128 frames), and only
 * a band whose gain moved is redesigned (one division). A band at 0 dB is skipped and its filter cleared, decided at
 * a tick: the output never depends on the host's block size, and a flat EQ only copies its input.
 *
 * The signal runs band by band through a buffer of at most one tick, so each band's loop keeps its values in
 * registers. The filters run at a quarter of full scale (headroom for their resonance); the signal between bands is
 * full scale and saturates there. Fixed point: Q31 signals, Q28 coefficients, every product q31_mul_q31 (its
 * Blackfin fast path: E94). No 64-bit arithmetic, no floating point.
 */
#include "jim/engines/eq.h"

#include <stddef.h>


#define INLINE static inline __attribute__((always_inline))

#define TICK 16u            /* frames between control updates */
#define GLIDE_SHIFT 3       /* 1/8 of the way each tick: a time constant of 128 frames */
#define FILTER_SHIFT 2      /* the filters' input: a quarter of full scale */
#define CORRECTION_SHIFT 5  /* (v/4 * m/8) back to full scale: times 32 */
#define ONE_Q28 (1 << 28)
#define SQRT2_Q28 379625062 /* the shelves' k = 1/Q, Q = 0.71 */

/* A band's position: dB above -12, in 1/32768 dB (0..24 << 15); flat is 12 << 15. */
#define POSITION_FLAT (12 << 15)
#define POSITION_SPAN (24 << 15)

enum { LOW_SHELF, BELL, HIGH_SHELF };

typedef struct band_design {
    uint8_t kind;
    q31 g; /* tan(pi fc / 44100), Q28 */
} band_design;

static const band_design designs[JIM_EQ_BANDS] = {
    { LOW_SHELF, 1912311 },   /* 100 Hz */
    { BELL, 4781202 },        /* 250 Hz */
    { BELL, 13397057 },       /* 700 Hz */
    { BELL, 38506477 },       /* 2 kHz */
    { BELL, 99873789 },       /* 5 kHz */
    { HIGH_SHELF, 231840786 }, /* 10 kHz */
};

/* The parameter of each band: bands 1-3 on the encoders, 4-6 on shift + the encoders. */
static const uint8_t band_param[JIM_EQ_BANDS] = {
    JIM_EQ_PARAM_LOW, JIM_EQ_PARAM_250, JIM_EQ_PARAM_700, JIM_EQ_PARAM_2K, JIM_EQ_PARAM_5K, JIM_EQ_PARAM_HIGH,
};

/* 10^(dB/40) and 10^(dB/80) at -12, -11 .. +12 dB, Q28. Their inverses are the same tables read at -dB. */
static const q31 a_table[25] = {
    134536424, 142508208, 150952350, 159896839, 169371322, 179407204, 190037749, 201298194, 213225862,
    225860289, 239243352, 253419412, 268435456, 284341257, 301189535, 319036137, 337940217, 357964434,
    379175160, 401642701, 425441527, 450650522, 477353244, 505638202, 535599149,
};
static const q31 sqrt_a_table[25] = {
    190037749, 195586952, 201298194, 207176207, 213225862, 219452169, 225860289, 232455528, 239243352,
    246229384, 253419412, 260819392, 268435456, 276273913, 284341257, 292644171, 301189535, 309984429,
    319036137, 328352161, 337940217, 347808249, 357964434, 368417184, 379175160,
};

typedef struct coefs {
    q31 a1, a2; /* the SVF's, Q31 */
    q31 g_half; /* g / 2, Q31 (g reaches 1.22: the high shelf at +12 dB) */
    q31 m0, m1, m2; /* the correction: m0 - 1, m1, m2, Q28 */
} coefs;

typedef struct band_state {
    int32_t position, target; /* gliding */
    coefs c;
    q31 ic1[2], ic2[2]; /* the filter, per channel (left, right) */
} band_state;

typedef struct eq_state {
    band_state bands[JIM_EQ_BANDS];
    q31 mix, mix_target; /* Q15 << 16, gliding with the bands */
    uint32_t frame;      /* frames processed: the tick grid */
    uint32_t active;     /* bands not flat, as of the last tick */
} eq_state;

/* A Q28 table at a position (0..POSITION_SPAN), interpolated between whole dB. */
static q31 lookup(const q31 *table, int32_t position)
{
    uint32_t index = (uint32_t)position >> 15;
    int32_t fraction = position & 0x7FFF;
    if (index >= 24u) {
        return table[24];
    }
    return table[index] + q31_mul_q31(table[index + 1u] - table[index], fraction << 16);
}

/* Q28 times Q28. */
static q31 mul28(q31 a, q31 b)
{
    return (q31)((uint32_t)q31_mul_q31(a, b) << 3);
}

/* The coefficients for a band at a position: svf.c's design, with g and k from the band's kind and gain. */
static coefs design(const band_design *d, int32_t position)
{
    q31 a = lookup(a_table, position);
    q31 inv_a = lookup(a_table, POSITION_SPAN - position);
    q31 a2_minus_1 = mul28(a, a) - ONE_Q28;
    q31 g = d->g, k = SQRT2_Q28;
    coefs c;
    switch (d->kind) {
    case LOW_SHELF:
        g = mul28(g, lookup(sqrt_a_table, POSITION_SPAN - position));
        c.m0 = 0;
        c.m1 = mul28(k, a - ONE_Q28);
        c.m2 = a2_minus_1;
        break;
    case BELL:
        k = inv_a; /* Q = 1 */
        c.m0 = 0;
        c.m1 = a - inv_a; /* k (A^2 - 1) = (A^2 - 1) / A */
        c.m2 = 0;
        break;
    default: /* HIGH_SHELF */
        g = mul28(g, lookup(sqrt_a_table, position));
        c.m0 = a2_minus_1;
        c.m1 = mul28(mul28(k, ONE_Q28 - a), a);
        c.m2 = -a2_minus_1;
        break;
    }
    /* 1 + g (g + k): Q28 x Q28 through q31_mul_q31 is Q25. */
    q31 denominator = (1 << 25) + q31_mul_q31(g, g + k);
    int32_t denominator_q12 = denominator >> 13; /* >= 4096 */
    c.a1 = (q31)((uint32_t)(0x7FFFFFFF / denominator_q12) << 12);
    c.a2 = (q31)((uint32_t)q31_mul_q31(g, c.a1) << 3);
    c.g_half = (q31)((uint32_t)g << 2); /* Q28 -> Q31, halved */
    return c;
}

static void set_param(eq_state *s, uint8_t param, q15 value)
{
    value = value < 0 ? 0 : value;
    if (param == JIM_EQ_PARAM_MIX) {
        s->mix_target = q15_to_q31(value);
        return;
    }
    for (uint32_t b = 0; b < JIM_EQ_BANDS; b++) {
        if (band_param[b] == param) {
            s->bands[b].target = (int32_t)value * 24; /* POSITION_FLAT at JIM_EQ_FLAT */
        }
    }
}

static void init(void *state, const jim_module_config *config)
{
    (void)config;
    eq_state *s = state;
    for (uint8_t p = 0; p < JIM_PARAM_COUNT; p++) {
        if (jim_engine_eq.params[p].name != NULL) {
            set_param(s, p, jim_engine_eq.params[p].initial);
        }
    }
    for (uint32_t b = 0; b < JIM_EQ_BANDS; b++) {
        s->bands[b].position = s->bands[b].target;
        s->bands[b].c = design(&designs[b], s->bands[b].position);
    }
    s->mix = s->mix_target;
    /* active is set by the first tick, at frame 0. */
}

static void handle_event(void *state, const jim_event *event)
{
    if (event->type == JIM_EVENT_PARAM) {
        set_param(state, event->param, event->value);
    }
}

/* One tick's glide step, landing exactly on the target once within a step of it. */
static int32_t glide(int32_t value, int32_t target)
{
    int32_t step = (target - value) >> GLIDE_SHIFT;
    return step == 0 ? target : value + step;
}

/* On the tick grid: glide, redesign the bands that moved, clear the filters of bands that are flat. */
static void tick(eq_state *s)
{
    for (uint32_t b = 0; b < JIM_EQ_BANDS; b++) {
        band_state *band = &s->bands[b];
        int32_t position = glide(band->position, band->target);
        if (position != band->position) {
            band->position = position;
            band->c = design(&designs[b], position);
        }
        if (position == POSITION_FLAT) {
            band->ic1[0] = band->ic1[1] = band->ic2[0] = band->ic2[1] = 0;
        }
    }
    s->active = 0;
    for (uint32_t b = 0; b < JIM_EQ_BANDS; b++) {
        s->active += s->bands[b].position != POSITION_FLAT;
    }
    s->mix = glide(s->mix, s->mix_target);
}

/* One band over a buffer of one channel, in place. */
INLINE void run_band(band_state *band, uint8_t kind, unsigned ch, q31 *buffer, uint32_t frames)
{
    const q31 a1 = band->c.a1, a2 = band->c.a2, g_half = band->c.g_half;
    const q31 m0 = band->c.m0, m1 = band->c.m1, m2 = band->c.m2;
    const q31 high = Q31_MAX >> CORRECTION_SHIFT, low = -high - 1;
    q31 ic1 = band->ic1[ch], ic2 = band->ic2[ch];
    for (uint32_t n = 0; n < frames; n++) {
        q31 y = buffer[n];
        q31 v0 = y >> FILTER_SHIFT;
        q31 v3 = q31_sub_sat(v0, ic2);
        q31 v1 = q31_add_sat(q31_mul_q31(a1, ic1), q31_mul_q31(a2, v3));
        /* svf.h's a2 ic1 + a3 v3 is g v1 (a2 = g a1, a3 = g a2): one product, not two. */
        q31 g_v1 = q31_mul_q31(v1, g_half);
        q31 v2 = q31_add_sat(ic2, q31_add_sat(g_v1, g_v1));
        ic1 = q31_sub_sat(q31_add_sat(v1, v1), ic1);
        ic2 = q31_sub_sat(q31_add_sat(v2, v2), ic2);
        q31 correction = q31_mul_q31(v1, m1);
        if (kind != BELL) {
            correction = q31_add_sat(correction, q31_mul_q31(v2, m2));
        }
        if (kind == HIGH_SHELF) {
            correction = q31_add_sat(correction, q31_mul_q31(v0, m0));
        }
        correction = correction > high ? high : correction;
        correction = correction < low ? low : correction;
        buffer[n] = q31_add_sat(y, (q31)((uint32_t)correction << CORRECTION_SHIFT));
    }
    band->ic1[ch] = ic1;
    band->ic2[ch] = ic2;
}

/* One channel of one stretch between ticks. */
static void channel(eq_state *s, unsigned ch, const q31 *in, q31 *out, uint32_t frames)
{
    if (s->active == 0) { /* every band flat: y = x, so out = x whatever the mix */
        for (uint32_t n = 0; n < frames; n++) {
            out[n] = in != NULL ? in[n] : 0;
        }
        return;
    }
    q31 buffer[TICK];
    for (uint32_t n = 0; n < frames; n++) {
        buffer[n] = in != NULL ? in[n] : 0;
    }
    for (uint32_t b = 0; b < JIM_EQ_BANDS; b++) {
        band_state *band = &s->bands[b];
        if (band->position == POSITION_FLAT) {
            continue; /* passes its input bit for bit: nothing to do */
        }
        /* The kind is a constant in each call, so each loop is compiled without the other kinds' work. */
        switch (designs[b].kind) {
        case LOW_SHELF: run_band(band, LOW_SHELF, ch, buffer, frames); break;
        case BELL: run_band(band, BELL, ch, buffer, frames); break;
        default: run_band(band, HIGH_SHELF, ch, buffer, frames); break;
        }
    }
    /* x + mix (y - x), the difference at half scale and added back twice, saturating. Reads in[n] before writing
     * out[n]: in place is allowed (ADR 0007). */
    const q31 mix = s->mix;
    for (uint32_t n = 0; n < frames; n++) {
        q31 x = in != NULL ? in[n] : 0;
        q31 half = q31_mul_q31((buffer[n] >> 1) - (x >> 1), mix);
        out[n] = q31_add_sat(q31_add_sat(x, half), half);
    }
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *out_left, q31 *out_right,
                    uint32_t frames)
{
    eq_state *s = state;
    uint32_t done = 0;
    while (done < frames) {
        uint32_t phase = s->frame % TICK;
        if (phase == 0) {
            tick(s);
        }
        uint32_t run = TICK - phase;
        run = run < frames - done ? run : frames - done;
        channel(s, 0, in_left != NULL ? in_left + done : NULL, out_left + done, run);
        channel(s, 1, in_right != NULL ? in_right + done : NULL, out_right + done, run);
        s->frame += run;
        done += run;
    }
}

const jim_module jim_engine_eq = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_EFFECT,
    .id = "org.jimos.eq",
    .name = "eq",
    .state_size = sizeof(eq_state),
    .state_align = _Alignof(eq_state),
    .params = {
        [JIM_EQ_PARAM_LOW] = { "low 100", JIM_EQ_FLAT },
        [JIM_EQ_PARAM_250] = { "250", JIM_EQ_FLAT },
        [JIM_EQ_PARAM_700] = { "700", JIM_EQ_FLAT },
        [JIM_EQ_PARAM_MIX] = { "dry/wet", Q15_MAX },
        [JIM_EQ_PARAM_2K] = { "2k", JIM_EQ_FLAT },
        [JIM_EQ_PARAM_5K] = { "5k", JIM_EQ_FLAT },
        [JIM_EQ_PARAM_HIGH] = { "high 10k", JIM_EQ_FLAT },
        /* shift + orange: unused */
    },
    .help = {
        "blue green white: 100 250 700",
        "shift + them: 2k 5k 10k",
        "middle flat, +-12 dB",
        "orange: dry to wet",
    },
    .init = init,
    .handle_event = handle_event,
    .process = process,
};
