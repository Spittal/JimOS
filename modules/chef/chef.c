/*
 * Chef: a four-band saturator. Four pans on the stove, one an encoder: the more heat under a pan, and the more of the
 * sound in its band, the more it sizzles.
 *
 * Per channel, per sample, at half scale (h = x / 2, headroom for the bands' sums):
 *
 *   split   three complementary lowpass splits, Simper's trapezoidal SVF (jim/dsp/svf.h) at Q 0.707:
 *           low = LP200(h), r1 = h - low; mid = LP1k(r1), r2 = r1 - mid; hi-mid = LP4k(r2), high = r2 - hi-mid.
 *           The four bands sum back to h exactly (each split subtracts what it takes), so with every band clean the
 *           wet is the dry, bit for bit but for the DC blocker below: no phase smear, no crossover dip
 *   cook    each band b:  c = band x G_b                         G: -12 dB (0) to +30 dB (max), x 2/3 for the knee
 *                         y = clip(c + bias_b) - clip(bias_b)    clip: the cubic soft clip, 1.5 g - 0.5 g^3
 *                         out = y x comp_b
 *           The bias makes the clipper lopsided, as a triode's grid is: the positive half flattens first, the negative
 *           runs on, so the band gains even harmonics (2nd, 4th), the warm kind, as well as odd. Warmth sets the bias
 *           (0 to 0.35 of the knee, less in the higher bands). comp_b matches the level at a playing level: a band
 *           whose peaks reach 0.1 (-20 dBFS) comes out about as loud as it went in, whatever the drive (comp =
 *           sqrt(1 + (0.1 G)^2) / G: 1 / G while that band stays under the knee, 0.1 once it clips). So turning the heat
 *           up adds grit and density, not loudness: gears' chords come out within 3 dB at every setting; a quiet band
 *           is lifted (up to +10 dB at the top), a loud one squashed
 *           A band at drive 0 is left clean (bypassed: its pan's burner off); the step from there into the clipper at
 *           -12 dB is below -45 dB of distortion, so it doesn't click
 *           The high band's clipper output goes through a one-pole lowpass that closes with its drive (open to about
 *           11 kHz): the fizz of a hard-driven top, rounded, as a transformer would
 *   sum     the four, a DC blocker (6.9 Hz; the lopsided clippers make DC), the tone (a one-pole lowpass), back to full
 *           scale, then x + mix (wet - x), times the level
 *
 * Not oversampled: driven hard, the top bands alias a little, as the drive does.
 *
 * Controls glide at a control rate: every 16 frames, counted from the start (so a block boundary changes nothing:
 * the output is the same for any block size), each setting moves 1/8 of the way to its target (a time constant of
 * 128 frames, about 3 ms, as the drive's per-sample glides).
 *
 * The work goes in passes over each 16-frame tick, a channel at a time, each a short loop whose values stay in
 * registers (the reverb's way): the three splits, the four cooks into the wet sum, then the output.
 *
 * The picture (docs/drawing.md): each band's level, smoothed over about 0.2 s, times its drive is the heat into its
 * clipper; along decibels it sets how much its pan sizzles (bubbles, steam, sparks on the griddle) and how fast.
 * Silence: still pans.
 */
#include "jim/engines/chef.h"

#include <stddef.h>

#include "jim/dsp/svf.h"
#include "jim/gfx.h"
#include "jim/path.h"
#include "jim/ui.h"

#define TICK 16u
#define GLIDE_SHIFT 3
#define DC_SHIFT 10      /* the DC blocker's pole, 1 - 2^-10: 6.9 Hz */
#define GAIN_SHIFT 7     /* G is a Q31 factor times 2^7 */
#define COMP_SHIFT 3     /* comp is a Q31 factor times 2^2, on y at half scale: times 2^3 */
#define TONE_DARK 8132   /* the tone's coefficient at 0, Q15: a = 0.248, a corner near 2 kHz */
#define FIZZ_CLOSE 6900  /* the high band's lowpass closes by this much at full drive (Q15 of a = 0.79): to about 11 kHz */
#define STEPS 64u        /* the drive table's steps */
#define UNITY (1 << 30)  /* the level's unity (it runs to x2) */

/* The splits' SVF coefficients (Q31): g = tan(pi fc / fs), k = sqrt 2; a1 = 1 / (1 + g (g + k)), a2 = g a1, g / 2. */
static const q31 split_a1[3] = { 2104646693, 1941652072, 1431598587 };    /* 200 Hz, 1 kHz, 4 kHz */
static const q31 split_a2[3] = { 29988163, 138553731, 419348401 };
static const q31 split_g_half[3] = { 15299264, 76620800, 314523863 };

/* The drive's gain and its level match, at each 64th of the control: for v = i / 64, gain = 10^((-12 + 42 v) / 20);
 * G = gain x (4/3) / 2^7 (Q31: the 2/3 of the clipper's knee, and the half-scale band's 2); comp = 0.5 sqrt(1 +
 * (0.1 gain)^2) / gain / 4 (Q31: the 0.5 back to half scale, the 4 the room comp needs: COMP_SHIFT). */
static const q31 drive_table[STEPS + 1u][2] = {
    { 5618995, 1068997885 }, { 6059979, 991257942 }, { 6535572, 919179129 }, { 7048491, 852349797 },
    { 7601663, 790388280 }, { 8198250, 732940710 }, { 8841656, 679679000 }, { 9535558, 630298967 },
    { 10283919, 584518596 }, { 11091011, 542076430 }, { 11961445, 502730076 }, { 12900191, 466254819 },
    { 13912611, 432442341 }, { 15004486, 401099530 }, { 16182053, 372047376 }, { 17452037, 345119947 },
    { 18821691, 320163447 }, { 20298836, 297035328 }, { 21891909, 275603482 }, { 23610008, 255745481 },
    { 25462945, 237347879 }, { 27461303, 220305562 }, { 29616493, 204521145 }, { 31940825, 189904412 },
    { 34447573, 176371799 }, { 37151053, 163845913 }, { 40066705, 152255084 }, { 43211181, 141532949 },
    { 46602437, 131618067 }, { 50259844, 122453558 }, { 54204287, 113986767 }, { 58458293, 106168952 },
    { 63046159, 98954988 }, { 67994085, 92303090 }, { 73330329, 86174556 }, { 79085367, 80533522 },
    { 85292066, 75346725 }, { 91985873, 70583284 }, { 99205016, 66214493 }, { 106990726, 62213615 },
    { 115387465, 58555699 }, { 124443189, 55217395 }, { 134209616, 52176793 }, { 144742521, 49413263 },
    { 156102059, 46907320 }, { 168353106, 44640498 }, { 181565627, 42595251 }, { 195815079, 40754864 },
    { 211182843, 39103394 }, { 227756685, 37625628 }, { 245631258, 36307056 }, { 264908646, 35133866 },
    { 285698942, 34092949 }, { 308120882, 33171912 }, { 332302518, 32359094 }, { 358381954, 31643581 },
    { 386508129, 31015222 }, { 416841675, 30464626 }, { 449555828, 29983167 }, { 484837421, 29562961 },
    { 522887949, 29196852 }, { 563924720, 28878378 }, { 608182098, 28601733 }, { 655912840, 28361729 },
    { 707389538, 28153748 },
};

/* Each band's bias at full warmth (Q15): lopsided most in the low, least in the high. */
static const q15 bias_most[JIM_CHEF_BANDS] = { 11469, 9830, 7209, 4915 }; /* 0.35, 0.30, 0.22, 0.15 */

typedef struct glider {
    q31 value, target;
} glider;

typedef struct channel_state {
    jim_svf split[3];
    q31 dc_in, dc_out, tone, fizz; /* the DC blocker's last input and output, the tone's lowpass, the high band's */
} channel_state;

typedef struct chef_state {
    glider heat_set[JIM_CHEF_BANDS]; /* each band's drive control (Q15 in Q31), gliding: the gain and its match follow */
    glider bias[JIM_CHEF_BANDS];
    glider tone, mix, level;
    /* this tick's, from the glides */
    q31 gain[JIM_CHEF_BANDS], comp[JIM_CHEF_BANDS], clip_bias[JIM_CHEF_BANDS];
    q31 fizz;                      /* the high band's lowpass coefficient */
    q15 drive[JIM_CHEF_BANDS];     /* as set */
    uint32_t tick_pos;             /* frames into the tick */
    channel_state channel[2];
    q31 rest[TICK], band[TICK], wet[TICK]; /* a tick's passes */
    /* the picture's (main loop reads; process writes) */
    uint32_t level_sum[JIM_CHEF_BANDS]; /* |band| >> 12, this call */
    int32_t heard_x[JIM_CHEF_BANDS];    /* the mean, smoothed over about 0.2 s, 8 bits more */
    int32_t heat[JIM_CHEF_BANDS];       /* 0..256: how much each pan sizzles */
    uint32_t sizzle[JIM_CHEF_BANDS];    /* each pan's sizzle, in cycles, Q16: moves only while it sizzles */
} chef_state;

/* ---- the controls ---- */

static q15 squared(q15 v)
{
    return q31_to_q15(q15_mul_q31(v, v));
}

static void set_param(chef_state *s, uint8_t index, q15 v)
{
    v = v < 0 ? 0 : v;
    if (index < JIM_CHEF_BANDS) {
        s->drive[index] = v;
        s->heat_set[index].target = q15_to_q31(v);
        return;
    }
    switch (index) {
    case JIM_CHEF_PARAM_WARMTH:
        for (unsigned b = 0; b < JIM_CHEF_BANDS; b++) {
            s->bias[b].target = q15_mul_q31(v, bias_most[b]);
        }
        break;
    case JIM_CHEF_PARAM_TONE: /* the top: open, exactly */
        s->tone.target = v == Q15_MAX ? Q31_MAX
                                      : q15_to_q31((q15)(TONE_DARK + q31_to_q15(q15_mul_q31(squared(v), Q15_MAX - TONE_DARK))));
        break;
    case JIM_CHEF_PARAM_MIX: s->mix.target = v == Q15_MAX ? Q31_MAX : q15_to_q31(v); break;
    case JIM_CHEF_PARAM_LEVEL: s->level.target = v == Q15_MAX ? Q31_MAX : q15_to_q31(v); break;
    default: break;
    }
}

/* ---- the sound ---- */

/* A glide step: 1/8 of the way, landing exactly on the target. */
JIM_INLINE void glide(glider *g)
{
    q31 step = (g->target - g->value) >> GLIDE_SHIFT;
    g->value = (step == 0 || step == -1) ? g->target : g->value + step;
}

/* x times 2^k, saturated. */
JIM_INLINE q31 shift_sat(q31 x, int k)
{
    const q31 high = Q31_MAX >> k, low = -high - 1;
    x = x > high ? high : x < low ? low : x;
    return (q31)((uint32_t)x << k);
}

/* The drive table at a control value v (Q15 in Q31), interpolated. */
static q31 drive_at(q31 v, unsigned column)
{
    uint32_t i = (uint32_t)v >> 25, f = ((uint32_t)v >> 16) & 511u;
    q31 a = drive_table[i][column], b = drive_table[i < STEPS ? i + 1u : i][column];
    return a + (q31)(((int32_t)(b - a) >> 9) * (int32_t)f);
}

/*
 * The start of a tick: every glide one step, and what the tick's passes need. The drive glides as its control (along
 * decibels), the gain and its match looked up from it, so they move together (two separate glides, one up and one
 * down, would swell in between). The match is divided by 1 - bias^2, as times 1 + b^2 + b^4 (within 0.2 % for b up
 * to 0.35): the clipper's slope at the bias is 1.5 (1 - b^2), where the table assumes 1.5.
 */
static void control(chef_state *s)
{
    for (unsigned b = 0; b < JIM_CHEF_BANDS; b++) {
        glide(&s->heat_set[b]);
        glide(&s->bias[b]);
        const q31 v = s->heat_set[b].value, bias = s->bias[b].value;
        const q31 b2 = q31_mul_q31(bias, bias), comp = drive_at(v, 1);
        s->gain[b] = drive_at(v, 0);
        s->comp[b] = q31_add_sat(comp, q31_mul_q31(comp, b2 + q31_mul_q31(b2, b2)));
        s->clip_bias[b] = q31_soft_clip(bias);
    }
    /* the high band's lowpass closes with its drive */
    s->fizz = Q31_MAX - q31_mul_q31(s->heat_set[3].value, (q31)FIZZ_CLOSE << 16);
    glide(&s->tone);
    glide(&s->mix);
    glide(&s->level);
}

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    (void)config;
    chef_state *s = state;
    for (uint8_t i = 0; i < JIM_PARAM_COUNT; i++) {
        set_param(s, i, jim_engine_chef.params[i].initial);
    }
    /* Start at the initial values, not gliding up from zero. */
    for (unsigned b = 0; b < JIM_CHEF_BANDS; b++) {
        s->heat_set[b].value = s->heat_set[b].target;
        s->bias[b].value = s->bias[b].target;
    }
    s->tone.value = s->tone.target;
    s->mix.value = s->mix.target;
    s->level.value = s->level.target;
    control(s);
}

static void handle_event(void *state, const jim_event *event)
{
    if (event->type == JIM_EVENT_PARAM) {
        set_param(state, event->param, event->value);
    }
}

/* One split: band = LP(rest), rest -= band. */
static void split(jim_svf *filter, unsigned k, q31 *rest, q31 *band, uint32_t n)
{
    jim_svf f = *filter;
    const q31 a1 = split_a1[k], a2 = split_a2[k], g_half = split_g_half[k];
#pragma GCC unroll 1
    for (uint32_t i = 0; i < n; i++) {
        q31 low = jim_svf_step_g(&f, a1, a2, g_half, rest[i]).low;
        band[i] = low;
        rest[i] = q31_sub_sat(rest[i], low);
    }
    *filter = f;
}

/* |x| >> 12, for the picture's level. */
JIM_INLINE uint32_t level_of(q31 x)
{
    return (uint32_t)((x < 0 ? -(x >> 1) : x >> 1) >> 11);
}

/* One band into the wet sum (first: the sum starts here), clean. */
static uint32_t clean(const q31 *band, q31 *wet, uint32_t n, int first)
{
    uint32_t sum = 0;
#pragma GCC unroll 1
    for (uint32_t i = 0; i < n; i++) {
        sum += level_of(band[i]);
        wet[i] = first ? band[i] : q31_add_sat(wet[i], band[i]);
    }
    return sum;
}

/* One band cooked into the wet sum: gain, the lopsided clip, the level match. */
JIM_INLINE uint32_t cook(const q31 *band, q31 *wet, uint32_t n, q31 gain, q31 bias, q31 clip_bias, q31 comp, int first)
{
    uint32_t sum = 0;
#pragma GCC unroll 1
    for (uint32_t i = 0; i < n; i++) {
        q31 x = band[i];
        sum += level_of(x);
        q31 c = shift_sat(q31_mul_q31(x, gain), GAIN_SHIFT);
        q31 y = (q31_soft_clip(q31_add_sat(c, bias)) >> 1) - (clip_bias >> 1);
        q31 out = shift_sat(q31_mul_q31(y, comp), COMP_SHIFT);
        wet[i] = first ? out : q31_add_sat(wet[i], out);
    }
    return sum;
}

/* The high band cooked, then its lowpass. */
static uint32_t cook_high(const q31 *band, q31 *wet, uint32_t n, q31 gain, q31 bias, q31 clip_bias, q31 comp,
                          q31 fizz, q31 *lowpass)
{
    uint32_t sum = 0;
    q31 lp = *lowpass;
#pragma GCC unroll 1
    for (uint32_t i = 0; i < n; i++) {
        q31 x = band[i];
        sum += level_of(x);
        q31 c = shift_sat(q31_mul_q31(x, gain), GAIN_SHIFT);
        q31 y = (q31_soft_clip(q31_add_sat(c, bias)) >> 1) - (clip_bias >> 1);
        q31 out = shift_sat(q31_mul_q31(y, comp), COMP_SHIFT);
        lp = q31_add_sat(lp, q31_mul_q31(q31_sub_sat(out, lp), fizz));
        wet[i] = q31_add_sat(wet[i], lp);
    }
    *lowpass = lp;
    return sum;
}

/* The wet sum out: the DC blocker, the tone, full scale, the mix and the level. `plain` (a constant at each call): the
 * tone open, all wet, the level at unity, so the three are left out (each would change nothing but its last bits). */
JIM_INLINE void finish_loop(chef_state *s, channel_state *ch, const q31 *in, q31 *out, uint32_t n, int plain)
{
    q31 dc_in = ch->dc_in, dc_out = ch->dc_out, lp = ch->tone;
    const q31 tone = s->tone.value, mix = s->mix.value, level = s->level.value;
    const q31 *wet = s->wet;
#pragma GCC unroll 1
    for (uint32_t i = 0; i < n; i++) {
        q31 x = in != NULL ? in[i] : 0; /* read before out[i] is written: in place is allowed (ADR 0007) */
        q31 w = wet[i];
        q31 y = q31_add_sat(q31_sub_sat(w, dc_in), dc_out - (dc_out >> DC_SHIFT));
        dc_in = w;
        dc_out = y;
        if (plain) {
            out[i] = q31_add_sat(y, y);
        } else {
            lp = q31_add_sat(lp, q31_mul_q31(q31_sub_sat(y, lp), tone));
            q31 m = q31_crossfade(x, q31_add_sat(lp, lp), mix);
            out[i] = shift_sat(q31_mul_q31(m, level), 1);
        }
    }
    ch->dc_in = dc_in;
    ch->dc_out = dc_out;
    ch->tone = plain ? dc_out : lp; /* plain, the open tone follows exactly */
}

static void finish(chef_state *s, channel_state *ch, const q31 *in, q31 *out, uint32_t n)
{
    if (s->tone.value == Q31_MAX && s->mix.value == Q31_MAX && s->level.value == UNITY) {
        finish_loop(s, ch, in, out, n, 1);
    } else {
        finish_loop(s, ch, in, out, n, 0);
    }
}

/* One channel through n frames of the tick. */
static void channel(chef_state *s, channel_state *ch, const q31 *in, q31 *out, uint32_t n)
{
    q31 *rest = s->rest, *band = s->band, *wet = s->wet;
#pragma GCC unroll 1
    for (uint32_t i = 0; i < n; i++) {
        rest[i] = in != NULL ? in[i] >> 1 : 0;
    }
    for (unsigned b = 0; b < JIM_CHEF_BANDS; b++) {
        if (b < 3u) {
            split(&ch->split[b], b, rest, band, n);
        }
        const q31 *from = b < 3u ? band : rest; /* the high band is what the splits leave */
        const int bypass = s->heat_set[b].value == 0; /* off and settled */
        uint32_t sum;
        if (bypass) {
            sum = clean(from, wet, n, b == 0u);
        } else if (b == 0u) {
            sum = cook(from, wet, n, s->gain[b], s->bias[b].value, s->clip_bias[b], s->comp[b], 1);
        } else if (b < 3u) {
            sum = cook(from, wet, n, s->gain[b], s->bias[b].value, s->clip_bias[b], s->comp[b], 0);
        } else {
            sum = cook_high(from, wet, n, s->gain[b], s->bias[b].value, s->clip_bias[b], s->comp[b],
                            s->fizz, &ch->fizz);
        }
        s->level_sum[b] += sum;
    }
    finish(s, ch, in, out, n);
}

/* log2(x) in Q8, x > 0: the octave, and the next 8 bits as a straight line between (within 0.09 octave). */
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

/* 2^(x / 256) x 256 for x in 0..768, by octaves and a straight line between. */
static int32_t exp2_q8(int32_t x)
{
    return (256 + (x & 255)) << (x >> 8);
}

/*
 * The picture's heat, once a call. Each band's mean |level| this call, smoothed over about 0.2 s (as gears'), times its
 * gain is what goes into its clipper: in octaves (6 dB) from 5 below where it clips (0) to half past it (256), and
 * along that exponentially (2^(2x) - 1 over 3: slow when quiet, faster and faster as it clips). Bypassed: none. The
 * sizzle turns at up to 2.5 cycles a second with the heat.
 */
static void follow(chef_state *s, uint32_t frames)
{
    const int32_t k = (int32_t)frames * 7; /* Q16: frames / 0.2 s of them */
    for (unsigned b = 0; b < JIM_CHEF_BANDS; b++) {
        int32_t mean = (int32_t)(s->level_sum[b] / (2u * frames));
        s->level_sum[b] = 0;
        s->heard_x[b] += ((((mean << 8) - s->heard_x[b]) >> 4) * k) >> 12;
        int32_t heard = s->heard_x[b] >> 8;
        int32_t heat = 0;
        if (heard > 0 && s->drive[b] > 0) {
            /* the clipper's input in octaves against the knee: log2(level) + log2(gain) - log2(196608), Q8; the gain's
             * log2 is (-12 + 42 v) / 6.02 */
            int32_t octaves = log2_q8((uint32_t)heard) + (-510 + ((s->drive[b] * 1786) >> 15)) - 4502;
            int32_t x = ((octaves + 5 * 256) * 47) >> 8; /* 0..256 over five and a half octaves */
            x = x < 0 ? 0 : x > 256 ? 256 : x;
            heat = ((exp2_q8(2 * x) - 256) * 85) >> 8;
            heat = heat > 256 ? 256 : heat;
        }
        s->heat[b] = heat;
        s->sizzle[b] += ((uint32_t)heat * frames * 951u) >> 16; /* 2.5 cycles a second at 256 */
    }
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *out_left, q31 *out_right,
                    uint32_t frames)
{
    chef_state *s = state;
    for (uint32_t done = 0; done < frames;) {
        if (s->tick_pos == 0u) {
            control(s);
        }
        uint32_t n = TICK - s->tick_pos;
        n = frames - done < n ? frames - done : n;
        channel(s, &s->channel[0], in_left != NULL ? in_left + done : NULL, out_left + done, n);
        channel(s, &s->channel[1], in_right != NULL ? in_right + done : NULL, out_right + done, n);
        s->tick_pos = (s->tick_pos + n) & (TICK - 1u);
        done += n;
    }
    if (frames) {
        follow(s, frames);
    }
}

/* ---- the screen ---- */

/* The encoders' tints for lines on black (docs/drawing.md, style 3), and each at 0.375 for depth (style 4). */
static const jim_rgb565 tint[JIM_CHEF_BANDS] = {
    JIM_RGB(0x5b, 0x8d, 0xff), JIM_RGB(0x1f, 0xe3, 0x9a), JIM_RGB(0xee, 0xee, 0xee), JIM_RGB(0xff, 0xa6, 0x00),
};
static const jim_rgb565 faded[JIM_CHEF_BANDS] = {
    JIM_RGB(0x22, 0x35, 0x60), JIM_RGB(0x0b, 0x55, 0x3a), JIM_RGB(0x59, 0x59, 0x59), JIM_RGB(0x60, 0x3e, 0x00),
};

#define S JIM_SUB
#define KAPPA 145 /* 0.5523 x 256: a quarter ellipse as a cubic */

/* An ellipse about (cx, cy), radii rx, ry (JIM_SUB units), as four cubics: a closed subpath of its own. */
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
    st.join = JIM_JOIN_ROUND;
    st.cap = JIM_CAP_ROUND;
    st.alpha = alpha > 256 ? 256 : alpha;
    jim_stroke(c, p, &st);
}

/* A small hash: where the k-th bubble of its n-th life comes up. */
static JIM_COLD uint32_t hash(uint32_t k, uint32_t n)
{
    uint32_t h = (k * 0x9E3779B1u) ^ (n * 0x85EBCA77u);
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    return h;
}

/* A pan's shape (pixels). */
typedef struct pan_shape {
    int rx, ry;    /* the rim's half width and half height */
    int depth;     /* rim to bottom */
    int bottom_rx; /* the bottom's half width; 0: round, a wok */
    int handle;    /* the handle's length */
    int square;    /* a griddle: a flat square plate in perspective */
} pan_shape;

static const pan_shape shapes[JIM_CHEF_BANDS] = {
    { 26, 8, 9, 22, 16, 0 },  /* blue: the big skillet, heavy and wide */
    { 21, 8, 17, 0, 16, 0 },  /* green: the wok, a deep round bowl */
    { 15, 5, 6, 12, 19, 0 },  /* white: the small round pan */
    { 23, 7, 3, 0, 12, 1 },   /* orange: the square griddle */
};

/* The burner under a pan: a short line, and tongues of flame as tall as the drive (none when off, fading in over its
 * first steps: style 7), flickering a little only while it sizzles. */
static JIM_COLD void flames(const jim_canvas *c, const chef_state *s, unsigned b, int cx, int base)
{
    jim_path p;
    jim_path_begin(&p, 0, 0);
    jim_move(&p, cx - 13 * S, base + S);
    jim_line_to(&p, cx + 13 * S, base + S);
    stroke(c, &p, faded[b], 22, 256);
    const int drive = s->drive[b];
    if (drive < 300) {
        return;
    }
    jim_path_begin(&p, 0, 0);
    for (int k = -2; k <= 2; k++) {
        /* the flicker: from the sizzle's phase, so it stops with the sound */
        const uint32_t ph = (s->sizzle[b] * (uint32_t)(5 + k)) >> 3;
        const int wobble = ((int)((ph >> 8) & 255u) - 128) * s->heat[b] >> 13; /* about +-4 x heat */
        const int tall = k == 0 ? 4 : k == -2 || k == 2 ? 2 : 3;
        const int h = ((3 * S + (drive * 7 * S >> 15)) * tall >> 2) + wobble * S / 8;
        const int x = cx + k * 5 * S, w = 2 * S;
        jim_move(&p, x - w, base);
        jim_curve_to(&p, x - w, base - h / 2, x - w / 4, base - h * 3 / 4, x, base - h);
        jim_curve_to(&p, x + w / 4, base - h * 3 / 4, x + w, base - h / 2, x + w, base);
    }
    const int alpha = drive < 3000 ? (drive - 300) * 256 / 2700 : 256;
    stroke(c, &p, tint[b], 18, alpha);
}

/* The pan itself: the body (bottom and walls), the rim, what is in it, the handle. */
static JIM_COLD void pan(const jim_canvas *c, unsigned b, int cx, int rim_y)
{
    const pan_shape *sh = &shapes[b];
    const int rx = sh->rx * S, ry = sh->ry * S, depth = sh->depth * S;
    jim_path p;
    jim_path_begin(&p, 0, 0);
    if (sh->square) {
        /* the griddle: its top a parallelogram (a square seen from above and in front), its thickness below */
        const int skew = 6 * S;
        jim_move(&p, cx - rx + skew, rim_y - ry);
        jim_line_to(&p, cx + rx + skew, rim_y - ry);
        jim_line_to(&p, cx + rx - skew, rim_y + ry);
        jim_line_to(&p, cx - rx - skew, rim_y + ry);
        jim_close(&p);
        jim_move(&p, cx - rx - skew, rim_y + ry);
        jim_line_to(&p, cx - rx - skew, rim_y + ry + depth);
        jim_line_to(&p, cx + rx - skew, rim_y + ry + depth);
        jim_line_to(&p, cx + rx + skew, rim_y - ry + depth);
        jim_line_to(&p, cx + rx + skew, rim_y - ry);
        jim_move(&p, cx + rx - skew, rim_y + ry);
        jim_line_to(&p, cx + rx - skew, rim_y + ry + depth);
        /* the handle, from the right edge */
        jim_move(&p, cx + rx, rim_y);
        jim_line_to(&p, cx + rx + sh->handle * S, rim_y - 2 * S);
        stroke(c, &p, tint[b], 30, 256);
        /* its ridges, faded */
        jim_path_begin(&p, 0, 0);
        for (int k = -2; k <= 2; k++) {
            const int x = cx + k * rx * 2 / 7;
            jim_move(&p, x + skew * 3 / 4, rim_y - ry * 3 / 4);
            jim_line_to(&p, x - skew * 3 / 4, rim_y + ry * 3 / 4);
        }
        stroke(c, &p, faded[b], 22, 256);
        return;
    }
    /* the body: down the left wall, the front of the bottom, up the right wall */
    jim_move(&p, cx - rx, rim_y);
    if (sh->bottom_rx) {
        const int brx = sh->bottom_rx * S;
        jim_line_to(&p, cx - brx, rim_y + depth);
        jim_curve_to(&p, cx - brx / 2, rim_y + depth + ry * 2 / 3, cx + brx / 2, rim_y + depth + ry * 2 / 3,
                     cx + brx, rim_y + depth);
        jim_line_to(&p, cx + rx, rim_y);
    } else {
        /* the wok: one round bowl, and a small loop handle on its far side */
        jim_curve_to(&p, cx - rx, rim_y + depth * 3 / 4, cx - rx / 2, rim_y + depth, cx, rim_y + depth);
        jim_curve_to(&p, cx + rx / 2, rim_y + depth, cx + rx, rim_y + depth * 3 / 4, cx + rx, rim_y);
        jim_move(&p, cx - rx - S, rim_y - S);
        jim_curve_to(&p, cx - rx - 6 * S, rim_y - 2 * S, cx - rx - 6 * S, rim_y + 4 * S, cx - rx, rim_y + 3 * S);
    }
    /* the handle */
    jim_move(&p, cx + rx, rim_y);
    jim_line_to(&p, cx + rx + sh->handle * S, rim_y - sh->handle * S / 3);
    stroke(c, &p, tint[b], 30, 256);
    /* the rim */
    jim_path_begin(&p, 0, 0);
    ellipse(&p, cx, rim_y, rx, ry);
    stroke(c, &p, tint[b], 22, 256);
}

/*
 * The sizzle over a pan. Up to eight bubbles on what is cooking, each its own life (it swells, then pops), coming up
 * somewhere new each life; up to three wisps of steam rising and fading. How many show, how big and bright, follows
 * the heat; the last one comes in by fading (style 7). The griddle spits sparks instead of bubbles. Every shape is
 * placed by its own life, never by screen position, so nothing shimmers (style 9).
 */
static JIM_COLD void sizzle(const jim_canvas *c, const chef_state *s, unsigned b, int cx, int rim_y, int top)
{
    const int heat = s->heat[b];
    if (heat < 4) {
        return;
    }
    const pan_shape *sh = &shapes[b];
    const int rx = (sh->rx - 5) * S, ry = (sh->ry - 2) * S;
    const uint32_t phase = s->sizzle[b];
    jim_path p;
    const int bubbles = 8 * heat; /* in 256ths of a bubble */
    jim_path_begin(&p, 0, 0);
    int drawn = 0;
    for (int k = 0; k < 8 && k * 256 + 64 < bubbles; k++) {
        const uint32_t t = phase * 2u + (uint32_t)k * 0x2000u; /* two lives a sizzle cycle, staggered */
        const uint32_t life = t & 0xFFFFu, n = t >> 16;
        const uint32_t h = hash((uint32_t)k + b * 8u, n);
        const int u = (int)(h & 255u) - 128, v = (int)((h >> 8) & 255u) - 128; /* in the surface's ellipse */
        const int x = cx + u * rx / 128, y = rim_y + v * ry / 160;
        if (sh->square) {
            /* a spark: a short dash flying up and out from the plate */
            const int dir = (h >> 16) & 1u ? 1 : -1;
            const int up = (int)(life * 18u >> 16) * S, out = dir * (int)(life * 8u >> 16) * S;
            const int len = 2 * S + heat * 3 * S / 256;
            jim_move(&p, x + out, y - up);
            jim_line_to(&p, x + out + dir * len / 3, y - up - len);
        } else {
            /* a bubble: swells to its size, then pops */
            const int r = S + (int)(life * (uint32_t)(S + heat * 2 * S / 256) >> 16);
            jim_circle(&p, x, y - r, r);
        }
        drawn++;
    }
    if (drawn) {
        stroke(c, &p, tint[b], 18, 128 + heat / 2);
    }
    /* steam: three wisps at most, rising from the pan to the top of the picture, fading as they go */
    const int wisps = 3 * heat;
    const int rise = rim_y - ry - top;
    for (int k = 0; k < 3 && k * 256 + 32 < wisps; k++) {
        const int part = wisps - k * 256 > 256 ? 256 : wisps - k * 256;
        const uint32_t life = (phase + (uint32_t)k * 0x5555u) & 0xFFFFu;
        const int h = rise * 2 / 3, w = 3 * S;
        const int y0 = rim_y - ry - (int)((uint32_t)(rise - h) * life >> 16);
        const int x = cx + (k - 1) * rx * 3 / 4;
        const int alpha = ((int)((65536u - life) >> 8) * part >> 8) * (150 + heat / 2) >> 8;
        if (alpha < 12) {
            continue;
        }
        jim_path_begin(&p, 0, 0);
        jim_move(&p, x, y0);
        jim_curve_to(&p, x - w, y0 - h / 6, x - w, y0 - h / 3, x, y0 - h / 2);
        jim_curve_to(&p, x + w, y0 - h * 2 / 3, x + w, y0 - h * 5 / 6, x, y0 - h);
        stroke(c, &p, tint[b], 18, alpha);
    }
}

static JIM_COLD void visual(const void *state, const struct jim_canvas *canvas, int x0, int y0, int x1, int y1)
{
    static const char *const names[JIM_CHEF_BANDS] = { "chef.low", "chef.mid", "chef.himid", "chef.high" };
    const chef_state *s = state;
    const jim_canvas *c = canvas;
    const int cell = (x1 - x0) / (int)JIM_CHEF_BANDS;
    const int base = (y1 - 3) * S;   /* the burners */
    const int bottom = base - 9 * S; /* the pans' bottoms, over the flames */
    char text[8];
    for (unsigned b = 0; b < JIM_CHEF_BANDS; b++) {
        const pan_shape *sh = &shapes[b];
        const int left = x0 + (int)b * cell;
        const int cx = (left + cell / 2 - 6) * S;
        const int rim_y = bottom - (sh->depth + (sh->square ? sh->ry : sh->bottom_rx ? sh->ry / 2 : 0)) * S;
        flames(c, s, b, cx, base);
        pan(c, b, cx, rim_y);
        sizzle(c, s, b, cx, rim_y, (y0 + 1) * S);
        jim_decimal(text, s->heat[b] * 100 >> 8);
        jim_ui_note(names[b], text, left, y0, cell, y1 - y0); /* the sizzle, 0-100 */
    }
}

static JIM_COLD int animating(const void *state)
{
    const chef_state *s = state;
    return s->heat[0] | s->heat[1] | s->heat[2] | s->heat[3];
}

/* A signed whole number of decibels into text ("+12db", "-3db"). */
static JIM_COLD void decibels(char *text, uint32_t max, int32_t db)
{
    char n[12];
    text[0] = db > 0 ? '+' : 0;
    text[1] = 0;
    jim_decimal(n, db);
    jim_str_append(text, (int)max, n);
    jim_str_append(text, (int)max, "db");
}

/* A heat in decibels, as its gain: -12 to +30 dB ("off" at 0); the level in decibels, 20 log10(2 v). */
static JIM_COLD int show(const void *state, uint32_t param, char *text, uint32_t max)
{
    const chef_state *s = state;
    if (param < JIM_CHEF_BANDS) {
        const q15 v = s->drive[param];
        if (v == 0) {
            jim_str_copy(text, (int)max, "off");
            return 0;
        }
        decibels(text, max, -12 + ((v * 42 + 16384) >> 15));
        return v * 1000 / Q15_MAX;
    }
    if (param == JIM_CHEF_PARAM_LEVEL) {
        const int32_t v = s->level.target >> 16;
        if (v < 33) { /* under -60 dB */
            jim_str_copy(text, (int)max, "-inf");
        } else {
            /* log2(2 v / 32768) in Q8 is log2_q8(v) - 14 x 256; times 6.02 dB */
            decibels(text, max, ((log2_q8((uint32_t)v) - 14 * 256) * 1541 + 32768) >> 16);
        }
        return v * 1000 / Q15_MAX;
    }
    return -2;
}

const jim_module jim_engine_chef = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_EFFECT,
    .id = "org.jimos.chef",
    .name = "chef",
    .state_size = sizeof(chef_state),
    .state_align = _Alignof(chef_state),
    /* the effects list (ABI 5): the low and mid drives on blue and green, the mix on white */
    .listed = { JIM_CHEF_PARAM_LOW + 1u, JIM_CHEF_PARAM_MID + 1u, JIM_CHEF_PARAM_MIX + 1u },
    .params = {
        [JIM_CHEF_PARAM_LOW] = { "low heat", 18725 },     /* +12 dB */
        [JIM_CHEF_PARAM_MID] = { "mid heat", 17160 },     /* +10 dB */
        [JIM_CHEF_PARAM_HI_MID] = { "hi-mid heat", 15600 }, /* +8 dB */
        [JIM_CHEF_PARAM_HIGH] = { "high heat", 12483 },    /* +4 dB */
        [JIM_CHEF_PARAM_WARMTH] = { "warmth", 20000 },
        [JIM_CHEF_PARAM_TONE] = { "tone", Q15_MAX },
        [JIM_CHEF_PARAM_MIX] = { "mix", Q15_MAX },
        [JIM_CHEF_PARAM_LEVEL] = { "level", 16384 },       /* unity */
    },
    .help = { "heat: a band's drive into its own warm clipper", "bands: 200 hz, 1 khz and 4 khz apart",
              "the more heat and sound, the more it sizzles" },
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .animating = animating,
    .visual = visual,
    .show = show,
};
