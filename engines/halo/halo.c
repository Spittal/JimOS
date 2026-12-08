/*
 * Halo: a lush, long reverb, a chapel to a cathedral, with a shimmer.
 *
 *   in     m = (left + right) / 2, a one-pole highpass (the low cut), into the pre-delay (17 frames to 200 ms)
 *   s      the shimmer: the tank's sound an octave up (below), times the shimmer, added to what left the pre-delay
 *   d      four Schroeder allpasses in series (139, 107, 379 and 277 frames; gains 0.75, 0.75, 0.625, 0.625): a dense
 *          onset rather than a train of echoes
 *   tank   eight delay lines, prime lengths from 1399 to 4457 frames (32-101 ms) times the size, x0.35 to x1, so the
 *          echoes never line up. Each line's length drifts slowly, a sine of its own rate (0.13 to 0.43 Hz) and phase,
 *          up to 20 frames either way (motion; half the lines, the others still): its modes move, so a long tail
 *          never settles into one metallic ring
 *          (Dattorro's and Griesinger's modulated tanks). Read between frames, interpolated
 *   loop   each line's output through a one-pole lowpass (tone: the highs die first, as in a stone room), times its
 *          gain g_k = 2^(-L_k log2(1000) / (RT60 fs)): each pass loses exactly its share of 60 dB over the decay
 *          time (Jot). Then the 8x8 Hadamard matrix over sqrt(8): orthonormal, so the mixing keeps the energy and the
 *          gains alone set the decay; three stages of adds, no multiplies (the 1/sqrt 8 is in the gains). The
 *          diffused input joins each line, signs alternating
 *   out    left and right two other rows of the matrix over the lines' outputs (+ + - - + + - - and + - - + + - - +,
 *          sums the matrix makes anyway): orthogonal to each other and to the input's signs, so the two sides are
 *          uncorrelated; mid and side, the side times the width; then x + mix (wet - x)
 *   octave the tank's left side, through a band-pass (150 Hz - 5 kHz: the octave up stays under Nyquist, and DC, which
 *          an octave up is still DC, can't build up in the loop), into a ring read by two
 *          heads at twice the speed, half a window (2048 frames, 46 ms) apart, each faded in and out by a triangle so
 *          their sum is steady as each jumps back: a delay-line pitch shifter. Twice the speed is whole frames, so it
 *          needs no interpolation. Fed back in, each pass climbs another octave and the loop's lowpasses end it
 *
 * Freeze: the gains to 1 (the matrix alone, lossless), the damping open, the input (and the shimmer) shut out.
 *
 * Memory: every line, the diffusers, the pre-delay and the shimmer's ring in bulk (SDRAM on the unit; 136 KB), each
 * read and written as one burst per sub-block of at most 16 frames, which every delay is longer than (E103,
 * jim/dsp/ring.h). The bursts land in the audio scratch (fast memory; bulk's end if there is none). No bulk, or too
 * little: the input passes through.
 *
 * Control rate: every 16 frames, counted from the start (so the output is the same for any block size), each setting
 * moves 1/8 of the way to its target, the lengths at most 2 frames, and each line's drift steps; within those 16
 * frames each delay moves in a straight line, frame by frame. All Q31, the lines too: a tail recirculates for seconds.
 *
 * Original work, from the published literature (Jot and Chaigne 1991; Dattorro 1997, "Effect Design, Part 1"; Smith,
 * "Physical Audio Signal Processing"), in the shape of the reverb next door.
 */
#include "jim/engines/halo.h"

#include <stddef.h>

#include "jim/dsp/osc_sine.h"
#include "jim/dsp/ring.h"
#include "jim/dsp/svf.h"
#include "jim/gfx.h"
#include "jim/path.h"
#include "jim/ui.h"

#define SUB 16u
#define LINES 8u
#define DIFFUSERS 4u
#define FRAC_BITS 12
#define GLIDE_SHIFT 3
#define LENGTH_SHIFT 6                   /* the lengths' glide: 1/64 of the way a tick */
#define LENGTH_MOST (2 << FRAC_BITS)     /* at most 2 frames a tick: 1/8 frame a frame */
#define MOTION_MOST 20                   /* frames */
#define PREDELAY_MIN 17u
#define PREDELAY_FRAMES 8820u            /* 200 ms */
#define PREDELAY_PER_STEP 1100           /* 8803 x 4096 / 32767: v times it, Q12 frames */
#define SHIM_WINDOW 2048u                /* the pitch shifter's window, frames (a power of two) */
#define SHIM_MIN 48u                     /* its heads' shortest delay: every word they read was written before */
#define SHIM_WORDS (SHIM_WINDOW + SHIM_MIN + 32u)
#define SHIMMER_MOST 1717986918          /* 0.8, Q31: the octave fed back at full shimmer */
#define INJECT_SHIFT 2                   /* the diffused input into each line: a quarter */
#define WET_SHIFT 1                      /* the sides (sums of eight lines over sqrt 8) times 2 */
#define SQRT_HALF 1518500250             /* 1 / sqrt 2, Q31: with a shift, the matrix's 1 / sqrt 8 */
#define DAMP_DARK 14746                  /* the damping's coefficient at tone 0, Q15: a = 0.45 (the highs gone in a pass
                                          * or two); at the top Q15_MAX, open (a one-pole in a loop darkens every pass:
                                          * at a = 0.86, 5 kHz loses 9 dB a second) */
#define LOG2_OCTAVES_PER_FRAME (-793740) /* log2(3 log2(10) / 44100), Q16: -60 dB's octaves over a frame, per second */
#define LOG2_SIZE_MIN (-99259)           /* log2(0.35), Q16 */
#define LOG2_RT60_MIN 17238              /* log2(1.2 s), Q16 */
#define RT60_SPAN 256042                 /* log2(15), Q16: to 18 s */
#define LOG2_LOW_CUT_MIN 1477505         /* log2(2 pi 20 / 44100 x 2^31), Q16: the highpass at 20 Hz */
#define LOW_CUT_SPAN 304340              /* log2(25), Q16: to 500 Hz */

static const q31 silence[SUB]; /* the input when the slot has none */
static const uint16_t line_length[LINES] = { 1399, 1657, 1949, 2297, 2713, 3203, 3779, 4457 };
static const int32_t log2_line_q12[LINES] = { 1471295, 1487297, 1502643, 1518177,
                                              1533914, 1549612, 1565248, 1580850 }; /* log2(L x 4096), Q16 */
static const int32_t log2_line[LINES] = { 684863, 700865, 716211, 731745,
                                          747482, 763180, 778816, 794418 }; /* log2(L), Q16 */
/* Each line's drift: its rate (0.13 to 0.43 Hz) as a sine phase a tick, 2^32 a turn. */
static const uint32_t drift_rate[LINES] = { 202574, 327236, 264905, 451897, 358401, 576558, 483062, 670054 };
static const uint16_t diffuser_length[DIFFUSERS] = { 139, 107, 379, 277 };
/* The anti-alias lowpass before the octave: 5 kHz, Q 0.707 (as jim/dsp/svf.h's g = tan(pi fc / fs), k = sqrt 2) */
#define ALIAS_A1 1290091084
#define ALIAS_A2 479989813
#define ALIAS_G_HALF 399495155
/* and a one-pole highpass at 150 Hz: an octave up, DC is still DC, so without it the loop could hold and grow it */
#define RUMBLE 45894686 /* 2 pi 150 / 44100, Q31 */

/* Bulk: the pre-delay, the diffusers, the lines (each MOTION_MOST + 12 beyond its longest), the shimmer's ring, then
 * the scratch's room. */
#define PREDELAY_WORDS (PREDELAY_FRAMES + PREDELAY_MIN + 8u)
#define LINE_MORE (MOTION_MOST + 12u)
#define LINES_WORDS (1399u + 1657u + 1949u + 2297u + 2713u + 3203u + 3779u + 4457u + LINES * LINE_MORE)
#define DIFFUSER_WORDS (139u + 107u + 379u + 277u)
/* the scratch: the lines' taps (8 x 16), the two sides (2 x 16), the pre-delay's output, what goes in (later what the
 * shimmer hears), the octave (16 each), a burst (34) */
#define SPAN 34u
#define SCRATCH_WORDS (LINES * SUB + 2u * SUB + 3u * SUB + SPAN)
#define BULK_WORDS (PREDELAY_WORDS + DIFFUSER_WORDS + LINES_WORDS + SHIM_WORDS + SCRATCH_WORDS)

typedef struct glider {
    q31 value, target;
} glider;

typedef struct halo_state {
    jim_ring line[LINES];          /* null data: no reverb */
    jim_ring predelay, diffuser[DIFFUSERS], shimmer;
    int32_t *scratch;              /* SCRATCH_WORDS of fast memory */
    /* the delays, frames Q12: each line's base length gliding, and this tick's start and step (with the drift) */
    uint32_t base[LINES], base_target[LINES];
    uint32_t delay[LINES];
    int32_t delay_step[LINES];
    uint32_t pre, pre_target;      /* the pre-delay gliding */
    uint32_t pre_delay;
    int32_t pre_step;
    uint32_t drift[LINES];         /* each line's drift phase */
    glider gain[LINES];            /* g_k / sqrt 2 */
    glider damping, open, low_cut, shimmer_gain, width, mix, motion; /* open: the input's gain, 0 frozen */
    q31 gain_set[LINES], damping_set, shimmer_set;
    q31 low[LINES];                /* the damping's lowpass per line */
    q31 cut;                       /* the low cut's lowpass */
    jim_svf alias;                 /* the octave's anti-alias lowpass */
    q31 rumble;                    /* and its highpass's lowpass */
    int32_t size_log2, rt60_log2;  /* Q16 */
    uint32_t clock;                /* frames since init: the ticks and the shimmer's heads */
    uint8_t frozen;
    q15 space, tone, shimmer_v, low_cut_v; /* as set, for the picture and the blocks */
    /* the picture's (main loop reads; process writes) */
    uint32_t tail_sum;             /* |mid| >> 12, this call */
    int32_t heard_x;               /* its mean, smoothed over about 0.2 s, 8 bits more */
    int32_t glow;                  /* 0..256: how bright the halo is */
    uint32_t ripple;               /* the rings' travel, Q16 rings: moves while the tail sounds */
} halo_state;

/* ---- exp2: a 33-point table of 2^(i/32), interpolated ---- */

static const uint32_t exp2_table[33] = {
    1073741824, 1097253708, 1121280436, 1145833280, 1170923762, 1196563654, 1222764986, 1249540052, 1276901417,
    1304861917, 1333434672, 1362633090, 1392470869, 1422962010, 1454120821, 1485961921, 1518500250, 1551751076,
    1585730000, 1620452965, 1655936265, 1692196547, 1729250827, 1767116489, 1805811301, 1845353420, 1885761398,
    1927054196, 1969251188, 2012372174, 2056437387, 2101467502, 2147483648u,
};

/* 2^(f / 65536) x 2^30, f in [0, 65536). */
static uint32_t exp2_fraction(uint32_t f)
{
    uint32_t i = f >> 11, r = f & 2047u;
    return exp2_table[i] + ((((exp2_table[i + 1u] - exp2_table[i]) >> 5) * r) >> 6);
}

/* 2^(x / 65536), x in [0, 31 << 16): an integer. */
static uint32_t exp2_int(int32_t x)
{
    x = x < 0 ? 0 : x > (31 << 16) - 1 ? (31 << 16) - 1 : x;
    uint32_t octave = (uint32_t)x >> 16, v = exp2_fraction((uint32_t)x & 0xFFFFu);
    return octave >= 30u ? v << (octave - 30u) : v >> (30u - octave);
}

/* 2^(-e / 65536) in Q31, e >= 0. */
static q31 exp2_down(int32_t e)
{
    if (e <= 0) {
        return Q31_MAX;
    }
    int32_t x = -e;
    int32_t shift = -((x >> 16) + 1);
    uint32_t v = exp2_fraction((uint32_t)x & 0xFFFFu);
    return shift >= 31 ? 0 : (q31)(v >> shift);
}

/* ---- the controls ---- */

static q15 squared(q15 v)
{
    return q31_to_q15(q15_mul_q31(v, v));
}

/* The lines' lengths and gains from the size and the decay. */
static void shape(halo_state *s)
{
    for (unsigned k = 0; k < LINES; k++) {
        /* whole frames: still (motion 0), a line is read without interpolating, which would dull the tail a little
         * more on every pass (and a frozen one would fade) */
        s->base_target[k] = (exp2_int(log2_line_q12[k] + s->size_log2) + (1u << (FRAC_BITS - 1))) & ~((1u << FRAC_BITS) - 1u);
        /* log2 of the octaves a pass loses: log2(L) + log2(3 log2(10) / fs) - log2(RT60); then 2^-(2^that) */
        int32_t octaves = (int32_t)exp2_int(log2_line[k] + s->size_log2 + LOG2_OCTAVES_PER_FRAME - s->rt60_log2 +
                                            (16 << 16));
        s->gain_set[k] = q31_mul_q31(exp2_down(octaves), SQRT_HALF);
        s->gain[k].target = s->frozen ? SQRT_HALF : s->gain_set[k];
    }
}

static void freeze(halo_state *s, int on)
{
    s->frozen = (uint8_t)on;
    for (unsigned k = 0; k < LINES; k++) {
        s->gain[k].target = on ? SQRT_HALF : s->gain_set[k];
    }
    s->damping.target = on ? Q31_MAX : s->damping_set;
    s->open.target = on ? 0 : Q31_MAX;
}

static void set_param(halo_state *s, uint8_t index, q15 v)
{
    v = v < 0 ? 0 : v;
    switch (index) {
    case JIM_HALO_PARAM_SPACE:
        s->space = v;
        s->size_log2 = LOG2_SIZE_MIN + ((v * (-LOG2_SIZE_MIN >> 2)) >> 13); /* the spans pre-shifted: v x span fits */
        s->rt60_log2 = LOG2_RT60_MIN + ((v * (RT60_SPAN >> 3)) >> 12);
        shape(s);
        break;
    case JIM_HALO_PARAM_TONE:
        s->tone = v;
        s->damping_set = q15_to_q31((q15)(DAMP_DARK + q31_to_q15(q15_mul_q31(v, Q15_MAX - DAMP_DARK))));
        s->damping.target = s->frozen ? Q31_MAX : s->damping_set;
        break;
    case JIM_HALO_PARAM_SHIMMER:
        s->shimmer_v = v;
        s->shimmer_gain.target = q31_mul_q31(q15_to_q31(squared(v)), SHIMMER_MOST);
        break;
    case JIM_HALO_PARAM_MIX: s->mix.target = q15_to_q31(v); break;
    case JIM_HALO_PARAM_PREDELAY: s->pre_target = (PREDELAY_MIN << FRAC_BITS) + (uint32_t)v * PREDELAY_PER_STEP; break;
    case JIM_HALO_PARAM_LOW_CUT:
        s->low_cut_v = v;
        s->low_cut.target = (q31)exp2_int(LOG2_LOW_CUT_MIN + ((v * (LOW_CUT_SPAN >> 4)) >> 11));
        break;
    case JIM_HALO_PARAM_MOTION: s->motion.target = (v * MOTION_MOST) >> 3; break; /* Q12 frames */
    case JIM_HALO_PARAM_WIDTH: s->width.target = q15_to_q31(v); break;
    default: break;
    }
}

/* ---- the sound ---- */

JIM_INLINE void glide(glider *g)
{
    q31 step = (g->target - g->value) >> GLIDE_SHIFT;
    g->value = (step == 0 || step == -1) ? g->target : g->value + step;
}

/* A length's glide a tick: 1/64 of the way, at most LENGTH_MOST, landing exactly. */
JIM_INLINE uint32_t glide_length(uint32_t length, uint32_t target)
{
    int32_t diff = (int32_t)(target - length);
    int32_t step = diff >> LENGTH_SHIFT;
    step = step > LENGTH_MOST ? LENGTH_MOST : step < -LENGTH_MOST ? -LENGTH_MOST : step;
    step = (step == 0 || step == -1) ? diff : step;
    return length + (uint32_t)step;
}

/* y += (x - y) a: a one-pole lowpass. */
JIM_INLINE q31 lowpass(q31 y, q31 x, q31 a)
{
    return q31_add_sat(y, q31_mul_q31(q31_sub_sat(x, y), a));
}

/* x times 2^k, saturated. */
JIM_INLINE q31 shift_sat(q31 x, int k)
{
    const q31 high = Q31_MAX >> k, low = -high - 1;
    x = x > high ? high : x < low ? low : x;
    return (q31)((uint32_t)x << k);
}

/*
 * The start of a tick: the glides, and each delay's course over the next 16 frames. A line's delay at the tick's end
 * is its base length (gliding) plus its drift, motion x sin(phase); it moves there in a straight line, a step a frame
 * (the step's rounding carries into the next tick's start, the same whatever the blocks).
 */
static void control(halo_state *s)
{
    glide(&s->motion);
    const q31 depth = s->motion.value; /* Q12 frames */
    for (unsigned k = 0; k < LINES; k++) {
        s->base[k] = glide_length(s->base[k], s->base_target[k]);
        s->drift[k] += drift_rate[k];
        /* half the lines drift (the odd ones, 1657 to 4457 frames): enough to keep any mode from settling, and the
         * others are read whole, without interpolating, half the cost */
        int32_t swing = (k & 1u) ? ((int32_t)(jim_sine_q15_at(s->drift[k]) >> 1) * depth) >> 14 : 0;
        uint32_t end = s->base[k] + (uint32_t)swing;
        s->delay_step[k] = (int32_t)(end - s->delay[k]) >> 4;
        if (s->delay_step[k] == 0 || s->delay_step[k] == -1) {
            s->delay[k] = end; /* within 1/256 frame: there (a still line lands on its whole frame) */
            s->delay_step[k] = 0;
        }
        glide(&s->gain[k]);
    }
    s->pre = glide_length(s->pre, s->pre_target);
    s->pre_step = (int32_t)(s->pre - s->pre_delay) >> 4;
    if (s->pre_step == 0 || s->pre_step == -1) {
        s->pre_delay = s->pre;
        s->pre_step = 0;
    }
    glide(&s->damping);
    glide(&s->open);
    glide(&s->low_cut);
    glide(&s->shimmer_gain);
    glide(&s->width);
    glide(&s->mix);
}

/* The end of a tick: each delay where its steps took it. */
static void tick_done(halo_state *s)
{
    for (unsigned k = 0; k < LINES; k++) {
        s->delay[k] += (uint32_t)(s->delay_step[k] * (int32_t)SUB);
    }
    s->pre_delay += (uint32_t)(s->pre_step * (int32_t)SUB);
}

/*
 * A delay's output for n frames from `at` frames into the tick into `tap`: frame i's delay is d + step (at + i),
 * frames Q12, between the words d_int and d_int + 1 back, interpolated. Settled on a whole frame (no step), the words
 * in order, as interpolating with fraction 0 would give them.
 */
static void read_delay(jim_ring *ring, uint32_t d, int32_t step, uint32_t at, int32_t *burst, q31 *tap, uint32_t n)
{
    uint32_t first = d + (uint32_t)(step * (int32_t)at);
    if (step == 0 && (first & ((1u << FRAC_BITS) - 1u)) == 0u) {
        jim_ring_get(ring, first >> FRAC_BITS, tap, n);
        return;
    }
    uint32_t last = first + (uint32_t)(step * (int32_t)(n - 1u));
    uint32_t count = n + (first >> FRAC_BITS) - (last >> FRAC_BITS) + 1u;
    jim_ring_get(ring, (first >> FRAC_BITS) + 1u, burst, count < SPAN ? count : SPAN);
    uint32_t now = first;
#pragma GCC unroll 1
    for (uint32_t i = 0; i < n; i++) {
        uint32_t j = (first >> FRAC_BITS) - (now >> FRAC_BITS) + i; /* the older word; j + 1 the newer */
        q31 fraction = (q31)((now & ((1u << FRAC_BITS) - 1u)) << (31 - FRAC_BITS));
        tap[i] = q31_crossfade(burst[j + 1u], burst[j], fraction);
        now += (uint32_t)step;
    }
}

/* The triangle window of a shimmer head at phase p (0..SHIM_WINDOW-1): 0 at the ends, 1 in the middle, Q31. */
JIM_INLINE q31 window(uint32_t p)
{
    int32_t half = (int32_t)(SHIM_WINDOW / 2u);
    int32_t d = (int32_t)p - half;
    int32_t v = half - (d < 0 ? -d : d); /* 0..1024 */
    return v >= half ? Q31_MAX : (q31)((uint32_t)v << 21);
}

/*
 * One shimmer head over n frames into `octave` (first: written, else added). At frame t its phase is (t + offset) mod
 * the window, its delay SHIM_MIN + window - 1 - phase, falling a frame a frame: it reads every other word, an octave
 * up. Where the phase wraps it jumps back a window (its window is 0 there): a second burst.
 */
static void shimmer_head(halo_state *s, uint32_t offset, int32_t *burst, q31 *octave, uint32_t n, int first)
{
#pragma GCC unroll 1
    for (uint32_t j = 0; j < n;) {
        uint32_t phase = (s->clock + j + offset) & (SHIM_WINDOW - 1u);
        uint32_t m = SHIM_WINDOW - phase;
        m = m < n - j ? m : n - j;
        uint32_t d = SHIM_MIN + SHIM_WINDOW - 1u - phase;
        jim_ring_get(&s->shimmer, d - j, burst, 2u * m - 1u);
#pragma GCC unroll 1
        for (uint32_t q = 0; q < m; q++) {
            q31 v = q31_mul_q31(burst[2u * q], window(phase + q));
            octave[j + q] = first ? v : q31_add_sat(octave[j + q], v);
        }
        j += m;
    }
}

/* Pass A for line k: its damping and its gain (into the matrix), in place. */
static void line_out(halo_state *s, unsigned k, q31 *buffer, uint32_t n)
{
    q31 low = s->low[k];
    const q31 a = s->damping.value, g = s->gain[k].value;
#pragma GCC unroll 1
    for (uint32_t i = 0; i < n; i++) {
        low = lowpass(low, buffer[i], a);
        buffer[i] = q31_mul_q31(low, g) >> 1;
    }
    s->low[k] = low;
}

/*
 * Pass B: the Hadamard matrix over the eight lines, and the input joining them, signs alternating (the matrix's second
 * row). Its third and fourth rows, before the input joins, are the two sides: free.
 */
static void matrix(q31 *lines, const q31 *p, q31 open, q31 *left, q31 *right, uint32_t n)
{
#pragma GCC unroll 1
    for (uint32_t i = 0; i < n; i++) {
        q31 *x = lines + i;
        q31 in = (open == Q31_MAX ? p[i] : q31_mul_q31(p[i], open)) >> INJECT_SHIFT;
        q31 a0 = x[0] + x[SUB], a1 = x[0] - x[SUB];
        q31 a2 = x[2 * SUB] + x[3 * SUB], a3 = x[2 * SUB] - x[3 * SUB];
        q31 a4 = x[4 * SUB] + x[5 * SUB], a5 = x[4 * SUB] - x[5 * SUB];
        q31 a6 = x[6 * SUB] + x[7 * SUB], a7 = x[6 * SUB] - x[7 * SUB];
        q31 b0 = q31_add_sat(a0, a2), b1 = q31_add_sat(a1, a3), b2 = q31_sub_sat(a0, a2), b3 = q31_sub_sat(a1, a3);
        q31 b4 = q31_add_sat(a4, a6), b5 = q31_add_sat(a5, a7), b6 = q31_sub_sat(a4, a6), b7 = q31_sub_sat(a5, a7);
        q31 h2 = q31_add_sat(b2, b6), h3 = q31_add_sat(b3, b7);
        left[i] = h2;  /* + + - - + + - - */
        right[i] = h3; /* + - - + + - - + */
        x[0] = q31_add_sat(q31_add_sat(b0, b4), in);
        x[SUB] = q31_sub_sat(q31_add_sat(b1, b5), in);
        x[2 * SUB] = q31_add_sat(h2, in);
        x[3 * SUB] = q31_sub_sat(h3, in);
        x[4 * SUB] = q31_add_sat(q31_sub_sat(b0, b4), in);
        x[5 * SUB] = q31_sub_sat(q31_sub_sat(b1, b5), in);
        x[6 * SUB] = q31_add_sat(q31_sub_sat(b2, b6), in);
        x[7 * SUB] = q31_sub_sat(q31_sub_sat(b3, b7), in);
    }
}

/* A sub-block of n frames, within one tick: the passes, each a short loop. */
static void run(halo_state *s, const q31 *in_l, const q31 *in_r, q31 *out_l, q31 *out_r, uint32_t n)
{
    int32_t *lines = s->scratch;                   /* LINES x SUB: the taps, then what goes back in */
    q31 *left = lines + LINES * SUB, *right = left + SUB;
    q31 *p = right + SUB;                          /* the pre-delay's output, then the diffusers' */
    q31 *feed = p + SUB;                           /* what goes in; then what the shimmer hears */
    q31 *octave = feed + SUB;                      /* the shimmer heads' sum */
    int32_t *burst = octave + SUB;                 /* SPAN */
    const uint32_t at = s->clock & (SUB - 1u);

    /* the lines and the pre-delay read */
    for (unsigned k = 0; k < LINES; k++) {
        read_delay(&s->line[k], s->delay[k], s->delay_step[k], at, burst, lines + k * SUB, n);
    }
    read_delay(&s->predelay, s->pre_delay, s->pre_step, at, burst, p, n);

    /* the octave: two heads half a window apart (none while the shimmer is off: its ring is kept, so it comes in
     * with the tail as it is) */
    const q31 shimmer = s->shimmer_gain.value;
    if (shimmer != 0) {
        shimmer_head(s, 0u, burst, octave, n, 1);
        shimmer_head(s, SHIM_WINDOW / 2u, burst, octave, n, 0);
    }

    /* in: the mono sum, the low cut, into the pre-delay; the octave joins what left it */
    q31 cut = s->cut;
    const q31 low_cut = s->low_cut.value;
#pragma GCC unroll 1
    for (uint32_t i = 0; i < n; i++) {
        q31 m = (in_l[i] >> 1) + (in_r[i] >> 1);
        cut = lowpass(cut, m, low_cut);
        feed[i] = q31_sub_sat(m, cut);
    }
    if (shimmer != 0) {
#pragma GCC unroll 1
        for (uint32_t i = 0; i < n; i++) {
            p[i] = q31_add_sat(p[i], q31_mul_q31(octave[i], shimmer));
        }
    }
    s->cut = cut;
    jim_ring_put(&s->predelay, feed, n);

    /* the diffusers: v = p + g r, out r - g v, r the diffuser's line */
    for (unsigned k = 0; k < DIFFUSERS; k++) {
        jim_ring_get(&s->diffuser[k], diffuser_length[k], burst, n);
#pragma GCC unroll 1
        for (uint32_t i = 0; i < n; i++) {
            q31 r = burst[i];
            q31 v = q31_add_sat(p[i], k < 2u ? r - (r >> 2) : (r >> 1) + (r >> 3));
            burst[i] = v;
            p[i] = q31_sub_sat(r, k < 2u ? v - (v >> 2) : (v >> 1) + (v >> 3));
        }
        jim_ring_put(&s->diffuser[k], burst, n);
    }

    /* the loop: each line's damping, the sides, its gain; the matrix and the input; back into the lines */
    for (unsigned k = 0; k < LINES; k++) {
        line_out(s, k, lines + k * SUB, n);
    }
    matrix(lines, p, s->open.value, left, right, n);
    for (unsigned k = 0; k < LINES; k++) {
        jim_ring_put(&s->line[k], lines + k * SUB, n);
    }

    /* out: mid and side, the width, the mix; the mid, lowpassed, to the shimmer's ring */
    const q31 width = s->width.value, mix = s->mix.value;
    jim_svf alias = s->alias;
    q31 rumble = s->rumble;
    uint32_t tail = 0;
#pragma GCC unroll 1
    for (uint32_t i = 0; i < n; i++) {
        q31 mid = (left[i] >> 1) + (right[i] >> 1), side = q31_mul_q31((left[i] >> 1) - (right[i] >> 1), width);
        q31 x_l = in_l[i], x_r = in_r[i]; /* read before out[i] is written: in place is allowed (ADR 0007) */
        out_l[i] = q31_crossfade(x_l, shift_sat(mid + side, WET_SHIFT), mix);
        out_r[i] = q31_crossfade(x_r, shift_sat(mid - side, WET_SHIFT), mix);
        q31 heard = jim_svf_step_g(&alias, ALIAS_A1, ALIAS_A2, ALIAS_G_HALF, left[i]).low;
        rumble = lowpass(rumble, heard, RUMBLE);
        feed[i] = q31_sub_sat(heard, rumble);
        tail += (uint32_t)((mid < 0 ? -(mid >> 1) : mid >> 1) >> 11);
    }
    s->alias = alias;
    s->rumble = rumble;
    s->tail_sum += tail;
    jim_ring_put(&s->shimmer, feed, n);
}

/* log2(x) in Q8, x > 0: the octave, and the next 8 bits as a straight line between. */
static int32_t log2_q8(uint32_t x)
{
    int32_t octave = 0; /* the top bit's place, by halves (no libgcc: a clz is a call on the Blackfin) */
    for (int step = 16; step > 0; step >>= 1) {
        if (x >> (octave + step)) {
            octave += step;
        }
    }
    uint32_t frac = octave >= 8 ? (x >> (octave - 8)) & 255u : (x << (8 - octave)) & 255u;
    return octave * 256 + (int32_t)frac;
}

/*
 * The picture's glow, once a call: the tail's mean level this call, smoothed over about 0.2 s, in decibels from
 * -60 dB (dark) to -24 (full), and along that exponentially (2^(2x) - 1 over 3). The rings travel out at up to one a
 * second with it, still while frozen (the tail held).
 */
static void follow(halo_state *s, uint32_t frames)
{
    const int32_t k = (int32_t)frames * 7; /* Q16: frames / 0.2 s of them */
    int32_t mean = (int32_t)(s->tail_sum / frames);
    s->tail_sum = 0;
    s->heard_x += ((((mean << 8) - s->heard_x) >> 4) * k) >> 12;
    int32_t heard = s->heard_x >> 8, glow = 0;
    if (heard > 0) {
        /* mean |mid| >> 12 in octaves: a sine at -24 dBFS has a mean of about 2^14.6 (3738 Q8 of log2); six octaves */
        int32_t x = ((log2_q8((uint32_t)heard) - 3738 + 6 * 256) * 43) >> 8;
        x = x < 0 ? 0 : x > 256 ? 256 : x;
        glow = ((((256 + ((2 * x) & 255)) << ((2 * x) >> 8)) - 256) * 85) >> 8;
        glow = glow > 256 ? 256 : glow;
    }
    s->glow = glow;
    if (!s->frozen) {
        s->ripple += ((uint32_t)glow * frames * 380u) >> 16; /* one ring a second at full glow */
    }
}

static void process(void *state, const q31 *in_l, const q31 *in_r, q31 *out_l, q31 *out_r, uint32_t frames)
{
    halo_state *s = state;
    if (s->line[0].data == NULL) { /* no bulk: the input as it comes */
#pragma GCC unroll 1
        for (uint32_t i = 0; i < frames; i++) {
            out_l[i] = in_l != NULL ? in_l[i] : 0;
            out_r[i] = in_r != NULL ? in_r[i] : 0;
        }
        return;
    }
    for (uint32_t done = 0; done < frames;) {
        const uint32_t at = s->clock & (SUB - 1u);
        if (at == 0u) {
            control(s);
        }
        uint32_t n = SUB - at;
        n = frames - done < n ? frames - done : n;
        run(s, in_l != NULL ? in_l + done : silence, in_r != NULL ? in_r + done : silence, out_l + done, out_r + done,
            n);
        s->clock += n;
        if ((s->clock & (SUB - 1u)) == 0u) {
            tick_done(s);
        }
        done += n;
    }
    if (frames) {
        follow(s, frames);
    }
}

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    halo_state *s = state;
    int32_t *bulk = config->bulk;
    uint32_t words = bulk != NULL ? config->bulk_bytes / sizeof(int32_t) : 0u;
    if (words >= BULK_WORDS) {
        int32_t *at = bulk;
        jim_ring_init(&s->predelay, at, PREDELAY_WORDS);
        at += PREDELAY_WORDS;
        for (unsigned k = 0; k < DIFFUSERS; k++) {
            jim_ring_init(&s->diffuser[k], at, diffuser_length[k]); /* exactly its delay: read, then overwritten */
            at += diffuser_length[k];
        }
        for (unsigned k = 0; k < LINES; k++) {
            jim_ring_init(&s->line[k], at, line_length[k] + LINE_MORE);
            at += line_length[k] + LINE_MORE;
        }
        jim_ring_init(&s->shimmer, at, SHIM_WORDS);
        at += SHIM_WORDS;
        s->scratch = config->audio_scratch != NULL && config->audio_scratch_bytes >= SCRATCH_WORDS * sizeof(int32_t)
                         ? config->audio_scratch
                         : at; /* no fast scratch: bulk's end (slower, the same bits) */
    }
    s->open.target = Q31_MAX;
    for (uint8_t i = 0; i < JIM_PARAM_COUNT; i++) {
        set_param(s, i, jim_engine_halo.params[i].initial);
    }
    /* Start at the initial values, not gliding up from zero. */
    for (unsigned k = 0; k < LINES; k++) {
        s->base[k] = s->delay[k] = s->base_target[k];
        s->gain[k].value = s->gain[k].target;
        s->drift[k] = (uint32_t)k << 29;
    }
    s->pre = s->pre_delay = s->pre_target;
    s->damping.value = s->damping.target;
    s->open.value = s->open.target;
    s->low_cut.value = s->low_cut.target;
    s->shimmer_gain.value = s->shimmer_gain.target;
    s->width.value = s->width.target;
    s->mix.value = s->mix.target;
    s->motion.value = s->motion.target;
}

static void handle_event(void *state, const jim_event *event)
{
    halo_state *s = state;
    if (event->type == JIM_EVENT_PARAM) {
        set_param(s, event->param, event->value);
    } else if (event->type == JIM_EVENT_TAP && event->param == JIM_HALO_TAP_FREEZE) {
        freeze(s, !s->frozen);
    }
}

/* ---- the screen ---- */

#define S JIM_SUB
#define KAPPA 145 /* 0.5523 x 256: a quarter ellipse as a cubic */
#define RINGS 6
static const jim_rgb565 blue = JIM_RGB(0x5b, 0x8d, 0xff), blue_faded = JIM_RGB(0x22, 0x35, 0x60);
static const jim_rgb565 white = JIM_RGB(0xee, 0xee, 0xee);

static JIM_COLD void ellipse(jim_path *p, int cx, int cy, int rx, int ry)
{
    const int kx = rx * KAPPA >> 8, ky = ry * KAPPA >> 8;
    jim_move(p, cx + rx, cy);
    jim_curve_to(p, cx + rx, cy + ky, cx + kx, cy + ry, cx, cy + ry);
    jim_curve_to(p, cx - kx, cy + ry, cx - rx, cy + ky, cx - rx, cy);
    jim_curve_to(p, cx - rx, cy - ky, cx - kx, cy - ry, cx, cy - ry);
    jim_curve_to(p, cx + kx, cy - ry, cx + rx, cy - ky, cx + rx, cy);
    jim_close(p);
}

static JIM_COLD void stroke(const jim_canvas *c, const jim_path *p, jim_rgb565 colour, int width, int alpha)
{
    jim_style st = JIM_STYLE(colour);
    st.width = width;
    st.cap = JIM_CAP_ROUND;
    st.alpha = alpha > 256 ? 256 : alpha;
    jim_stroke(c, p, &st);
}

/*
 * The halo: rings in perspective, born small at the middle and travelling out as the tail sounds, fading as they go
 * (sooner when the tone is dark: the damping). How far they reach is the space (blue); how bright, the tail's level
 * (smoothed); silent, a faint still halo; frozen, they stop where they are. The shimmer (white) puts sparks on them,
 * each fixed to its ring, travelling with it.
 */
static JIM_COLD void visual(const void *state, const struct jim_canvas *canvas, int x0, int y0, int x1, int y1)
{
    const halo_state *s = state;
    const jim_canvas *c = canvas;
    const int cx = (x0 + x1) * S / 2, cy = (y0 + y1) * S / 2;
    /* seen from a little above: each ring 0.3 as tall as wide, the outermost filling the height at the largest space */
    const int squash = 77; /* height over width, 256ths */
    int widest = ((y1 - y0) / 2 - 2) * 256 / squash;
    widest = widest < (x1 - x0) / 2 - 8 ? widest : (x1 - x0) / 2 - 8;
    const int reach = widest * S * (128 + (s->space * 128 >> 15)) >> 8; /* the outer ring's half width */
    const int bright = 96 + (s->glow * 160 >> 8);
    const int keep = 1 + ((Q15_MAX - s->tone) >> 13); /* how fast the rings fade: 1 (bright tone) to 4 (dark) */
    jim_path p;
    for (int j = 0; j < RINGS; j++) {
        const uint32_t travel = s->ripple + (uint32_t)j * 65536u;
        const uint32_t f = (travel % (RINGS * 65536u)) / RINGS; /* 0..65535: from the middle to the reach */
        const uint32_t id = travel / (RINGS * 65536u) * RINGS + (uint32_t)j;
        int fade = 256 - (int)(f >> 8); /* 256 .. 0 */
        int alpha = 256;
        for (int n = 0; n < keep; n++) {
            alpha = alpha * fade >> 8;
        }
        if (f < 8192u) {
            alpha = alpha * (int)(f >> 5) >> 8; /* born fading in */
        }
        alpha = alpha * bright >> 8;
        if (alpha < 8) {
            continue;
        }
        const int rx = (int)((uint32_t)reach * (f >> 4) >> 12) + 2 * S, ry = rx * squash >> 8;
        jim_path_begin(&p, 0, 0);
        ellipse(&p, cx, cy, rx, ry);
        stroke(c, &p, blue, 24, alpha);
        /* the shimmer's sparks: up to four on this ring, at angles fixed to it */
        const int sparks = s->shimmer_v * 4;
        if (sparks > 0) {
            jim_path_begin(&p, 0, 0);
            int any = 0;
            for (int k = 0; k < 4 && k * 32768 < sparks; k++) {
                uint32_t h = (id * 0x9E3779B1u + (uint32_t)k * 0x85EBCA77u);
                h ^= h >> 13;
                h *= 0x2C1B3C6Du;
                const uint32_t angle = h; /* a turn is 2^32 */
                const int x = cx + (jim_sine_q15_at(angle + 0x40000000u) * rx >> 15);
                const int y = cy + (jim_sine_q15_at(angle) * ry >> 15);
                const int r = S + 2 * S * (int)(256 - (f >> 8)) / 256;
                jim_move(&p, x - r, y);
                jim_line_to(&p, x + r, y);
                jim_move(&p, x, y - r);
                jim_line_to(&p, x, y + r);
                any = 1;
            }
            if (any) {
                stroke(c, &p, white, 18, alpha * (64 + (s->shimmer_v >> 7)) >> 8);
            }
        }
    }
    /* the middle: where the sound comes in */
    jim_path_begin(&p, 0, 0);
    ellipse(&p, cx, cy, 3 * S, 3 * S * squash >> 8);
    stroke(c, &p, s->frozen ? blue : blue_faded, 22, 256);
    char text[8];
    jim_decimal(text, s->glow * 100 >> 8);
    jim_ui_note("halo.glow", text, x0, y0, x1 - x0, y1 - y0);
    jim_ui_note("halo.frozen", s->frozen ? "yes" : "no", x0, y0, x1 - x0, y1 - y0);
}

static JIM_COLD int animating(const void *state)
{
    const halo_state *s = state;
    return s->glow > 0;
}

/* Space as its decay time, pre-delay in milliseconds, the low cut in hertz. */
static JIM_COLD int show(const void *state, uint32_t param, char *text, uint32_t max)
{
    const halo_state *s = state;
    char n[12];
    if (param == JIM_HALO_PARAM_SPACE) {
        /* the decay time in tenths of a second: 2^(rt60_log2) x 10 */
        uint32_t tenths = (exp2_int(s->rt60_log2 + (4 << 16)) * 10u + 8u) >> 4;
        jim_decimal(text, (int32_t)(tenths / 10u));
        if (tenths < 100u) {
            jim_str_append(text, (int)max, ".");
            jim_decimal(n, (int32_t)(tenths % 10u));
            jim_str_append(text, (int)max, n);
        }
        jim_str_append(text, (int)max, " sec");
        return s->space * 1000 / Q15_MAX;
    }
    if (param == JIM_HALO_PARAM_PREDELAY) {
        uint32_t ms = ((s->pre_target >> FRAC_BITS) * 1000u + 22050u) / 44100u;
        jim_decimal(text, (int32_t)ms);
        jim_str_append(text, (int)max, "ms");
        return (int)(((s->pre_target >> FRAC_BITS) - PREDELAY_MIN) * 1000u / (PREDELAY_FRAMES - PREDELAY_MIN));
    }
    if (param == JIM_HALO_PARAM_LOW_CUT) {
        /* the coefficient is 2 pi f / fs x 2^31: f = a x 44100 / (2 pi 2^31) */
        uint32_t hz = (uint32_t)(((uint32_t)s->low_cut.target >> 12) * 7019u >> 15) >> 4;
        jim_decimal(text, (int32_t)hz);
        jim_str_append(text, (int)max, "hz");
        return s->low_cut_v * 1000 / Q15_MAX;
    }
    return -2;
}

const jim_module jim_engine_halo = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_EFFECT,
    .id = "org.jimos.halo",
    .name = "halo",
    .flags = JIM_FLAG_TAIL,
    .state_size = sizeof(halo_state),
    .state_align = _Alignof(halo_state),
    .bulk_size = BULK_WORDS * sizeof(int32_t), /* 136 KB: the lines, the pre-delay, the octave's ring, the scratch */
    /* the effects list (ABI 5): space on blue, tone on green, the mix on white */
    .listed = { JIM_HALO_PARAM_SPACE + 1u, JIM_HALO_PARAM_TONE + 1u, JIM_HALO_PARAM_MIX + 1u },
    .params = {
        [JIM_HALO_PARAM_SPACE] = { "space", 18000 },     /* 5 s */
        [JIM_HALO_PARAM_TONE] = { "tone", 22000 },        /* a = 0.82 */
        [JIM_HALO_PARAM_SHIMMER] = { "shimmer", 0 },
        [JIM_HALO_PARAM_MIX] = { "mix", 10000 },         /* 0.3 */
        [JIM_HALO_PARAM_PREDELAY] = { "pre-delay", 3600 }, /* 22 ms */
        [JIM_HALO_PARAM_LOW_CUT] = { "low cut", 14100 },   /* 80 Hz */
        [JIM_HALO_PARAM_MOTION] = { "motion", 15000 },
        [JIM_HALO_PARAM_WIDTH] = { "width", Q15_MAX },
    },
    .taps = { [JIM_HALO_TAP_FREEZE] = "freeze" },
    .help = { "a chapel to a cathedral: space", "shimmer: the tail an octave up, fed back",
              "freeze: holds the tail" },
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .animating = animating,
    .visual = visual,
    .show = show,
};
