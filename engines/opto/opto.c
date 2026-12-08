/*
 * Opto: a leveling compressor after the vintage optical kind (E19x-optofilter). Meant for buses: slow, smooth and
 * program-dependent, a gentle ratio, a little tube colour, and a mix for parallel compression.
 *
 * Per frame (stereo, the detection linked):
 *
 *   p      max(l^2, r^2)                                  the louder side's power
 *   ms     one-pole on p, 256 frames (5.8 ms)             the power the cell's lamp sees
 *   g      the gain, interpolated linearly to its target over each 16-frame control step
 *   y      x g                                            (g: the cell's reduction and the make-up gain, Q26)
 *   w      y + tube/5 y^2, then a DC blocker (6.9 Hz)     the tube's even colour (its DC taken out)
 *   wet    w + tube (clip(w) - w)                         clip: q31_soft_clip of 2/3 w, unity when quiet
 *   out    x + mix (wet - x)                              q31_crossfade
 *
 * Every 16 frames (the control step, 2.76 kHz), in decibels (Q16):
 *
 *   level  10 log10(ms)
 *   gr     the static curve: none below the knee, (1 - 1/ratio) (level - threshold) above it, a quadratic between;
 *          compress: 3:1, a 10 dB knee; limit: 12:1, a 4 dB knee. The threshold is +4 dBFS - 50 dB x reduction.
 *   cell   the optical cell, the reduction heard. It rises to gr in about 6 ms, faster for a bigger jump (an optical
 *          cell's attack is program-dependent). It falls in two stages: quickly (60 ms) down to its memory, then as
 *          slowly as the memory fades. The memory charges towards half the cell's reduction (400 ms) and fades over
 *          2 s: a short peak lets go quickly, a long squeeze slowly, as a real cell does after being lit a while.
 *   gain   2^((make-up - cell) / 6.02 dB)
 *
 * The output is saturated, never wrapped. Block-size invariant: the control step counts frames in the state, and
 * every glide is per frame or per step; wholly wet (settled) is decided at a step and skips the crossfade. Each side
 * runs alone inside a step, replaying the same glides, as the drive's channels. Fixed point (jim/dsp/fixed.h); log2 and exp2 are small approximations here
 * (under 0.01 octave), used at the control rate and for drawing only. No 64-bit arithmetic, no floating point.
 *
 * Its page: the UI kit's blocks under a picture of the amplifier's front panel, in line art: the reduction's knob
 * (blue), a VU meter whose needle shows the gain reduction (smoothed like a VU's, about 80 ms), the gain's knob (green)
 * and the compress / limit switch (orange).
 */
#include "jim/engines/opto.h"

#include <stddef.h>

#include "jim/dsp/osc_sine.h"
#include "jim/gfx.h"
#include "jim/path.h"
#include "jim/ui.h"

#define STEP 16u               /* frames a control step */
#define STEP_SHIFT 4
#define MS_SHIFT 8             /* the power's one-pole: 256 frames */
#define MIX_SHIFT 7            /* the mix's glide, per frame: 128 frames */
#define DC_SHIFT 10            /* DC blocker: 6.9 Hz */
#define TWO_THIRDS 1431655765  /* Q31 */
#define DB_PER_LOG2_QUARTER 1616142483 /* 10 log10(2) / 4, Q31 */
#define OCT_PER_DB 356689313   /* 1 / (20 log10(2)), Q31 */
#define ATTACK 126007262       /* per step, Q31: 6 ms */
#define ATTACK_MOST 644245094  /* 0.3: the fastest attack step */
#define RELEASE 12946358       /* 60 ms */
#define CHARGE 1946948         /* the memory's charge, 400 ms */
#define FADE 389531            /* the memory's fade, 2 s */
#define VU 9717104             /* the needle, 80 ms */
#define GLIDE 244620834        /* make-up and tube, per step: 3 ms */
#define DB(x) ((int32_t)((x) * 65536)) /* decibels, Q16 */
#define FLOOR_DB DB(-200)
#define TUBE_EVEN 5            /* the even colour: tube / 5 */
#define WET ((q31)Q15_MAX << 16) /* the mix at its top */

static const char *const mode_choices[] = { "compress", "limit", NULL };

typedef struct opto_state {
    /* the audio path's */
    q31 ms;                /* the power, Q31 */
    q31 g, g_step;         /* the gain now and its step a frame, Q26 */
    q31 mix, mix_target;   /* Q31 */
    q31 tube, tube_target; /* Q31 */
    q31 dc[2][2];          /* each side's DC blocker: its last input and output */
    int32_t cell, memory;  /* reduction, dB Q16 (positive) */
    int32_t makeup, makeup_target; /* dB Q16 */
    int32_t threshold;     /* dB Q16 */
    uint32_t countdown;    /* frames to the next control step */
    uint8_t limit;
    uint8_t wet_only;      /* the mix at the top and settled: the dry signal not mixed in (set at a control step) */
    /* for the picture */
    int32_t shown;         /* the needle: the reduction, smoothed like a VU (dB Q16) */
    q15 values[JIM_PARAM_COUNT];
} opto_state;

/* log2(x) in Q16, x > 0: the exponent by normalising, the mantissa's log as f + 0.3466 f (1 - f) (within 0.005). */
static int32_t log2_q16(uint32_t x)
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
    const uint32_t f = (x << 1) >> 16; /* the mantissa's fraction, Q16 */
    const uint32_t bend = (((f * (65536u - f)) >> 16) * 22715u) >> 16;
    return (int32_t)((uint32_t)n << 16) + (int32_t)(f + bend);
}

/* 2^f for f in 0..1 (Q16), as 1 + f (0.6565 + 0.3435 f), Q30 (within 0.002). */
static uint32_t exp2_frac_q30(uint32_t f)
{
    const uint32_t p = 43024u + ((22512u * f) >> 16);
    return (65536u + ((f * p) >> 16)) << 14;
}

/* 2^(oct), oct in Q16, as Q(bits): 0 below the format, saturated above it. */
static q31 exp2_q(int32_t oct, int bits)
{
    const int32_t n = oct >> 16; /* floor */
    const uint32_t m = exp2_frac_q30((uint32_t)oct & 0xFFFFu);
    const int32_t shift = 30 - bits - n;
    if (shift >= 31) {
        return 0;
    }
    if (shift < 0) {
        return Q31_MAX; /* m is 2^30..2^31: any left shift overflows */
    }
    return (q31)(m >> shift);
}

/* Power (Q31) in decibels, Q16. */
static int32_t power_db(q31 ms)
{
    if (ms <= 0) {
        return FLOOR_DB;
    }
    const int32_t lg = log2_q16((uint32_t)ms) - (31 << 16); /* -31..0 octaves */
    return q31_mul_q31(lg, DB_PER_LOG2_QUARTER) * 4;
}

/* The static curve: the reduction wanted for a level, dB Q16. */
static int32_t curve(int32_t level, int32_t threshold, int limit)
{
    const int32_t knee = limit ? DB(4) : DB(10);
    const q31 slope = limit ? 1968526677 : TWO_THIRDS; /* 1 - 1/12, 1 - 1/3 */
    const q31 over_2knee = limit ? 268435456 : 107374182; /* 1/8, 1/20 */
    const int32_t over = level - threshold;
    if (over <= -knee / 2) {
        return 0;
    }
    if (over >= knee / 2) {
        return q31_mul_q31(over, slope);
    }
    const int32_t z = (over + knee / 2) >> 8;          /* dB Q8, 0..knee */
    return q31_mul_q31(q31_mul_q31(z * z, over_2knee), slope); /* z^2 / (2 knee), Q16 */
}

/* One control step: the cell, then the gain's target and its step a frame. */
static void control(opto_state *s)
{
    const int32_t gr = curve(power_db(s->ms), s->threshold, s->limit);
    int32_t cell = s->cell;
    if (gr > cell) {
        const int32_t jump = gr - cell; /* a bigger jump, a faster attack: 6 ms, x (1 + jump / 8 dB) */
        q31 a = ATTACK + (ATTACK >> 19) * (jump > DB(60) ? DB(60) : jump);
        a = a > ATTACK_MOST ? ATTACK_MOST : a;
        cell += q31_mul_q31(jump, a);
    } else {
        const int32_t floor = gr > s->memory ? gr : s->memory;
        if (cell > floor) {
            cell -= q31_mul_q31(cell - floor, RELEASE);
        }
    }
    s->cell = cell;
    const int32_t half = cell >> 1;
    s->memory += half > s->memory ? q31_mul_q31(half - s->memory, CHARGE) : -q31_mul_q31(s->memory, FADE);

    s->makeup += q31_mul_q31(s->makeup_target - s->makeup, GLIDE);
    s->tube += q31_mul_q31(s->tube_target - s->tube, GLIDE);
    const q31 target = exp2_q(q31_mul_q31(s->makeup - cell, OCT_PER_DB), 26);
    s->g_step = (target - s->g) >> STEP_SHIFT;
    s->shown += q31_mul_q31(cell - s->shown, VU);
    s->wet_only = s->mix_target == WET && s->mix >= WET - 256;
    s->mix = s->wet_only ? WET : s->mix;
}

static void set_param(opto_state *s, uint8_t index, q15 value)
{
    value = value < 0 ? 0 : value;
    if (index < JIM_PARAM_COUNT) {
        s->values[index] = value;
    }
    switch (index) {
    case JIM_OPTO_PARAM_REDUCTION: s->threshold = DB(4) - value * 100; break; /* 50 dB x v, Q16 */
    case JIM_OPTO_PARAM_GAIN: s->makeup_target = value * 60; break;           /* 30 dB x v */
    case JIM_OPTO_PARAM_MIX: s->mix_target = q15_to_q31(value), s->wet_only = 0; break;
    case JIM_OPTO_PARAM_MODE: s->limit = value > Q15_MAX / 2; break;
    case JIM_OPTO_PARAM_TUBE: s->tube_target = q15_to_q31(value); break;
    default: break;
    }
}

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    (void)config;
    opto_state *s = state;
    for (uint8_t i = 0; i < JIM_PARAM_COUNT; i++) {
        set_param(s, i, jim_engine_opto.params[i].initial);
    }
    s->mix = s->mix_target;
    s->tube = s->tube_target;
    s->makeup = s->makeup_target;
    s->g = exp2_q(q31_mul_q31(s->makeup, OCT_PER_DB), 26);
    s->countdown = STEP;
    s->wet_only = s->mix_target == WET;
}

static void handle_event(void *state, const jim_event *event)
{
    if (event->type == JIM_EVENT_PARAM) {
        set_param(state, event->param, event->value);
    }
}

/* x times the gain (Q26), saturated. */
#define GAIN_HIGH (Q31_MAX >> 5)
#define GAIN_LOW (-GAIN_HIGH - 1)
JIM_INLINE q31 amplify(q31 x, q31 g)
{
    q31 y = q31_mul_q31(x, g);
    y = y > GAIN_HIGH ? GAIN_HIGH : y;
    y = y < GAIN_LOW ? GAIN_LOW : y;
    return (q31)((uint32_t)y << 5);
}

/* The output stage of one side: the even colour, the DC blocker, the odd colour, the mix. */
JIM_INLINE q31 stage(q31 x, q31 y, q15 even, q15 tube, q31 mix, int wet_only, q31 *dc_in, q31 *dc_out)
{
    const q15 y15 = q31_to_q15(y); /* the colours in 16 bits: they are distortion, well below the signal */
    const q31 w = q31_add_sat(y, q15_mul_q31(q31_to_q15(q15_mul_q31(y15, y15)), even));
    const q31 h = w >> 1;
    const q31 d = q31_add_sat(h - *dc_in, *dc_out - (*dc_out >> DC_SHIFT));
    *dc_in = h;
    *dc_out = d;
    const q31 v = q31_add_sat(d, d);
    const q31 clipped = q31_soft_clip(q31_mul_q31(v, TWO_THIRDS));
    const q31 wet = q31_add_sat(v, q15_mul_q31(q31_to_q15(q31_sub_sat(clipped, v)), tube));
    return wet_only ? wet : q31_crossfade(x, wet, mix);
}

/* The gain's and the mix's glides, where a run left them. */
typedef struct glides {
    q31 g, mix;
} glides;

/* One side through a run (inside one control step): each side replays the same glides from the same start (as the
 * drive's channels: half the values live at once). */
JIM_INLINE glides side_run(const opto_state *s, q31 *dc, const q31 *in, q31 *out, uint32_t frames, int wet_only)
{
    const q31 step = s->g_step, mix_target = s->mix_target;
    const q15 tube = q31_to_q15(s->tube), even = (q15)(tube / TUBE_EVEN);
    q31 g = s->g, mix = s->mix, dc_in = dc[0], dc_out = dc[1];
    for (uint32_t n = 0; n < frames; n++) {
        const q31 x = in != NULL ? in[n] : 0; /* read before out[n] is written: in place is allowed */
        g += step;
        mix += wet_only ? 0 : (mix_target - mix) >> MIX_SHIFT;
        out[n] = stage(x, amplify(x, g), even, tube, mix, wet_only, &dc_in, &dc_out);
    }
    dc[0] = dc_in, dc[1] = dc_out;
    return (glides){ g, mix };
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *out_left, q31 *out_right,
                    uint32_t frames)
{
    opto_state *s = state;
    for (uint32_t done = 0; done < frames;) {
        const uint32_t run = frames - done < s->countdown ? frames - done : s->countdown;
        const q31 *il = in_left != NULL ? in_left + done : NULL, *ir = in_right != NULL ? in_right + done : NULL;
        q31 ms = s->ms; /* the detector first: both inputs, before either side writes its output */
        for (uint32_t n = 0; n < run; n++) {
            const q15 l = il != NULL ? q31_to_q15(il[n]) : 0, r = ir != NULL ? q31_to_q15(ir[n]) : 0;
            const q31 pl = q15_mul_q31(l, l), pr = q15_mul_q31(r, r);
            ms += ((pl > pr ? pl : pr) - ms) >> MS_SHIFT;
        }
        s->ms = ms;
        glides gl;
        if (s->wet_only) { /* the usual case on a bus: wholly wet, settled (decided a control step at a time) */
            side_run(s, s->dc[0], il, out_left + done, run, 1);
            gl = side_run(s, s->dc[1], ir, out_right + done, run, 1);
        } else {
            side_run(s, s->dc[0], il, out_left + done, run, 0);
            gl = side_run(s, s->dc[1], ir, out_right + done, run, 0);
        }
        s->g = gl.g, s->mix = gl.mix;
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
#define GREEN_FADED JIM_RGB(0x0b, 0x55, 0x3a)
#define ORANGE JIM_RGB(0xff, 0xa6, 0x00)
#define ORANGE_FADED JIM_RGB(0x60, 0x3e, 0x00)
#define FACE JIM_RGB(0xee, 0xee, 0xee)       /* the needle */
#define FACE_FADED JIM_RGB(0x59, 0x59, 0x59) /* the scale, the window */

static JIM_COLD int show(const void *state, uint32_t param, char *text, uint32_t max)
{
    const opto_state *s = state;
    if (param == JIM_OPTO_PARAM_GAIN) {
        const int32_t tenths = (s->values[param] * 300 + Q15_MAX / 2) / Q15_MAX; /* 0..300: 0.1 dB */
        char n[12];
        jim_str_copy(text, (int)max, "+");
        jim_decimal(n, tenths / 10);
        jim_str_append(text, (int)max, n);
        jim_str_append(text, (int)max, ".");
        jim_decimal(n, tenths % 10);
        jim_str_append(text, (int)max, n);
        jim_str_append(text, (int)max, " db");
        return s->values[param] * 1000 / Q15_MAX;
    }
    return -2;
}

/* A point at `angle` (1/65536 turn, clockwise from +x) and radius r (JIM_SUB units) about (cx, cy). */
static JIM_COLD void at_angle(int cx, int cy, int r, int angle, int *x, int *y)
{
    const jim_phase p = (jim_phase)angle << 16;
    *x = cx + (int)(jim_sine_q15_at(p + 0x40000000u) * r / 32768);
    *y = cy + (int)(jim_sine_q15_at(p) * r / 32768);
}

static JIM_COLD void line(const jim_canvas *c, int x0, int y0, int x1, int y1, jim_rgb565 colour, int width, int cap)
{
    jim_path p;
    jim_path_begin(&p, 0, 0);
    jim_move(&p, x0, y0);
    jim_line_to(&p, x1, y1);
    jim_style st = JIM_STYLE(colour);
    st.width = width;
    st.cap = cap;
    jim_stroke(c, &p, &st);
}

/* A knob: eleven ticks round it (0 to 10, as the panel's), its rim, and its pointer at `value` (0..Q15_MAX), over
 * 270 degrees from bottom left to bottom right. */
#define KNOB_START JIM_DEG(135)
#define KNOB_SWEEP JIM_DEG(270)
static JIM_COLD void knob(const jim_canvas *c, int cx, int cy, int r, q15 value, jim_rgb565 colour, jim_rgb565 faded)
{
    const int X = cx * JIM_SUB + JIM_SUB / 2, Y = cy * JIM_SUB + JIM_SUB / 2, R = r * JIM_SUB;
    jim_path p;
    jim_path_begin(&p, 0, 0);
    for (int i = 0; i <= 10; i++) {
        int ax, ay, bx, by;
        const int a = KNOB_START + KNOB_SWEEP * i / 10;
        at_angle(X, Y, R + 4 * JIM_SUB, a, &ax, &ay);
        at_angle(X, Y, R + (i % 5 == 0 ? 8 : 6) * JIM_SUB, a, &bx, &by);
        jim_move(&p, ax, ay);
        jim_line_to(&p, bx, by);
    }
    jim_style st = JIM_STYLE(faded);
    st.width = 22;
    jim_stroke(c, &p, &st);
    jim_path_begin(&p, 0, 0);
    jim_circle(&p, X, Y, R);
    st = JIM_STYLE(colour);
    st.width = 30;
    jim_stroke(c, &p, &st);
    int ax, ay, bx, by;
    const int a = KNOB_START + (int)((int32_t)KNOB_SWEEP * value / Q15_MAX);
    at_angle(X, Y, R * 3 / 10, a, &ax, &ay);
    at_angle(X, Y, R - 4 * JIM_SUB, a, &bx, &by);
    line(c, ax, ay, bx, by, colour, 30, JIM_CAP_ROUND);
}

/* Where the VU's needle stands for a reduction (dB Q16): 0 at -20 VU's... 1 at +3 VU, the voltage's ratio. The rest
 * position, no reduction, is 0 VU: 10^(-3/20) = 0.708. */
static JIM_COLD int32_t vu_position_q16(int32_t reduction)
{
    const int32_t oct = -q31_mul_q31(reduction, OCT_PER_DB) - 32657; /* log2(10^(-3/20)) = -0.4983, Q16 */
    return exp2_q(oct, 16);
}

#define VU_HALF JIM_DEG(40) /* the scale's half sweep either side of straight up */

static JIM_COLD int vu_angle(int32_t pos_q16)
{
    pos_q16 = pos_q16 < 0 ? 0 : pos_q16 > 65536 ? 65536 : pos_q16;
    return JIM_DEG(270) - VU_HALF + (int)((int32_t)(2 * VU_HALF) * (pos_q16 >> 4) >> 12);
}

/* The meter in its window x0..x1, y0..y1: the needle's pivot below the window (as on the panel, where a cover hides
 * it), so the scale is a wide, flat arc. */
static JIM_COLD void meter(const jim_canvas *c, const opto_state *s, int x0, int y0, int x1, int y1)
{
    const int cx = (x0 + x1) / 2, h = y1 - y0;
    const int below = h * 3 / 5;                 /* the pivot under the window's bottom edge */
    const int R = (h + below - 18) * JIM_SUB;    /* the scale's top 18 px under the window's */
    const int PX = cx * JIM_SUB + JIM_SUB / 2, PY = (y1 + below) * JIM_SUB;

    /* the window */
    jim_path p;
    jim_path_begin(&p, 0, 0);
    jim_rect_path(&p, x0 * JIM_SUB + JIM_SUB / 2, y0 * JIM_SUB + JIM_SUB / 2, (x1 - x0 - 1) * JIM_SUB,
                  (h - 1) * JIM_SUB, 4 * JIM_SUB);
    jim_style st = JIM_STYLE(FACE_FADED);
    st.width = 22;
    jim_stroke(c, &p, &st);

    /* the scale: an arc, -20 to 0 thin, 0 to +3 thick; a tick at each mark, longer at the numbered ones */
    static const uint16_t marks_pos[] = { 4640, 14672, 20720, 26090, 32846, 36852, 41352, 46396, 52056, 58410, 65535 };
    static const uint8_t major[] = { 1, 1, 0, 1, 1, 0, 0, 1, 0, 0, 1 }; /* -20, -10, -5, -3, 0, +3 */
    const int a0 = vu_angle(marks_pos[0]), azero = vu_angle(marks_pos[7]), a3 = vu_angle(65536);
    jim_path_begin(&p, 0, 0);
    jim_arc(&p, PX, PY, R, a0, azero);
    for (unsigned i = 0; i < sizeof marks_pos / sizeof marks_pos[0]; i++) {
        int ax, ay, bx, by;
        const int a = vu_angle(marks_pos[i]);
        at_angle(PX, PY, R, a, &ax, &ay);
        at_angle(PX, PY, R - (major[i] ? 5 : 3) * JIM_SUB, a, &bx, &by);
        jim_move(&p, ax, ay);
        jim_line_to(&p, bx, by);
    }
    st.width = 18;
    jim_stroke(c, &p, &st);
    jim_path_begin(&p, 0, 0);
    jim_arc(&p, PX, PY, R - JIM_SUB, azero, a3);
    st.width = 40;
    jim_stroke(c, &p, &st);
    static const char *const labels[] = { "20", "10", "5", "3", "0", "3" };
    static const uint8_t label_marks[] = { 0, 1, 3, 4, 7, 10 };
    for (unsigned i = 0; i < sizeof labels / sizeof labels[0]; i++) {
        int lx, ly;
        at_angle(PX, PY, R + 7 * JIM_SUB, vu_angle(marks_pos[label_marks[i]]), &lx, &ly);
        const int w = jim_text_width(1, labels[i]);
        jim_text(c, lx / JIM_SUB - w / 2 + 1, ly / JIM_SUB - JIM_GLYPH_H / 2, 1, labels[i], JIM_GREY);
    }
    jim_text(c, x0 + 7, y1 - 11, 1, "vu", FACE_FADED);

    /* the needle, from the window's bottom edge to just past the scale */
    const int a = vu_angle(vu_position_q16(s->shown));
    const int up = -jim_sine_q15_at((jim_phase)a << 16); /* cos of its lean, Q15: 0.77 at the scale's ends */
    int ax, ay, bx, by;
    at_angle(PX, PY, (below + 1) * JIM_SUB * 32768 / (up > 16384 ? up : 16384), a, &ax, &ay);
    at_angle(PX, PY, R + 2 * JIM_SUB, a, &bx, &by);
    line(c, ax, ay, bx, by, FACE, 22, JIM_CAP_BUTT);
    char text[12];
    jim_decimal(text, s->shown * 10 / 65536); /* tenths of a dB */
    jim_ui_note("opto.reduction", text, x0, y0, x1 - x0, h);
}

/* The switch: a slot, the lever up (compress) or down (limit), the words beside it. */
static JIM_COLD void lever(const jim_canvas *c, int cx, int cy, int limit)
{
    jim_path p;
    jim_path_begin(&p, 0, 0);
    jim_rect_path(&p, (cx - 4) * JIM_SUB, (cy - 10) * JIM_SUB, 8 * JIM_SUB, 20 * JIM_SUB, 4 * JIM_SUB);
    jim_style st = JIM_STYLE(ORANGE_FADED);
    st.width = 22;
    jim_stroke(c, &p, &st);
    const int X = cx * JIM_SUB, Y = cy * JIM_SUB, end = Y + (limit ? 7 : -7) * JIM_SUB;
    line(c, X, Y, X, end, ORANGE, 30, JIM_CAP_ROUND);
    jim_path_begin(&p, 0, 0);
    jim_circle(&p, X, end, 3 * JIM_SUB);
    jim_fill_path(c, &p, ORANGE, 256);
    jim_text(c, cx - jim_text_width(1, "comp") / 2 + 1, cy - 21, 1, "comp", limit ? JIM_GREY : ORANGE);
    jim_text(c, cx - jim_text_width(1, "lim") / 2 + 1, cy + 14, 1, "lim", limit ? ORANGE : JIM_GREY);
    jim_ui_note("opto.switch", limit ? "limit" : "compress", cx - 12, cy - 21, 24, 42);
}

/* The panel, left to right as the encoders: the reduction's knob, the meter, the gain's knob, the switch. */
static JIM_COLD void visual(const void *state, const struct jim_canvas *canvas, int x0, int y0, int x1, int y1)
{
    const opto_state *s = state;
    const int w = x1 - x0, h = y1 - y0, cy = (y0 + y1) / 2;
    const int kr = h / 2 - 8 < 8 ? 8 : h / 2 - 8;
    knob(canvas, x0 + w * 30 / 308, cy, kr, s->values[JIM_OPTO_PARAM_REDUCTION], BLUE, BLUE_FADED);
    meter(canvas, s, x0 + w * 68 / 308, y0, x0 + w * 202 / 308, y1);
    knob(canvas, x0 + w * 238 / 308, cy, kr, s->values[JIM_OPTO_PARAM_GAIN], GREEN, GREEN_FADED);
    lever(canvas, x0 + w * 290 / 308, cy, s->limit);
}

static JIM_COLD int animating(const void *state)
{
    const opto_state *s = state;
    return s->shown > 300 || s->cell > 300; /* the needle moves while there is any reduction (0.005 dB) */
}

const jim_module jim_engine_opto = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .listed = { JIM_OPTO_PARAM_REDUCTION + 1u, JIM_OPTO_PARAM_GAIN + 1u, JIM_OPTO_PARAM_MIX + 1u },
    .kind = JIM_MODULE_EFFECT,
    .id = "org.jimos.opto",
    .name = "opto",
    .state_size = sizeof(opto_state),
    .state_align = _Alignof(opto_state),
    .params = {
        [JIM_OPTO_PARAM_REDUCTION] = { "reduction", 14000 }, /* the threshold at -17 dBFS */
        [JIM_OPTO_PARAM_GAIN] = { "gain", 3277 },            /* +3 dB */
        [JIM_OPTO_PARAM_MIX] = { "mix", Q15_MAX },
        [JIM_OPTO_PARAM_MODE] = { "mode", 0 },
        [JIM_OPTO_PARAM_TUBE] = { "tube", 8000 },
    },
    .choices = { [JIM_OPTO_PARAM_MODE] = mode_choices },
    .help = { "an optical leveller: smooth, slow to let go", "the needle shows the gain reduction",
              "mix below the top: parallel compression" },
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .animating = animating,
    .visual = visual,
    .show = show,
};
