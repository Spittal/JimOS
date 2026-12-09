/*
 * FWFFT: a spectral effect (the owner: "do some crazy digital FFT things"). The sound is cut into overlapping frames,
 * each turned into its spectrum, the spectrum's bins played with, and the frames put back together.
 *
 * The frames (a short-time Fourier transform, overlap-add):
 *   m       the input as mono, (left + right) / 2, kept in a ring of the last 256 frames
 *   frame   every 128 frames (2.9 ms), the last 256 times a sine window, sin(pi (n + 1/2) / 256): jim_fft_real gives
 *           127 bins of 172 Hz (DC and the top bin pass through as they are; frozen, they are dropped)
 *   bins    each bin as a level and an angle (CORDIC, 12 steps: within 0.03 degrees), then, in order:
 *           smear   the level follows the bin's with a one-pole, live (0) to over about 3 s: 2^(-10 v) of the way a
 *                   frame; frozen (blue's click), it holds, and the angle keeps turning as it last did
 *           hold    (not while frozen) each bin, when its count runs out, takes the level and the turn it has now and
 *                   keeps them for a random 1 to 2H frames (H 8 to 724: 23 ms to 2.1 s on average), its angle turning
 *                   on as it last did: steady tones that start and stop each in its own time (the owner, after
 *                   Autechre's nineFly, 2026-12-08: thin held sines, with the gate only the peaks)
 *           gate    two-sided, off in the middle (a detent). Right: a level under the threshold t (a share of the
 *                   loudest bin's) is gone, between t and 2t it rises from 0 to 2t (no division, no step); t is
 *                   0.7 x 2^(-10 (1 - v)), v the right half as 0..1: -63 to -3 dB. Left: the bins in 8 bands (an
 *                   octave each below 4 kHz, then 4-6.9, 6.9-11, 11-16.5, 16.5-22 kHz) muted on 16ths, each band in
 *                   a one-bar pattern of its own (a hash of the band and the step), up to 7/8 of them at the end: the
 *                   transport's 16ths while it plays, else 16ths at its tempo (120 BPM without one)
 *           blur/crush  two-sided, off in the middle. Right: runs of g bins (2 to 24) all take their first one's
 *                   level: a coarse, stepped spectrum. Left: the levels blurred across the bins, a one-pole up the
 *                   bins and another down them (no phase: the blur is symmetric), its pole a = 2^(-4 u), u the left
 *                   half as 0..1: from none to about 16 bins (2.7 kHz) wide. After the gate: peaks blurred into
 *                   soft round blobs, with the smear blurred in time too
 *           shift   bin k takes bin k - s's level (s -48..48 bins, +-8 kHz): the partials all move by the same
 *                   number of hertz, so harmonics stop being harmonic (metallic, bell-like)
 *           scramble  and bin k + r (r a hash of k and the time, -d..d, rolled again every 8 frames: 23 ms):
 *                   a granular shuffle of the spectrum
 *           angle   a phase vocoder's: a bin fed by itself, live, keeps its own angle (so with every control at 0 the
 *                   sound comes back as it went in, but for the rounding); fed by another bin, or frozen, it turns each
 *                   frame by its own centre's turn (k half turns) plus the source's deviation from that
 *           phase   the angle moved towards k half turns less a quarter (0 to the middle: every bin lined up on the
 *                   frame's middle, a buzz at 344 Hz, the frame rate: a robot; odd about the middle, so the window
 *                   leaves it no DC), then spread at random (to max: a whisper)
 *   back    the inverse transform (a complex one of 128 points and the real-input unpacking, below), the sine window
 *           again, added into the output ring: the two windows' squares sum to exactly 1 at this overlap
 *   out     dry + mix (wet - dry), the dry delayed as the wet is (320 frames, 7.3 ms: the frame, and half a hop for
 *           the work), so a half mix doesn't comb
 *
 * The cost is in the transforms (bench/bench_effect.c): the forward one with the bins' work runs on the frame's
 * boundary, the inverse half a hop later, so a 64-frame chunk carries one of the two, never both. Every frame's work
 * starts at a fixed frame count, not where a block happens to begin: the output is the same for any block size. The
 * mix glides per frame (1/128 of the way, as the drive's); the bins' controls change a frame at a time, and the
 * windows' overlap crossfades each change over 2.9 ms.
 *
 * Memory: the rings, the bins' arrays and two tables (the window, the twiddles) in bulk (12.6 KB: SDRAM on the unit),
 * read and written in runs (a 16-frame sub-block's words in one burst, the bins' arrays in order); the transform in
 * the host's audio scratch (exactly 1 KB), or the end of bulk if there is none. No bulk: the input passes through.
 *
 * The picture: the wet spectrum as stacked lines (a ridge plot), newest at the front. Every 20 frames (58 ms) the
 * loudest level in each of 28 bands (log spaced) becomes a line's heights, in dB over 60 dB; the lines move back
 * smoothly between pushes (by time, not frames drawn), each hiding those behind it with a solid black fill.
 *
 * Fixed point (jim/dsp/fixed.h, jim/dsp/fft.h): Q31 signal, angles as 32-bit turns (jim_sine_at's), no 64-bit
 * arithmetic, no floats, no division on the audio path.
 */
#include "jim/engines/fwfft.h"

#include <stddef.h>

#include "jim/dsp/fft.h"
#include "jim/dsp/osc_sine.h"
#include "jim/gfx.h"
#include "jim/path.h"
#include "jim/ui.h"

#define BITS 8u
#define N (1u << BITS)    /* 256: a frame */
#define MASK (N - 1u)
#define BINS (N / 2u)     /* 128 complex points: bins 1..127 are used */
#define HOP (N / 2u)      /* 128 frames between frames */
#define SUB 16u           /* frames a burst */
#define LATENCY (N + HOP / 2u) /* 320: the wet's delay, and the dry's */
#define SMOOTH_SHIFT 7
#define HALF_TURN 0x80000000u
#define CORDIC_STEPS 12u
#define INV_CORDIC_GAIN 1304065800 /* 2^31 / 1.64676: the CORDIC's gain (12 steps), out */
#define GATE_TOP 1503238554        /* 0.7 */
#define SHIFT_MOST 48
#define SCRAMBLE_MOST 32u
#define CRUSH_MOST 24u
#define SCRAMBLE_HOPS_SHIFT 3      /* the scramble rolled again every 8 frames */
#define DETENT 330                 /* either side of a two-sided control's middle: the middle itself */
#define HOLD_MOST 724u             /* frames a hold on average at the end: 2.1 s */
#define BAND_COUNT 8u
#define BAND_MOST 57344u           /* 7/8 of the bands muted at the end, of 65536 */
#define TICKS_A_STEP (JIM_PPQN / 4u)
#define FREE_STEP_Q16 361267200u   /* a 16th at 120 BPM: 5512.5 frames, Q16 */

/* The picture's history */
#define POINTS 28u
#define LINES 16u
#define EASE 3u                  /* points easing in and out at the spectrum's ends */
#define SHOWN (POINTS + 2u * EASE)
_Static_assert(EASE + 1u == 4u, "the picture's ends ease in quarters (visual: a shift)");
#define VISIBLE 11u               /* lines shown, and one on its way in */
#define PUSH_HOPS 20u                /* a line every 20 frames: 58 ms */
#define PUSH_FRAMES (PUSH_HOPS * HOP)

/* Bulk, in words */
#define IN_AT 0u
#define OUT_AT (IN_AT + N)
#define DRY_L_AT (OUT_AT + N)
#define DRY_R_AT (DRY_L_AT + LATENCY)
#define SPEC_AT (DRY_R_AT + LATENCY) /* the spectrum between the two halves of the work: 128 complex */
#define LEVEL_AT (SPEC_AT + N)       /* each bin's smeared level (the CORDIC's scale) */
#define HEARD_AT (LEVEL_AT + BINS)   /* each bin's angle last frame, as heard */
#define DEV_AT (HEARD_AT + BINS)     /* each bin's turn's deviation from its centre's (held while frozen) */
#define ANGLE_AT (DEV_AT + BINS)     /* each bin's angle out */
#define PEAK_AT (ANGLE_AT + BINS)    /* the bands' loudest since the last line */
#define HISTORY_AT (PEAK_AT + 32u)   /* LINES x POINTS bytes */
#define WINDOW_AT (HISTORY_AT + LINES * POINTS / 4u) /* the sine window, N words (init) */
#define TWIDDLE_AT (WINDOW_AT + N)  /* W^k, k = 1..64, as complex: the inverse's unpacking (init) */
#define HOLD_LEVEL_AT (TWIDDLE_AT + N / 2u + 2u) /* each bin's held level */
#define HOLD_DEV_AT (HOLD_LEVEL_AT + BINS)       /* and its held turn's deviation */
#define HOLD_LEFT_AT (HOLD_DEV_AT + BINS)        /* and the frames it holds them yet, 16 bits each */
#define SHARP_AT (HOLD_LEFT_AT + BINS / 2u)    /* each bin's level before the blur */
#define SCRATCH_AT (SHARP_AT + BINS)
#define BULK_WORDS (SCRATCH_AT + N)

static const q31 silence[SUB];

/* atan(2^-i) in 32-bit turns, i = 0..11: the CORDIC's steps. */
static const uint32_t cordic_angle[CORDIC_STEPS] = {
    536870912, 316933406, 167458907, 85004756, 42667331, 21354465, 10679838, 5340245, 2670163, 1335087, 667544, 333772,
};

/* 2^(-i / 16) in Q31, i = 0..16. */
static const q31 exp2_down_table[17] = {
    2147483647, 2056437387, 1969251188, 1885761398, 1805811301, 1729250827, 1655936265, 1585730000, 1518500250,
    1454120821, 1392470869, 1333434672, 1276901417, 1222764986, 1170923762, 1121280436, 1073741824,
};

/* The picture's bands: band p is bins band_first[p] .. band_first[p + 1] - 1, log spaced above 16. */
static const uint8_t band_first[POINTS + 1u] = { 1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13, 14, 15,
                                                 16, 17, 19, 23, 27, 32, 38, 45, 54, 64, 76, 91, 108, 128 };

/* The band gates' bands: band b is bins band_edge[b] .. band_edge[b + 1] - 1 (172 Hz a bin). */
static const uint8_t band_edge[BAND_COUNT + 1u] = { 1, 3, 6, 12, 24, 40, 64, 96, 128 };

typedef struct glider {
    q31 value, target;
} glider;

typedef struct fwfft_state {
    int32_t *bulk;      /* null: no bulk, the input passes through */
    q31 *scratch;       /* N words of fast memory, inside process() only */
    uint32_t t;         /* frames since the start: where every frame's work falls */
    uint32_t dry_at;    /* t mod LATENCY */
    uint32_t hops;      /* frames transformed */
    uint32_t seed;      /* the whisper's and the scramble's randomness */
    uint32_t pushed_at; /* t when the newest line was pushed (the picture) */
    glider mix;
    q31 smear;          /* of the way a frame: Q31_MAX live */
    q31 gate;           /* the threshold's share of the loudest bin; 0 off */
    q31 blur;           /* the blur's pole: of the way a bin; 0 off */
    const jim_clock *clock; /* the transport's (the core's state, read only), or null */
    uint32_t step;      /* 16ths counted here when the transport doesn't play */
    uint32_t step_q16;  /* frames into the 16th, Q16 */
    uint32_t live[BINS / 32u]; /* bit k: bin k this frame is the sound as it is now (not frozen or held) */
    uint16_t hold;      /* frames a hold on average; 0 off */
    uint16_t bands;     /* the share of bands muted, of 65536; 0 off */
    q15 shift_v, phase_v, smear_v, scramble_v, gate_v, blur_crush_v, hold_v;
    int8_t shift;       /* bins */
    uint8_t scramble;   /* bins either way */
    uint8_t crush;      /* bins a run */
    uint8_t frozen;
    uint8_t newest;     /* the history's newest line */
    uint8_t quiet;      /* lines pushed silent in a row, up to LINES */
} fwfft_state;

/* ---- arithmetic ---- */

/* 2^(-e / 65536) in Q31, e >= 0. */
static q31 exp2_down(int32_t e)
{
    if (e <= 0) {
        return Q31_MAX;
    }
    uint32_t whole = (uint32_t)e >> 16;
    if (whole > 30u) {
        return 0;
    }
    uint32_t f = (uint32_t)e & 0xFFFFu, i = f >> 12, r = f & 4095u;
    q31 v = exp2_down_table[i] - (q31)((((uint32_t)(exp2_down_table[i] - exp2_down_table[i + 1u]) >> 4) * r) >> 8);
    return v >> whole;
}

/* The bin's level (times the CORDIC's gain 1.647, halved) and angle, by 12 vectoring steps (the angle within
 * atan 2^-11, 0.03 degrees: -66 dB), each step's direction a mask, not a branch. |re|, |im| <= 1. */
JIM_INLINE q31 polar(q31 re, q31 im, uint32_t *angle)
{
    q31 x = re >> 1, y = im >> 1;
    const q31 left = x >> 31; /* into the right half-plane first: the steps reach +-99.9 degrees */
    x = (x ^ left) - left;
    y = (y ^ left) - left;
    uint32_t a = (uint32_t)left & HALF_TURN;
#pragma GCC unroll 1
    for (uint32_t i = 0; i < CORDIC_STEPS; i++) {
        const q31 down = y >> 31; /* y < 0: turn the other way */
        const q31 xs = x >> i, ys = y >> i;
        x += (ys ^ down) - down;
        y -= (xs ^ down) - down;
        a += (cordic_angle[i] ^ (uint32_t)down) - (uint32_t)down;
    }
    *angle = a;
    return x;
}

JIM_INLINE uint32_t next_random(uint32_t seed)
{
    return seed * 1664525u + 1013904223u;
}

/* ---- the controls ---- */

/* A two-sided control's value as its side's amount, 0..Q15_MAX: right of the middle positive, left negative, the
 * middle and a detent either side of it 0. Each half is twice as fine as the whole: the right half is exactly what
 * the one-sided control it grew from was over its whole travel. */
static int32_t sided(q15 v)
{
    int32_t d = (int32_t)v - 16384;
    if (d > -DETENT && d < DETENT) {
        return 0;
    }
    d *= 2;
    return d > Q15_MAX ? Q15_MAX : d < -Q15_MAX ? -Q15_MAX : d;
}

static void set_param(fwfft_state *s, uint8_t index, q15 v)
{
    v = v < 0 ? 0 : v;
    switch (index) {
    case JIM_FWFFT_PARAM_SMEAR:
        s->smear_v = v;
        s->smear = v == 0 ? Q31_MAX : exp2_down((int32_t)v * 20); /* 2^(-10 v) */
        break;
    case JIM_FWFFT_PARAM_SHIFT:
        s->shift_v = v;
        s->shift = (int8_t)((((int32_t)v * (2 * SHIFT_MOST + 1)) >> 15) - SHIFT_MOST);
        break;
    case JIM_FWFFT_PARAM_GATE: {
        const int32_t g = sided(v);
        s->gate_v = v;
        s->gate = g <= 0 ? 0 : q31_mul_q31(exp2_down((Q15_MAX - g) * 20), GATE_TOP);
        s->bands = (uint16_t)(g >= 0 ? 0u : ((uint32_t)-g * (BAND_MOST >> 8)) >> 7); /* of 65536 */
        break;
    }
    case JIM_FWFFT_PARAM_MIX: s->mix.target = q15_to_q31(v); break;
    case JIM_FWFFT_PARAM_PHASE: /* a detent either side of the middle is the robot itself */
        s->phase_v = v > 16384 - 330 && v < 16384 + 330 ? 16384 : v;
        break;
    case JIM_FWFFT_PARAM_SCRAMBLE:
        s->scramble_v = v;
        s->scramble = (uint8_t)(((uint32_t)v * (SCRAMBLE_MOST + 1u)) >> 15);
        break;
    case JIM_FWFFT_PARAM_BLUR_CRUSH: {
        const int32_t g = sided(v);
        s->blur_crush_v = v;
        s->crush = (uint8_t)(1u + (g > 0 ? ((uint32_t)g * CRUSH_MOST) >> 15 : 0u));
        s->blur = g >= 0 ? 0 : exp2_down(-g * 8); /* 2^(-4 u) */
        break;
    }
    case JIM_FWFFT_PARAM_HOLD:
        if (v != 0 && s->hold == 0u && s->bulk != NULL) { /* on: every bin takes the sound as it is now */
            uint16_t *left = (uint16_t *)(s->bulk + HOLD_LEFT_AT);
            for (uint32_t k = 0; k < BINS; k++) {
                left[k] = 0;
            }
        }
        s->hold_v = v;
        s->hold = (uint16_t)(v == 0 ? 0 : q31_mul_q31(exp2_down((Q15_MAX - v) * 13), (q31)HOLD_MOST)); /* 2^(6.5 v) */
        s->hold = s->hold == 0u && v != 0 ? 1u : s->hold;
        break;
    default: break;
    }
}

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    fwfft_state *s = state;
    uint32_t words = config->bulk != NULL ? config->bulk_bytes / sizeof(int32_t) : 0u;
    if (words >= BULK_WORDS) {
        s->bulk = config->bulk;
        for (uint32_t n = 0; n < N; n++) { /* the sine window: sin(pi (n + 1/2) / N) */
            s->bulk[WINDOW_AT + n] = jim_sine_at((2u * n + 1u) << (32u - 2u - BITS));
        }
        jim_complex *twiddle = (jim_complex *)(s->bulk + TWIDDLE_AT);
        for (uint32_t k = 1; k <= BINS / 2u; k++) {
            twiddle[k - 1u] = jim_fft_twiddle(k, BITS);
        }
        s->scratch = config->audio_scratch != NULL && config->audio_scratch_bytes >= N * sizeof(q31)
                         ? config->audio_scratch
                         : s->bulk + SCRATCH_AT;
    }
    s->seed = 1u;
    s->clock = config->transport != NULL ? &config->transport->state->clock : NULL; /* read, never written (ABI 7) */
    for (uint8_t i = 0; i < JIM_PARAM_COUNT; i++) {
        if (jim_engine_fwfft.params[i].name != NULL) {
            set_param(s, i, jim_engine_fwfft.params[i].initial);
        }
    }
    s->mix.value = s->mix.target;
    s->quiet = LINES;
}

static void handle_event(void *state, const jim_event *event)
{
    fwfft_state *s = state;
    if (event->type == JIM_EVENT_PARAM) {
        set_param(s, event->param, event->value);
    } else if (event->type == JIM_EVENT_TAP && event->param == JIM_FWFFT_TAP_FREEZE) {
        s->frozen = (uint8_t)!s->frozen;
    }
}

/* ---- the picture's data (on the audio path, every 20 frames) ---- */

static uint32_t leading_zeros(uint32_t v) /* v != 0 */
{
    uint32_t n = 0;
    if (v <= 0x0000FFFFu) { n += 16u; v <<= 16; }
    if (v <= 0x00FFFFFFu) { n += 8u; v <<= 8; }
    if (v <= 0x0FFFFFFFu) { n += 4u; v <<= 4; }
    if (v <= 0x3FFFFFFFu) { n += 2u; v <<= 2; }
    if (v <= 0x7FFFFFFFu) { n += 1u; }
    return n;
}

/* A band's loudest (|X| / 2) as a height 0..255: 51 dB up from -69 dB under a full-scale sine's. log2 by the top bit
 * and the bits under it read as a straight line (within 0.09 octave). */
static uint8_t height_of(q31 level)
{
    if (level <= 0) {
        return 0;
    }
    uint32_t z = leading_zeros((uint32_t)level); /* 1..31 */
    uint32_t top = 31u - z;                      /* the top bit: log2 is top - 31 and a fraction */
    uint32_t fraction = top >= 8u ? ((uint32_t)level >> (top - 8u)) & 255u : ((uint32_t)level << (8u - top)) & 255u;
    int32_t log2_q8 = ((int32_t)top - 31) * 256 + (int32_t)fraction; /* log2(level / 2^31) in 1/256 octaves */
    int32_t h = ((log2_q8 + 3482) * 120) >> 10;                       /* +13.6 octaves, over 8.5 of them */
    return (uint8_t)(h < 0 ? 0 : h > 255 ? 255 : h);
}

static void push_line(fwfft_state *s)
{
    q31 *peak = s->bulk + PEAK_AT;
    uint8_t newest = (uint8_t)((s->newest + 1u) % LINES);
    uint8_t *line = (uint8_t *)(s->bulk + HISTORY_AT) + newest * POINTS;
    uint32_t any = 0;
    for (uint32_t p = 0; p < POINTS; p++) {
        line[p] = height_of(peak[p]);
        any |= line[p];
        peak[p] = 0;
    }
    s->newest = newest;
    s->pushed_at = s->t;
    s->quiet = any ? 0u : (uint8_t)(s->quiet < LINES ? s->quiet + 1u : LINES);
}

/* ---- the two halves of a frame's work ---- */

/* Each bin out: its source (shift, scramble), its angle (the phase vocoder's, the phase control), rectangular; with
 * `fancy` (a constant: a copy each), also the hold's live bins and the blur's noise. The randomness's seed back. */
JIM_INLINE uint32_t bins_out(fwfft_state *s, const jim_complex *bin, uint32_t seed, const int fancy)
{
    int32_t *bulk = s->bulk;
    jim_complex *spec = (jim_complex *)(bulk + SPEC_AT);
    uint32_t *out_angle = (uint32_t *)(bulk + ANGLE_AT);
    q31 *peak = bulk + PEAK_AT;
    const int32_t shift = s->shift;
    const uint32_t spread = s->scramble, epoch = s->hops >> SCRAMBLE_HOPS_SHIFT;
    const q15 phase = s->phase_v;
    const q31 towards = phase < 16384 ? (q31)((uint32_t)phase << 17) : Q31_MAX;          /* 0..1 to the robot */
    const q31 scatter = phase > 16384 ? (q31)((uint32_t)(phase - 16384) << 17) : 0;      /* 0..1 at random */
    const int frozen = s->frozen;
    const q31 blur = s->blur;
    const q31 *sharp = bulk + SHARP_AT;
    const uint32_t *heard = (const uint32_t *)(bulk + HEARD_AT);
    uint32_t band = 0;
    uint32_t live[BINS / 32u]; /* a copy the stores below can't alias */
    for (uint32_t i = 0; i < BINS / 32u; i++) {
        live[i] = s->live[i];
    }
    /* DC and the top bin pass as they are (a frame's mean is part of it), but for a freeze, which holds none */
    spec[0] = frozen ? (jim_complex){ 0, 0 } : bin[0];
#pragma GCC unroll 1
    for (uint32_t k = 1; k < BINS; k++) {
        int32_t from_bin = (int32_t)k - shift;
        if (spread != 0u) {
            uint32_t h = (k * 0x9E3779B1u) ^ (epoch * 0x85EBCA77u);
            h ^= h >> 15;
            h *= 0x2C1B3C6Du;
            h ^= h >> 12;
            from_bin += (int32_t)(((h >> 16) * (2u * spread + 1u)) >> 16) - (int32_t)spread;
        }
        q31 m = 0;
        int32_t d = 0;
        q31 extra = 0; /* the level the blur brought: at a random angle, as noise */
        if (from_bin >= 1 && from_bin < (int32_t)BINS) {
            m = bin[from_bin].re;
            d = bin[from_bin].im;
            if (fancy && blur != 0 && m > sharp[from_bin]) {
                extra = m - sharp[from_bin];
                m = sharp[from_bin];
            }
        }
        const int as_heard = from_bin == (int32_t)k && (fancy ? (live[k >> 5] >> (k & 31u)) & 1u : !frozen);
        uint32_t a = as_heard ? heard[k] : out_angle[k] + k * HALF_TURN + (uint32_t)d;
        out_angle[k] = a;
        if (phase != 0) {
            uint32_t robot = k * HALF_TURN - 0x40000000u; /* every bin lined up on the frame's middle, odd about it */
            a += (uint32_t)q31_mul_q31((int32_t)(robot - a), towards);
            if (scatter != 0) {
                seed = next_random(seed);
                a += (uint32_t)q31_mul_q31((int32_t)seed, scatter);
            }
        }
        q31 half = q31_mul_q31(m, INV_CORDIC_GAIN); /* |X| / 2 */
        q31 re = q31_mul_q31(half, jim_sine_at(a + 0x40000000u));
        q31 im = q31_mul_q31(half, jim_sine_at(a));
        if (fancy && extra != 0) {
            const q31 more = q31_mul_q31(extra, INV_CORDIC_GAIN);
            seed = next_random(seed);
            re = q31_add_sat(re, q31_mul_q31(more, jim_sine_at(seed + 0x40000000u)));
            im = q31_add_sat(im, q31_mul_q31(more, jim_sine_at(seed)));
            half = q31_add_sat(half, more);
        }
        spec[k] = (jim_complex){ q31_add_sat(re, re), q31_add_sat(im, im) };
        band += k >= band_first[band + 1u] ? 1u : 0u;
        peak[band] = half > peak[band] ? half : peak[band];
    }
    return seed;
}

/* The copy with the hold's and the blur's work, out of line: inlined beside the plain one, it cost the plain one 13
 * cycles a frame (simulator: the compiler did less for both). */
static __attribute__((noinline)) uint32_t bins_out_fancy(fwfft_state *s, const jim_complex *bin, uint32_t seed)
{
    return bins_out(s, bin, seed, 1);
}

/* On the frame's boundary: the last N inputs windowed and transformed, the bins played with, the spectrum to bulk. */
static void analyse(fwfft_state *s)
{
    int32_t *bulk = s->bulk;
    q31 *x = s->scratch;
    const q31 *ring = bulk + IN_AT, *window = bulk + WINDOW_AT;
    const uint32_t from = s->t & MASK; /* the oldest of the last N */
#pragma GCC unroll 1
    for (uint32_t n = 0; n < N; n++) {
        x[n] = q31_mul_q31(ring[(from + n) & MASK], window[n]);
    }
    jim_complex *bin = (jim_complex *)x;
    jim_fft_real(bin, BITS);

    /* Each bin as a level and an angle; the smear or the freeze; into bin[k] as (level, deviation). */
    q31 *level = bulk + LEVEL_AT;
    uint32_t *heard = (uint32_t *)(bulk + HEARD_AT);
    int32_t *dev = bulk + DEV_AT;
    const q31 smear = s->smear;
    const int frozen = s->frozen;
    const uint32_t hold = s->hold;
    q31 *hold_level = bulk + HOLD_LEVEL_AT;
    int32_t *hold_dev = bulk + HOLD_DEV_AT;
    uint16_t *hold_left = (uint16_t *)(bulk + HOLD_LEFT_AT);
    uint32_t seed = s->seed;
    q31 loudest = 0;
    for (uint32_t i = 0; i < BINS / 32u; i++) {
        s->live[i] = frozen ? 0u : ~0u;
    }
#pragma GCC unroll 1
    for (uint32_t k = 1; k < BINS; k++) {
        uint32_t angle;
        q31 m = polar(bin[k].re, bin[k].im, &angle);
        int32_t d = (int32_t)(angle - heard[k] - k * HALF_TURN); /* the turn since last frame, less the centre's */
        heard[k] = angle;
        if (!frozen) {
            dev[k] = d;
            m = smear == Q31_MAX ? m : q31_add_sat(level[k], q31_mul_q31(m - level[k], smear));
            level[k] = m;
        } else {
            m = level[k];
            d = dev[k];
        }
        bin[k] = (jim_complex){ m, d };
        loudest = m > loudest ? m : loudest;
    }

    /* The hold, a pass of its own (none at all when off: the loop above is as cheap as it was). */
    if (hold != 0u && !frozen) {
        loudest = 0;
#pragma GCC unroll 1
        for (uint32_t k = 1; k < BINS; k++) {
            uint32_t left = hold_left[k];
            left = left >= 2u * hold ? 2u * hold - 1u : left; /* turned down: no hold longer than the longest now */
            if (left == 0u) { /* taken as it is now, and held from the next frame on */
                seed = next_random(seed);
                left = ((seed >> 16) * (2u * hold)) >> 16; /* 0..2H-1 frames more */
                hold_level[k] = bin[k].re;
                hold_dev[k] = bin[k].im;
            } else {
                left--;
                bin[k] = (jim_complex){ hold_level[k], hold_dev[k] };
                s->live[k >> 5] &= ~(1u << (k & 31u));
            }
            hold_left[k] = (uint16_t)left;
            loudest = bin[k].re > loudest ? bin[k].re : loudest;
        }
    }

    /* The band gates' 16th: the transport's while it plays, else counted here at its tempo (120 BPM without one). */
    const jim_clock *clock = s->clock;
    const uint32_t step_frames = clock != NULL && clock->frames_per_tick_q16 != 0u
                                     ? clock->frames_per_tick_q16 * TICKS_A_STEP
                                     : FREE_STEP_Q16;
    s->step_q16 += HOP << 16;
    while (s->step_q16 >= step_frames) {
        s->step_q16 -= step_frames;
        s->step++;
    }
    const uint32_t step = clock != NULL && clock->running ? clock->tick / TICKS_A_STEP : s->step;
    uint32_t muted = 0; /* bit b: band b silent this 16th */
    if (s->bands != 0u) {
        for (uint32_t b = 0; b < BAND_COUNT; b++) {
            uint32_t h = (b * 0x9E3779B1u) ^ ((step & 15u) * 0x85EBCA77u) ^ 0x27D4EB2Fu;
            h ^= h >> 15;
            h *= 0x2C1B3C6Du;
            h ^= h >> 12;
            muted |= ((h >> 16) < s->bands ? 1u : 0u) << b;
        }
    }

    /* The bands muted, then the gate and the crush, in place on the levels. */
    for (uint32_t b = 0; muted != 0u && b < BAND_COUNT; b++) {
        if ((muted >> b) & 1u) {
            for (uint32_t k = band_edge[b]; k < band_edge[b + 1u]; k++) {
                bin[k].re = 0;
            }
        }
    }
    const q31 threshold = q31_mul_q31(loudest, s->gate);
    const q31 twice = threshold << 1;
    const uint32_t run = s->crush;
    uint32_t left = 0;
    q31 held = 0;
#pragma GCC unroll 1
    for (uint32_t k = 1; k < BINS; k++) {
        q31 m = bin[k].re;
        if (threshold != 0 && m < twice) {
            m = m > threshold ? (m - threshold) << 1 : 0;
        }
        if (left == 0u) {
            held = m;
            left = run;
        }
        left--;
        bin[k].re = held;
    }

    /* The blur: a one-pole up the bins, then one down them (the levels are >= 0: no overflow). */
    const q31 blur = s->blur;
    q31 *sharp = bulk + SHARP_AT;
    if (blur != 0) {
#pragma GCC unroll 1
        for (uint32_t k = 1; k < BINS; k++) {
            sharp[k] = bin[k].re;
        }
        q31 y = bin[1].re;
#pragma GCC unroll 1
        for (uint32_t k = 1; k < BINS; k++) {
            y += q31_mul_q31(bin[k].re - y, blur);
            bin[k].re = y;
        }
#pragma GCC unroll 1
        for (uint32_t k = BINS - 1u; k >= 1u; k--) {
            y += q31_mul_q31(bin[k].re - y, blur);
            bin[k].re = y;
        }
    }

    /* Each bin out: as it always was, or with the hold's and the blur's work (a copy of the loop each). */
    seed = s->hold != 0u || blur != 0 ? bins_out_fancy(s, bin, seed) : bins_out(s, bin, seed, 0);
    s->seed = seed;
    s->hops++;
    if (s->hops % PUSH_HOPS == 0u) {
        push_line(s);
    }
}

/*
 * Half a hop later: the spectrum back to samples, windowed, added into the output ring. The inverse of jim_fft_real:
 * with X its bins (scaled by 1/N) and M = N/2, E = X[k] + conj X[M-k] and O = W^-k (X[k] - conj X[M-k]) are twice the
 * even and odd samples' transforms over N, Z = E + i O, and the unscaled inverse of Z (M points) is the samples packed
 * in pairs (z[n] = x[2n] + i x[2n+1]). W = e^(-2 pi i / N).
 */
static void synthesise(fwfft_state *s)
{
    int32_t *bulk = s->bulk;
    jim_complex *z = (jim_complex *)s->scratch;
    const jim_complex *spec = (const jim_complex *)(bulk + SPEC_AT);
    const jim_complex *twiddle = (const jim_complex *)(bulk + TWIDDLE_AT);
#pragma GCC unroll 1
    for (uint32_t k = 0; k < BINS; k++) {
        z[k] = spec[k];
    }
    const jim_complex x0 = z[0]; /* DC and the top bin, both real */
    z[0] = (jim_complex){ q31_add_sat(x0.re, x0.im), q31_sub_sat(x0.re, x0.im) };
#pragma GCC unroll 1
    for (uint32_t k = 1; k <= BINS / 2u; k++) {
        const jim_complex p = z[k], q = z[BINS - k];
        const jim_complex e = { q31_add_sat(p.re, q.re), q31_sub_sat(p.im, q.im) };
        const jim_complex d = { q31_sub_sat(p.re, q.re), q31_add_sat(p.im, q.im) };
        const jim_complex w = twiddle[k - 1u]; /* W^k; its conjugate is W^-k */
        const jim_complex o = { q31_add_sat(q31_mul_q31(d.re, w.re), q31_mul_q31(d.im, w.im)),
                                q31_sub_sat(q31_mul_q31(d.im, w.re), q31_mul_q31(d.re, w.im)) };
        z[k] = (jim_complex){ q31_sub_sat(e.re, o.im), q31_add_sat(e.im, o.re) };
        if (k != BINS - k) {
            z[BINS - k] = (jim_complex){ q31_add_sat(e.re, o.im), q31_sub_sat(o.re, e.im) };
        }
    }
    jim_ifft(z, BITS - 1u);

    const q31 *y = (const q31 *)z;
    q31 *ring = bulk + OUT_AT;
    const q31 *window = bulk + WINDOW_AT;
    const uint32_t from = (s->t - HOP / 2u) & MASK; /* the frame's first sample's place: T - N, mod N */
#pragma GCC unroll 1
    for (uint32_t n = 0; n < N; n++) {
        uint32_t at = (from + n) & MASK;
        ring[at] = q31_add_sat(ring[at], q31_mul_q31(y[n], window[n]));
    }
}

/* ---- the sound ---- */

JIM_INLINE q31 glide(q31 value, q31 target)
{
    return value + ((target - value) >> SMOOTH_SHIFT);
}

/* n frames (at most SUB), not crossing a multiple of SUB in t. */
static void run(fwfft_state *s, const q31 *in_l, const q31 *in_r, q31 *out_l, q31 *out_r, uint32_t n)
{
    const uint32_t phase = s->t & (HOP - 1u);
    if (phase == 0u) {
        analyse(s);
    } else if (phase == HOP / 2u) {
        synthesise(s);
    }
    int32_t *bulk = s->bulk;
    q31 *dry_l = bulk + DRY_L_AT + s->dry_at, *dry_r = bulk + DRY_R_AT + s->dry_at;
    q31 *wet = bulk + OUT_AT + ((s->t - LATENCY) & MASK);
    q31 *mono = bulk + IN_AT + (s->t & MASK);
    q31 *a = s->scratch, *b = a + SUB, *w = b + SUB, *m = w + SUB;
#pragma GCC unroll 1
    for (uint32_t i = 0; i < n; i++) { /* the bursts in */
        a[i] = dry_l[i];
        b[i] = dry_r[i];
        w[i] = wet[i];
    }
    q31 mix = s->mix.value;
    const q31 mix_target = s->mix.target;
#pragma GCC unroll 1
    for (uint32_t i = 0; i < n; i++) {
        q31 xl = in_l[i], xr = in_r[i]; /* read before out[i] is written: in place is allowed (ADR 0007) */
        m[i] = (xl >> 1) + (xr >> 1);
        mix = glide(mix, mix_target);
        out_l[i] = q31_crossfade(a[i], w[i], mix);
        out_r[i] = q31_crossfade(b[i], w[i], mix);
        a[i] = xl;
        b[i] = xr;
    }
    s->mix.value = mix;
#pragma GCC unroll 1
    for (uint32_t i = 0; i < n; i++) { /* and out */
        dry_l[i] = a[i];
        dry_r[i] = b[i];
        wet[i] = 0;
        mono[i] = m[i];
    }
    s->t += n;
    s->dry_at += n;
    s->dry_at = s->dry_at >= LATENCY ? s->dry_at - LATENCY : s->dry_at;
}

static void process(void *state, const q31 *in_l, const q31 *in_r, q31 *out_l, q31 *out_r, uint32_t frames)
{
    fwfft_state *s = state;
    if (s->bulk == NULL) { /* no bulk: the input as it comes */
        for (uint32_t i = 0; i < frames; i++) {
            out_l[i] = in_l != NULL ? in_l[i] : 0;
            out_r[i] = in_r != NULL ? in_r[i] : 0;
        }
        return;
    }
    for (uint32_t done = 0; done < frames;) {
        uint32_t n = SUB - (s->t & (SUB - 1u));
        n = frames - done < n ? frames - done : n;
        run(s, in_l != NULL ? in_l + done : silence, in_r != NULL ? in_r + done : silence, out_l + done, out_r + done,
            n);
        done += n;
    }
}

/* ---- the page ---- */

#define WHITE JIM_RGB(0xee, 0xee, 0xee)

/* A two-sided control's words: "off" in the middle, else the side's name and its share, "bands 40%". */
static JIM_COLD void two_sided(char *text, uint32_t max, q15 v, const char *left, const char *right)
{
    const int32_t g = sided(v);
    char n[12];
    if (g == 0) {
        jim_str_copy(text, (int)max, "off");
        return;
    }
    jim_str_copy(text, (int)max, g < 0 ? left : right);
    jim_decimal(n, (g < 0 ? -g : g) * 100 / Q15_MAX);
    jim_str_append(text, (int)max, n);
    jim_str_append(text, (int)max, "%");
}

static JIM_COLD int show(const void *state, uint32_t param, char *text, uint32_t max)
{
    const fwfft_state *s = state;
    char n[12];
    switch (param) {
    case JIM_FWFFT_PARAM_SMEAR:
        if (s->frozen) {
            jim_str_copy(text, (int)max, "frozen");
            return s->smear_v * 1000 / Q15_MAX;
        }
        if (s->smear_v == 0) {
            jim_str_copy(text, (int)max, "live");
            return 0;
        }
        return -2;
    case JIM_FWFFT_PARAM_SHIFT: {
        int32_t hz = (int32_t)s->shift * 44100 / (int32_t)N;
        text[0] = hz > 0 ? '+' : hz < 0 ? '-' : 0;
        text[1] = 0;
        jim_decimal(n, hz < 0 ? -hz : hz);
        jim_str_append(text, (int)max, n);
        jim_str_append(text, (int)max, "hz");
        return (s->shift + SHIFT_MOST) * 1000 / (2 * SHIFT_MOST);
    }
    case JIM_FWFFT_PARAM_PHASE:
        if (s->phase_v == 0 || s->phase_v == 16384 || s->phase_v == Q15_MAX) {
            jim_str_copy(text, (int)max, s->phase_v == 0 ? "heard" : s->phase_v == 16384 ? "robot" : "whisper");
            return s->phase_v * 1000 / Q15_MAX;
        }
        return -2;
    case JIM_FWFFT_PARAM_SCRAMBLE:
        if (s->scramble == 0u) {
            jim_str_copy(text, (int)max, "off");
            return 0;
        }
        jim_decimal(text, s->scramble);
        jim_str_append(text, (int)max, " bins");
        return s->scramble_v * 1000 / Q15_MAX;
    case JIM_FWFFT_PARAM_BLUR_CRUSH:
        if (s->crush > 1u) {
            jim_decimal(text, s->crush);
            jim_str_append(text, (int)max, " bins");
        } else {
            two_sided(text, max, s->blur_crush_v, "blur ", "crush ");
        }
        return s->blur_crush_v * 1000 / Q15_MAX;
    case JIM_FWFFT_PARAM_GATE:
        two_sided(text, max, s->gate_v, "bands ", "peaks ");
        return s->gate_v * 1000 / Q15_MAX;
    case JIM_FWFFT_PARAM_HOLD: {
        const uint32_t ms = (uint32_t)s->hold * HOP * 1000u / 44100u; /* on average */
        if (ms == 0u) {
            jim_str_copy(text, (int)max, "off");
        } else if (ms < 1000u) {
            jim_decimal(text, (int32_t)ms);
            jim_str_append(text, (int)max, "ms");
        } else {
            jim_decimal(text, (int32_t)(ms / 1000u));
            jim_str_append(text, (int)max, ".");
            jim_decimal(n, (int32_t)(ms / 100u % 10u));
            jim_str_append(text, (int)max, n);
            jim_str_append(text, (int)max, "s");
        }
        return s->hold_v * 1000 / Q15_MAX;
    }
    default: return -2;
    }
}

/*
 * Stacked spectrum lines: each a flat line with the spectrum in its middle half, the newest at the front (the bottom),
 * the older ones further back (up), each hiding what is behind it with a solid black fill under a white stroke. The
 * lines move back smoothly between pushes; the newest fades in at the front and the oldest out at the back.
 */
static JIM_COLD void visual(const void *state, const struct jim_canvas *canvas, int x0, int y0, int x1, int y1)
{
    const fwfft_state *s = state;
    const jim_canvas *c = canvas;
    const int S = JIM_SUB;
    const int w = x1 - x0, h = y1 - y0;
    /* the spectrum's part 120 px across the middle, the flat ends 80 px either side, on whole pixels: no piece over
     * 128 px (the filler splits those) and no joint inside a pixel along a flat run (either shows as a faint seam) */
    const int middle = (x0 + x1) / 2;
    const int from = (middle - 60) * S, to = (middle + 60) * S;
    const int left = from - 80 * S, right = to + 80 * S;
    const int amplitude = (h - 2) * 9 / 16 * S;
    const int front = (y1 - 2) * S + S / 2;
    const int visible = (int)VISIBLE;
    const int spacing = (h * S - amplitude - 3 * S) / (visible - 1);
    uint32_t since = s->bulk != NULL ? s->t - s->pushed_at : 0u;
    since = since > PUSH_FRAMES ? PUSH_FRAMES : since;
    const int frac = (int)(since * 256u / PUSH_FRAMES); /* 0..256: how far the lines have moved back since the push */
    const uint8_t *history = s->bulk != NULL ? (const uint8_t *)(s->bulk + HISTORY_AT) : NULL;
    static int16_t words[3 * (SHOWN + 8u)];
    /* E201: no division a point (a thousand a frame, a quarter of the page's list): the points' x, the same for every
     * line, stepped exactly (from + (to - from) (k + 1) / (SHOWN + 1), quotient and remainder); a height, v x
     * amplitude / 255, as v x (amplitude / 255) plus v x (amplitude % 255) / 255, the last under 65535 where
     * (n + (n >> 8) + 1) >> 8 is n / 255 exactly. */
    static int xs[SHOWN];
    {
        const int span = to - from, q = span / (int)(SHOWN + 1u), r = span % (int)(SHOWN + 1u);
        int x = from, rem = 0;
        for (uint32_t k = 0; k < SHOWN; k++) {
            x += q;
            rem += r;
            if (rem >= (int)(SHOWN + 1u)) {
                rem -= (int)(SHOWN + 1u);
                x++;
            }
            xs[k] = x;
        }
    }
    const int amp_q = amplitude / 255, amp_r = amplitude % 255;

    for (int i = visible; i >= 0; i--) { /* back to front */
        const int base = front - (i * 256 + frac) * spacing / 256;
        int alpha = 256;
        if (i == 0) {
            alpha = frac; /* the newest fades in */
        } else if (i == visible) {
            alpha = 256 - frac; /* the oldest out */
        }
        if (alpha <= 8) {
            continue;
        }
        const uint8_t *line = history != NULL ? history + ((s->newest + LINES - (uint32_t)i) % LINES) * POINTS : NULL;
        /* the bands, with three more at each end easing from the flat line into the first and last band */
        int y[SHOWN];
        int lifted = 0;
        for (uint32_t k = 0; k < SHOWN; k++) {
            const uint32_t band = k < EASE ? 0u : k >= EASE + POINTS ? POINTS - 1u : k - EASE;
            int v = line != NULL ? line[band] : 0;
            v = k < EASE ? (v * (int)(k + 1u)) >> 2 /* / (EASE + 1), v >= 0 */
                         : k >= EASE + POINTS ? (v * (int)(SHOWN - k)) >> 2 : v;
            lifted |= v;
            const int n = v * amp_r; /* under 255 x 255 */
            y[k] = base - (v * amp_q + ((n + (n >> 8) + 1) >> 8));
        }
        jim_path p;
        if (lifted && i != 0) { /* hide what is behind: under the spectrum, down past the line's rest */
            jim_path_begin(&p, words, (int)(sizeof words / sizeof words[0]));
            jim_move(&p, from, base + S);
            for (uint32_t k = 0; k < SHOWN; k++) {
                jim_line_to(&p, xs[k], y[k]);
            }
            jim_line_to(&p, to, base + S);
            jim_close(&p);
            jim_fill_path_solid(c, &p, JIM_BLACK);
        }
        jim_path_begin(&p, words, (int)(sizeof words / sizeof words[0]));
        jim_move(&p, left, base);
        jim_line_to(&p, from, base);
        for (uint32_t k = 0; k < SHOWN; k++) { /* a corner only where the line bends: no seams along a flat run */
            const int before = k > 0u ? y[k - 1u] : base, after = k + 1u < SHOWN ? y[k + 1u] : base;
            if (y[k] != before || y[k] != after) {
                jim_line_to(&p, xs[k], y[k]);
            }
        }
        jim_line_to(&p, to, base);
        jim_line_to(&p, right, base);
        jim_style style = JIM_STYLE(WHITE);
        style.width = 20;
        style.join = JIM_JOIN_BEVEL;
        style.alpha = alpha;
        jim_stroke(c, &p, &style);
    }
    jim_ui_note("fwfft.state", s->frozen ? "frozen" : "live", x0, y0, w, h);
}

static JIM_COLD int animating(const void *state)
{
    const fwfft_state *s = state;
    return s->quiet < LINES; /* moving while any line in the history has something on it */
}

const jim_module jim_engine_fwfft = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_EFFECT,
    .id = "org.jimos.fwfft",
    .name = "FWFFT",
    .flags = JIM_FLAG_TAIL, /* a frozen, held or smeared spectrum sounds on after the input stops */
    .state_size = sizeof(fwfft_state),
    .state_align = _Alignof(fwfft_state),
    .bulk_size = BULK_WORDS * sizeof(int32_t), /* 12.6 KB */
    /* the effects list: smear on blue, shift on green, the mix on white */
    .listed = { JIM_FWFFT_PARAM_SMEAR + 1u, JIM_FWFFT_PARAM_SHIFT + 1u, JIM_FWFFT_PARAM_MIX + 1u },
    .params = {
        [JIM_FWFFT_PARAM_SMEAR] = { "smear", 14000 },
        [JIM_FWFFT_PARAM_SHIFT] = { "shift", 16384 },  /* none */
        [JIM_FWFFT_PARAM_GATE] = { "gate", 16384 },   /* off */
        [JIM_FWFFT_PARAM_MIX] = { "mix", 22000 },
        [JIM_FWFFT_PARAM_PHASE] = { "phase", 0 },
        [JIM_FWFFT_PARAM_SCRAMBLE] = { "scramble", 0 },
        [JIM_FWFFT_PARAM_BLUR_CRUSH] = { "blur/crush", 16384 }, /* off */
        [JIM_FWFFT_PARAM_HOLD] = { "hold", 0 },
    },
    .taps = { [JIM_FWFFT_TAP_FREEZE] = "freeze" },
    .help = { "the sound as its spectrum, 172 hz a bin", "phase: as heard, a robot, a whisper",
              "gate: bands on 16ths left, peaks right", "freeze holds the spectrum; play over it" },
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .animating = animating,
    .visual = visual,
    .show = show,
};
