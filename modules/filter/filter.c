/*
 * Filter: a utilitarian multimode filter (E192). Per frame, for each side (x the input, silence if the slot
 * has none):
 *
 *   u      clip(x drive / 3)                              q31_soft_clip: drive/2 when quiet, so the filter works at
 *                                                         half scale, with room for its resonance; with no drive
 *                                                         (settled), x/2 and no clipper
 *   v1 v2  jim_svf_step(u)                                band and low (Simper's trapezoidal SVF, jim/dsp/svf.h)
 *          band' = v1 (1 + k/2)                           the band-pass, about as loud as the others (unity at its
 *                                                         peak without resonance, Q at it with)
 *          high  = u - k v1 - v2
 *   y      low -> band' -> high by the mode               q31_crossfade, the first half of the mode low to band, the
 *                                                         second band to high
 *   wet    clip(2y) / sqrt(drive)                         q31_soft_clip of 4/3 y: unity when quiet, so a resonant
 *                                                         peak rounds off at full scale instead of wrapping
 *   out    x + mix (wet - x)                              wet alone with the mix at its top (settled)
 *
 * The envelope follower: the louder side's |x|, rising in 1.5 ms and falling in 190 ms. Every 16 frames (the control
 * step) the cutoff is the control's (gliding, 3 ms), raised by envelope x amount x 5 octaves, and the filter is
 * designed again (jim_svf_design: one division a step). k = 1/Q = 2 x 50^-resonance. Drive and its make-down glide a
 * step at a time; the mode and the mix glide per frame (1/128 of the way). The output is the same whatever the host's
 * block size: the control step counts frames in the state, and the shortcuts (no drive, wholly wet) are decided at a
 * step. Inside a step each side runs alone, replaying the same glides (as the drive's channels): one loop for both
 * spilled the Blackfin's registers (505 cycles a frame against 352 now, the effect benchmark then, simulator; now `jimos module bench filter`).
 *
 * Fixed point (jim/dsp/fixed.h): Q31 signal, no 64-bit arithmetic, no floats. exp2 and log2 here are small
 * approximations, for the controls and the picture only.
 *
 * Its page: the UI kit's blocks under the filter's response, drawn live (log frequency, 20 Hz to 20 kHz; +24 dB to
 * -36 dB) in the cutoff's blue, a green ring at the resonance's peak (faded in with the resonance), and, when the
 * envelope opens it, the response at the control's cutoff faded behind and an orange line from there to where the
 * sound has taken it. The line thickens a little with the level.
 */
#include "jim/engines/filter.h"

#include <stddef.h>

#include "jim/dsp/pitch.h"
#include "jim/dsp/svf.h"
#include "jim/gfx.h"
#include "jim/path.h"
#include "jim/ui.h"

#define STEP 16u                  /* frames a control step */
#define SMOOTH_SHIFT 7            /* the mode's and the mix's glide: 1/128 of the way a frame */
#define ENV_RISE 6                /* the follower: 64 frames up, 1.5 ms */
#define ENV_FALL 13               /* 8192 frames down, 190 ms */
#define GLIDE 244620834           /* per step, Q31: 3 ms */
#define SHOWN 3893000             /* the picture's level, per step: 0.2 s */
#define ONE_THIRD 715827883       /* Q31 */
#define TWO_THIRDS 1431655765     /* Q31 */
#define PITCH_LOW (16 * 256)      /* the cutoff's bottom: 20.6 Hz */
#define PITCH_SPAN (JIM_SVF_PITCH_MAX - PITCH_LOW) /* to 13 kHz */
#define ENV_SPAN (60 * 256)       /* the envelope at full scale and full amount: 5 octaves */
#define WET ((q31)Q15_MAX << 16)  /* the mix at its top */
#define Q_OCTAVES 11559           /* log2(50) x 2, Q10: a resonance step in octaves of k, Q16 per Q15 unit */

typedef struct filter_state {
    jim_svf_coefs coefs;
    q31 khalf;                /* k/2, Q31 (saturated at 1) */
    jim_svf sides[2];
    int32_t pitch_q8, pitch_target_q8; /* the control's cutoff, gliding (1/256 semitone, Q8) */
    q31 damping, damping_target;       /* k, Q28 */
    q31 pre, pre_target;      /* drive / 3, Q27 */
    q31 comp, comp_target;    /* 1 / sqrt(drive), Q31 */
    q31 mode, mode_target;    /* Q31 */
    q31 mix, mix_target;      /* Q31 */
    q31 amount;               /* the envelope's amount, Q31 */
    q31 env;                  /* the follower, Q31 */
    uint32_t countdown;
    uint8_t wet_only;
    uint8_t clean;            /* no drive, settled: no clipper before the filter, no make-down after it (a control
                               * step's decision) */         /* the mix at the top and settled: the dry signal not mixed in (set at a control step) */
    /* for the picture */
    int32_t pitch_now;        /* the cutoff heard: the control's and the envelope's */
    q31 level;                /* the follower, smoothed (0.2 s) */
    q15 values[JIM_PARAM_COUNT];
} filter_state;

/* log2(x) in Q16, x > 0 (within 0.005). */
static JIM_COLD int32_t log2_q16(uint32_t x)
{
    int32_t n = 31;
    if (!(x & 0xFFFF0000u)) {
        n -= 16, x <<= 16;
    }
    if (!(x & 0xFF000000u)) {
        n -= 8, x <<= 8;
    }
    if (!(x & 0xF0000000u)) {
        n -= 4, x <<= 4;
    }
    if (!(x & 0xC0000000u)) {
        n -= 2, x <<= 2;
    }
    if (!(x & 0x80000000u)) {
        n -= 1, x <<= 1;
    }
    const uint32_t f = (x << 1) >> 16;
    const uint32_t bend = (((f * (65536u - f)) >> 16) * 22715u) >> 16;
    return (int32_t)((uint32_t)n << 16) + (int32_t)(f + bend);
}

/* 2^(oct), oct in Q16, as Q(bits): 0 below the format, saturated above it. 2^f as 1 + f (0.6565 + 0.3435 f). */
static q31 exp2_q(int32_t oct, int bits)
{
    const int32_t n = oct >> 16;
    const uint32_t f = (uint32_t)oct & 0xFFFFu;
    const uint32_t m = (65536u + ((f * (43024u + ((22512u * f) >> 16))) >> 16)) << 14; /* Q30, 1..2 */
    const int32_t shift = 30 - bits - n;
    if (shift >= 31) {
        return 0;
    }
    return shift < 0 ? Q31_MAX : (q31)(m >> shift);
}

static void set_param(filter_state *s, uint8_t index, q15 value)
{
    value = value < 0 ? 0 : value;
    if (index < JIM_PARAM_COUNT) {
        s->values[index] = value;
    }
    switch (index) {
    case JIM_FILTER_PARAM_CUTOFF:
        s->pitch_target_q8 = (PITCH_LOW + (int32_t)((uint32_t)value * PITCH_SPAN >> 15)) << 8;
        break;
    case JIM_FILTER_PARAM_RESONANCE: s->damping_target = exp2_q(65536 - (value * Q_OCTAVES >> 10), 28); break;
    case JIM_FILTER_PARAM_MODE: s->mode_target = q15_to_q31(value); break;
    case JIM_FILTER_PARAM_ENVELOPE: s->amount = q15_to_q31(value); break;
    case JIM_FILTER_PARAM_DRIVE: { /* 0..4 octaves of gain (24 dB), Q16 */
        s->clean = 0;
        const int32_t oct = value * 8;
        s->pre_target = q31_mul_q31(exp2_q(oct, 27), ONE_THIRD);
        s->comp_target = exp2_q(-oct / 2, 31);
        break;
    }
    case JIM_FILTER_PARAM_MIX: s->mix_target = q15_to_q31(value), s->wet_only = 0; break;
    default: break;
    }
}

/* One control step: the glides, the cutoff with the envelope, the filter designed again. */
static void control(filter_state *s)
{
    s->pitch_q8 += q31_mul_q31(s->pitch_target_q8 - s->pitch_q8, GLIDE);
    s->damping += q31_mul_q31(s->damping_target - s->damping, GLIDE);
    s->pre += q31_mul_q31(s->pre_target - s->pre, GLIDE);
    s->comp += q31_mul_q31(s->comp_target - s->comp, GLIDE);
    const q31 lift = q31_mul_q31(s->env, s->amount);
    const int32_t pitch = (s->pitch_q8 >> 8) + (((lift >> 16) * ENV_SPAN) >> 15);
    s->coefs = jim_svf_design(pitch, s->damping);
    s->khalf = s->damping >= (1 << 29) ? Q31_MAX : s->damping << 2;
    s->pitch_now = pitch > JIM_SVF_PITCH_MAX ? JIM_SVF_PITCH_MAX : pitch;
    s->level += q31_mul_q31(s->env - s->level, SHOWN);
    s->wet_only = s->mix_target == WET && s->mix >= WET - 256;
    s->mix = s->wet_only ? WET : s->mix;
    s->clean = s->values[JIM_FILTER_PARAM_DRIVE] == 0 && s->pre - s->pre_target < 256 && s->pre_target - s->pre < 256 &&
               s->comp_target - s->comp < 256;
}

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    (void)config;
    filter_state *s = state;
    for (uint8_t i = 0; i < JIM_PARAM_COUNT; i++) {
        set_param(s, i, jim_engine_filter.params[i].initial);
    }
    s->pitch_q8 = s->pitch_target_q8;
    s->damping = s->damping_target;
    s->pre = s->pre_target;
    s->comp = s->comp_target;
    s->mode = s->mode_target;
    s->mix = s->mix_target;
    control(s); /* the filter designed */
    s->countdown = STEP;
}

static void handle_event(void *state, const jim_event *event)
{
    if (event->type == JIM_EVENT_PARAM) {
        set_param(state, event->param, event->value);
    }
}

/* |x|, saturated: Q31_MIN gives Q31_MAX. */
JIM_INLINE q31 magnitude(q31 x)
{
    const q31 a = x < 0 ? -(x + 1) : x;
    return a;
}

#define PRE_HIGH (Q31_MAX >> 4)
#define PRE_LOW (-PRE_HIGH - 1)

/* One side's frame. */
JIM_INLINE q31 one(jim_svf *f, const jim_svf_coefs *c, q31 khalf, q31 x, q31 pre, q31 comp, q31 mode, q31 mix,
                   int wet_only, int clean)
{
    q31 u = x >> 1; /* clean (no drive): half scale, as the clipper gives a quiet signal */
    if (!clean) {
        q31 g = q31_mul_q31(x, pre); /* x drive / 3, Q27: shifted to Q31, saturating */
        g = g > PRE_HIGH ? PRE_HIGH : g;
        g = g < PRE_LOW ? PRE_LOW : g;
        u = q31_soft_clip((q31)((uint32_t)g << 4));
    }
    const jim_svf_out o = jim_svf_step(f, c, u);
    const q31 kb = q31_mul_q31(o.band, khalf); /* k/2 v1 */
    const q31 band = q31_add_sat(o.band, kb);
    const q31 high = q31_sub_sat(q31_sub_sat(q31_sub_sat(u, kb), kb), o.low);
    const int upper = mode >= (1 << 30);
    const q31 y = upper ? q31_crossfade(band, high, (mode - (1 << 30)) << 1) : q31_crossfade(o.low, band, mode << 1);
    const q31 t = q31_mul_q31(y, TWO_THIRDS);
    const q31 clipped = q31_soft_clip(q31_add_sat(t, t));
    const q31 wet = clean ? clipped : q31_mul_q31(clipped, comp);
    return wet_only ? wet : q31_crossfade(x, wet, mix);
}

/* The mode's and the mix's glides, where a run left them. */
typedef struct glides {
    q31 mode, mix;
} glides;

/* One side through a run (inside one control step): each side replays the same glides from the same start, so the
 * two see identical settings with half the values live at once (as the drive's channels). */
JIM_INLINE glides side_run(const filter_state *s, jim_svf *state, const q31 *in, q31 *out, uint32_t frames,
                           int wet_only, int clean)
{
    jim_svf f = *state;
    const jim_svf_coefs c = s->coefs;
    const q31 khalf = s->khalf, pre = s->pre, comp = s->comp;
    const q31 mode_target = s->mode_target, mix_target = s->mix_target;
    q31 mode = s->mode, mix = s->mix;
    for (uint32_t n = 0; n < frames; n++) {
        const q31 x = in != NULL ? in[n] : 0; /* read before out[n] is written: in place is allowed */
        mode += (mode_target - mode) >> SMOOTH_SHIFT;
        mix += wet_only ? 0 : (mix_target - mix) >> SMOOTH_SHIFT;
        out[n] = one(&f, &c, khalf, x, pre, comp, mode, mix, wet_only, clean);
    }
    *state = f;
    return (glides){ mode, mix };
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *out_left, q31 *out_right,
                    uint32_t frames)
{
    filter_state *s = state;
    for (uint32_t done = 0; done < frames;) {
        const uint32_t run = frames - done < s->countdown ? frames - done : s->countdown;
        const q31 *il = in_left != NULL ? in_left + done : NULL, *ir = in_right != NULL ? in_right + done : NULL;
        q31 env = s->env; /* the follower first: both inputs, before either side writes its output */
        for (uint32_t n = 0; n < run; n++) {
            const q31 al = il != NULL ? magnitude(il[n]) : 0, ar = ir != NULL ? magnitude(ir[n]) : 0;
            const q31 a = al > ar ? al : ar;
            env += a > env ? (a - env) >> ENV_RISE : -(env >> ENV_FALL);
        }
        s->env = env;
        glides g;
        switch (s->wet_only + 2 * s->clean) { /* the usual cases, settled: decided a control step at a time */
        case 0:
            side_run(s, &s->sides[0], il, out_left + done, run, 0, 0);
            g = side_run(s, &s->sides[1], ir, out_right + done, run, 0, 0);
            break;
        case 1:
            side_run(s, &s->sides[0], il, out_left + done, run, 1, 0);
            g = side_run(s, &s->sides[1], ir, out_right + done, run, 1, 0);
            break;
        case 2:
            side_run(s, &s->sides[0], il, out_left + done, run, 0, 1);
            g = side_run(s, &s->sides[1], ir, out_right + done, run, 0, 1);
            break;
        default:
            side_run(s, &s->sides[0], il, out_left + done, run, 1, 1);
            g = side_run(s, &s->sides[1], ir, out_right + done, run, 1, 1);
            break;
        }
        s->mode = g.mode, s->mix = g.mix;
        done += run;
        s->countdown -= run;
        if (s->countdown == 0u) {
            control(s);
            s->countdown = STEP;
        }
    }
}

/* ---- The page (main loop) ---- */

#define BLUE JIM_RGB(0x5b, 0x8d, 0xff)
#define BLUE_FADED JIM_RGB(0x22, 0x35, 0x60)
#define GREEN JIM_RGB(0x1f, 0xe3, 0x9a)
#define ORANGE JIM_RGB(0xff, 0xa6, 0x00)

#define VIEW_LOW 3966   /* 20 Hz, as a pitch (1/256 semitone) */
#define VIEW_HIGH 34580 /* 20 kHz */
#define DB_TOP 24
#define DB_BOTTOM (-36)
#define DB_PER_LOG2_QUARTER 1616142483 /* 10 log10(2) / 4, Q31 */

/* The cutoff in hertz, from a pitch. */
static JIM_COLD uint32_t hertz(int32_t pitch)
{
    return ((jim_pitch_increment(pitch) >> 12) * 11025u) >> 18; /* increment x 44100 / 2^32 */
}

static JIM_COLD int show(const void *state, uint32_t param, char *text, uint32_t max)
{
    const filter_state *s = state;
    const q15 v = s->values[param < JIM_PARAM_COUNT ? param : 0];
    char n[12];
    if (param == JIM_FILTER_PARAM_CUTOFF) {
        const uint32_t hz = hertz(s->pitch_target_q8 >> 8);
        if (hz >= 1000u) {
            jim_decimal(text, (int32_t)(hz / 1000u));
            jim_str_append(text, (int)max, ".");
            jim_decimal(n, (int32_t)(hz % 1000u / 100u));
            jim_str_append(text, (int)max, n);
            jim_str_append(text, (int)max, " khz");
        } else {
            jim_decimal(text, (int32_t)hz);
            jim_str_append(text, (int)max, " hz");
        }
        return v * 1000 / Q15_MAX;
    }
    if (param == JIM_FILTER_PARAM_MODE) {
        static const char *const names[] = { "low", "low+band", "band", "band+high", "high" };
        const int i = v < 1640 ? 0 : v < 14745 ? 1 : v < 18022 ? 2 : v < 31127 ? 3 : 4;
        jim_str_copy(text, (int)max, names[i]);
        return v * 1000 / Q15_MAX;
    }
    if (param == JIM_FILTER_PARAM_DRIVE) {
        jim_str_copy(text, (int)max, "+");
        jim_decimal(n, v * 24 / Q15_MAX);
        jim_str_append(text, (int)max, n);
        jim_str_append(text, (int)max, " db");
        return v * 1000 / Q15_MAX;
    }
    return -2;
}

/* Fixed-point products for the response, Q28 operands no larger than 4: (a >> 14)(b >> 14). */
static JIM_COLD uint32_t mul28(uint32_t a, uint32_t b)
{
    return (a >> 14) * (b >> 14);
}

/*
 * The response in dB (Q16) `r` octaves (Q16) from the cutoff, for k (Q28) and the mode (0..Q15_MAX). The analogue
 * prototype the trapezoidal filter matches, H = (lp + band' + high mixed) / (s^2 + k s + 1) at s = jw, w = 2^r. Each
 * |.|^2 is written in v = 2^-|r| (both sides multiplied by w^-4 when w > 1), so every term stays within 0..4 in Q28.
 */
static JIM_COLD int32_t response_db(int32_t r, q31 k, q15 mode)
{
    const uint32_t one = 1u << 28;
    const uint32_t v = (uint32_t)exp2_q(r < 0 ? r : -r, 28);
    const uint32_t u = mul28(v, v);
    const uint32_t c = one + ((uint32_t)k >> 1);                /* 1 + k/2 */
    const uint32_t gap = one - u;                               /* 1 - u, >= 0 */
    const uint32_t den = mul28(gap, gap) + mul28(mul28((uint32_t)k, (uint32_t)k), u);
    const int upper = mode >= 16384;
    const uint32_t t = (uint32_t)(upper ? mode - 16384 : mode) << 14; /* Q28, 0..1 */
    const uint32_t tc = mul28(upper ? one - t : t, c);           /* the band's share times c */
    const uint32_t other = upper ? t : one - t;                  /* the high's (upper) or the low's share */
    const uint32_t band = mul28(mul28(tc, tc), u);
    /* the low's term is 1 below the cutoff and u^2 above; the high's u^2 below and 1 above */
    const int squared = upper ? r <= 0 : r > 0;
    const uint32_t o2 = mul28(other, other);
    const uint32_t num = band + (squared ? mul28(o2, mul28(u, u)) : o2);
    if (num == 0u || den == 0u) {
        return num == 0u ? (DB_BOTTOM - 10) * 65536 : DB_TOP * 65536;
    }
    return q31_mul_q31(log2_q16(num) - log2_q16(den), DB_PER_LOG2_QUARTER) * 4;
}

/* A level in dB (Q16) as a height, JIM_SUB units: DB_TOP at y0, DB_BOTTOM at y1. */
static JIM_COLD int y_of(int32_t db, int y0, int y1)
{
    return y0 * JIM_SUB + (DB_TOP * 256 - db / 256) * (y1 - y0) * JIM_SUB / ((DB_TOP - DB_BOTTOM) * 256);
}

/* The curve as a stroke, from 20 Hz to 20 kHz, with extra points about the cutoff (its peak may be a pixel wide). */
static JIM_COLD void curve(const jim_canvas *c, const filter_state *s, int32_t cutoff, int x0, int y0, int x1, int y1,
                           jim_rgb565 colour, int width)
{
    static const int16_t near[] = { -1536, -384, -96, -24, 0, 24, 96, 384, 1536 }; /* 1/256 semitone */
    const int w = x1 - x0;
    jim_path p;
    jim_path_begin(&p, 0, 0);
    unsigned k = 0;
    int started = 0;
    const int points = w / 4;
    for (int i = 0; i <= points; i++) {
        const int32_t grid = VIEW_LOW + (int32_t)(VIEW_HIGH - VIEW_LOW) * i / points;
        for (;;) {
            int32_t pitch = grid;
            const int extra = k < sizeof near / sizeof near[0] && cutoff + near[k] <= grid;
            if (extra) {
                pitch = cutoff + near[k++];
                if (pitch < VIEW_LOW) {
                    continue;
                }
            }
            const int32_t r = (pitch - cutoff) * 256 / 12; /* octaves, Q16 */
            int32_t db = response_db(r, s->damping, s->values[JIM_FILTER_PARAM_MODE]);
            db = db > DB_TOP * 65536 ? DB_TOP * 65536 : db < (DB_BOTTOM - 4) * 65536 ? (DB_BOTTOM - 4) * 65536 : db;
            const int x = x0 * JIM_SUB + (int)((pitch - VIEW_LOW) * w * JIM_SUB / (VIEW_HIGH - VIEW_LOW));
            const int y = y_of(db, y0, y1);
            if (!started) {
                jim_move(&p, x, y);
                started = 1;
            } else {
                jim_line_to(&p, x, y);
            }
            if (!extra) {
                break;
            }
        }
    }
    jim_style st = JIM_STYLE(colour);
    st.width = width;
    st.join = JIM_JOIN_BEVEL;
    jim_stroke(c, &p, &st);
}

static JIM_COLD int x_of(int32_t pitch, int x0, int x1)
{
    return x0 * JIM_SUB + (int)((pitch - VIEW_LOW) * (x1 - x0) * JIM_SUB / (VIEW_HIGH - VIEW_LOW));
}

static JIM_COLD void visual(const void *state, const struct jim_canvas *canvas, int x0, int y0, int x1, int y1)
{
    const filter_state *s = state;
    const int32_t base = s->pitch_q8 >> 8, now = s->pitch_now;
    const int zero = y0 + (y1 - y0) * DB_TOP / (DB_TOP - DB_BOTTOM);
    jim_fill(canvas, x0, zero, x1, zero + 1, JIM_UI_LINE); /* 0 dB */

    /* the envelope's push: the response at the control's cutoff, faded, and an orange line to the cutoff heard */
    const int pushed = now - base > 64;
    if (pushed) {
        curve(canvas, s, base, x0, y0, x1, y1, BLUE_FADED, 18);
    }
    /* the level thickens the line a little: 1.4 px at -48 dB and below, 2 px at full scale */
    int32_t db = s->level > 0 ? (log2_q16((uint32_t)s->level) - (31 << 16)) * 6 : -48 * 65536; /* about 6 dB an octave */
    db = db < -48 * 65536 ? -48 * 65536 : db;
    const int width = 22 + (int)((db + 48 * 65536) / 65536) * 10 / 48;
    curve(canvas, s, now, x0, y0, x1, y1, BLUE, width);
    if (s->values[JIM_FILTER_PARAM_ENVELOPE] > 0 && pushed) {
        jim_path p;
        jim_path_begin(&p, 0, 0);
        const int y = (y1 - 3) * JIM_SUB;
        jim_move(&p, x_of(base, x0, x1), y);
        jim_line_to(&p, x_of(now, x0, x1), y);
        jim_style st = JIM_STYLE(ORANGE);
        st.width = 30;
        st.cap = JIM_CAP_ROUND;
        jim_stroke(canvas, &p, &st);
    }

    /* the resonance's peak: a green ring at the cutoff, faded in as the resonance rises */
    const q15 res = s->values[JIM_FILTER_PARAM_RESONANCE];
    if (res > 1000) {
        const int32_t mode = s->values[JIM_FILTER_PARAM_MODE];
        int32_t peak = response_db(0, s->damping, (q15)mode);
        peak = peak > DB_TOP * 65536 ? DB_TOP * 65536 : peak;
        const int py = y_of(peak, y0, y1);
        jim_path p;
        jim_path_begin(&p, 0, 0);
        jim_circle(&p, x_of(now, x0, x1), py, (3 * JIM_SUB) + res * (2 * JIM_SUB) / Q15_MAX);
        jim_style st = JIM_STYLE(GREEN);
        st.width = 22;
        st.alpha = 64 + res * 192 / Q15_MAX;
        jim_stroke(canvas, &p, &st);
    }
    char text[12];
    jim_decimal(text, (int32_t)hertz(now));
    jim_ui_note("filter.cutoff", text, x0, y0, x1 - x0, y1 - y0);
}

static JIM_COLD int animating(const void *state)
{
    const filter_state *s = state;
    /* the line follows the level, and the cutoff the envelope: move while there is sound (above -66 dB) or a push */
    return s->level > (1 << 20) || s->pitch_now - (s->pitch_q8 >> 8) > 64;
}

const jim_module jim_engine_filter = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .listed = { JIM_FILTER_PARAM_CUTOFF + 1u, JIM_FILTER_PARAM_RESONANCE + 1u, JIM_FILTER_PARAM_MIX + 1u },
    .kind = JIM_MODULE_EFFECT,
    .id = "org.jimos.filter",
    .name = "filter",
    .state_size = sizeof(filter_state),
    .state_align = _Alignof(filter_state),
    .params = {
        [JIM_FILTER_PARAM_CUTOFF] = { "cutoff", 21000 },  /* about 1 kHz */
        [JIM_FILTER_PARAM_RESONANCE] = { "resonance", 12000 }, /* Q about 2 */
        [JIM_FILTER_PARAM_MODE] = { "mode", 0 },
        [JIM_FILTER_PARAM_ENVELOPE] = { "envelope", 0 },
        [JIM_FILTER_PARAM_DRIVE] = { "drive", 0 },
        [JIM_FILTER_PARAM_MIX] = { "mix", Q15_MAX },
    },
    .help = { "mode morphs low-pass, band-pass, high-pass", "envelope: the sound opens the cutoff" },
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .animating = animating,
    .visual = visual,
    .show = show,
};
