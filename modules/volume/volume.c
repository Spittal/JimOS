/*
 * volume: a utility effect (E345; the owner: "Utility Effect for volume"). Per stereo frame:
 *
 *   s      (l >> 1) - (r >> 1)                  the side, halved so it never overflows
 *   l, r   l + k s, r - k s                     the width: k = width - 1, from -1 (0 %: mono, l = r = the mid)
 *                                               through 0 (100 %: as it came) to +1 (200 %: the side doubled)
 *   out    l g_l, r g_r                         the gain, the balance and the polarity in one signed factor each
 *
 * The gain runs from -inf (0 on the page's grid) through -60 dB (1) to 0 dB (76: 0.8 dB a step) and +12 dB (100:
 * 0.5 dB a step), turned into a factor with jim_curve_exp2_q16 (within 0.02 %) when it changes, never per sample.
 * The balance is linear: right of centre the left falls to nothing, and left of it the right; at the centre both are
 * as they came. Polarity (shift + orange) flips a channel's factor, or both.
 *
 * Every factor (the two gains and k) glides to its new value one sample at a time, 1/128 of the way (about 3 ms), so
 * no turn zippers or clicks; a polarity flip passes through silence over those 3 ms. As it starts (0 dB, centre,
 * 100 %, no flip) and whenever it is back there, the sound passes bit for bit: a factor of exactly unity isn't
 * multiplied, in the gliding loop as in the settled ones, so the output is the same whatever the host's block size.
 *
 * Fixed point (jim/dsp/fixed.h): factors are a quarter of the gain in Q31 (+12 dB is 3.98, a quarter 0.995), each
 * product q31_mul_q31 then doubled twice with saturation. No 64-bit arithmetic, no floating point, no division on
 * the audio path. Its page is the UI kit's blocks under a picture (visual): the two channels as bars on a stage, as
 * far apart as the width, their faded height the gain and their bright one the sound's level.
 */
#include "jim/engines/volume.h"

#include "jim/dsp/curve.h"
#include "jim/dsp/fixed.h"
#include "jim/gfx.h"
#include "jim/path.h"
#include "jim/ui.h"

#include <stddef.h>

#define SMOOTH_SHIFT 7            /* the glide: 1/128 of the way each sample, a time constant of 2.9 ms */
#define UNITY ((q31)(1 << 29))    /* a factor of 1: the gain's quarter in Q31 */
#define GRID 10000                /* a parameter on the page's grid of 0-100, in hundredths of a step */
#define CENTRE (GRID / 2)
#define LEVEL_SHIFT 13            /* the picture's level follows the sound over 8192 samples, 0.19 s */

typedef struct factors {
    q31 left, right; /* a quarter of each channel's gain, signed (a flipped channel's is negative) */
    q31 width;       /* k: -1 (mono) .. 0 (as it came) .. +1 (the side doubled) */
} factors;

typedef struct volume_state {
    factors now, target;
    q31 level[2];         /* each channel's output level, smoothed, for the picture */
    int16_t gain;         /* the parameters on the grid (0..GRID) */
    int16_t balance;
    int16_t width;
    int16_t invert;       /* VOLUME_INVERT_* */
} volume_state;

/* A parameter's value (0..Q15_MAX) on the page's grid, in hundredths of a step, rounded. */
static int16_t on_grid(q15 v)
{
    const int32_t c = v < 0 ? 0 : v;
    return (int16_t)((c * GRID + Q15_MAX / 2) / Q15_MAX);
}

/* The gain in hundredths of a dB from its place on the grid; 0 at the grid's bottom is -inf (returns 1: off). */
static int gain_hundredths(int32_t g, int32_t *hundredths)
{
    if (g < 50) {
        return 1;
    }
    *hundredths = g < 100 ? -6000 : g <= 7600 ? -6000 + (g - 100) * 4 / 5 : (g - 7600) / 2;
    return 0;
}

/* A quarter of 10^(dB / 20) in Q31: 2^(dB / 6.0206), with log2 in Q16 as hundredths x 108.84 (6966 / 64; within
 * 0.01 %), offset by 2^10 so jim_curve_exp2_q16 sees 2^(x / 65536) x 65536 = gain x 2^26 for x < 2^20. */
static q31 quarter_gain(int32_t hundredths)
{
    if (hundredths == 0) {
        return UNITY; /* exactly: the sound passes as it came */
    }
    const uint32_t x = (uint32_t)(((hundredths * 6966) >> 6) + (10 << 16));
    const uint32_t g = jim_curve_exp2_q16(x); /* gain x 2^26: under 2^28 to +12.04 dB */
    return g >= (1u << 28) ? Q31_MAX : (q31)(g << 3);
}

/* The factors the glides head for, from the parameters. */
static void retarget(volume_state *s)
{
    int32_t hundredths = 0;
    const q31 base = gain_hundredths(s->gain, &hundredths) ? 0 : quarter_gain(hundredths);
    q31 left = base, right = base;
    if (s->balance > CENTRE) {
        left = q31_mul_q15(base, (q15)((GRID - s->balance) * Q15_MAX / CENTRE)); /* to nothing at the right */
    } else if (s->balance < CENTRE) {
        right = q31_mul_q15(base, (q15)(s->balance * Q15_MAX / CENTRE));
    }
    s->target.left = s->invert == VOLUME_INVERT_LEFT || s->invert == VOLUME_INVERT_BOTH ? -left : left;
    s->target.right = s->invert == VOLUME_INVERT_RIGHT || s->invert == VOLUME_INVERT_BOTH ? -right : right;
    /* (width - 100 %) / 100 % in Q31: the grid's 5000 hundredths either side of the centre, 429496 x 2^-31 each */
    s->target.width = s->width <= 0 ? Q31_MIN : s->width >= GRID ? Q31_MAX : (q31)((s->width - CENTRE) * 429496);
}

static void set_param(volume_state *s, uint8_t index, q15 value)
{
    switch (index) {
    case VOLUME_PARAM_GAIN: s->gain = on_grid(value); break;
    case VOLUME_PARAM_BALANCE: s->balance = on_grid(value); break;
    case VOLUME_PARAM_WIDTH: s->width = on_grid(value); break;
    case VOLUME_PARAM_INVERT: {
        const int32_t choice = ((value < 0 ? 0 : value) * 3 + Q15_MAX / 2) / Q15_MAX; /* one of four */
        s->invert = (int16_t)(choice > VOLUME_INVERT_BOTH ? VOLUME_INVERT_BOTH : choice);
        break;
    }
    default: return;
    }
    retarget(s);
}

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    (void)config;
    volume_state *s = state;
    for (uint8_t p = 0; p < JIM_PARAM_COUNT; p++) {
        set_param(s, p, jim_engine_volume.params[p].initial);
    }
    s->now = s->target; /* start at the initial values, not gliding up from silence */
}

static void handle_event(void *state, const jim_event *event)
{
    if (event->type == JIM_EVENT_PARAM) {
        set_param(state, event->param, event->value);
    }
}

/* One step of a glide, signed: 1/128 of the way, then onto the target once the step rounds to nothing. */
JIM_INLINE q31 glide(q31 value, q31 target)
{
    const q31 step = ((target >> 1) - (value >> 1)) >> (SMOOTH_SHIFT - 1);
    return step == 0 || step == -1 ? target : value + step;
}

/* x times a factor (a quarter of the gain), saturated; unity passes x as it came. */
JIM_INLINE q31 gained(q31 x, q31 factor)
{
    if (factor == UNITY) {
        return x;
    }
    const q31 y = q31_mul_q31(x, factor);
    const q31 twice = q31_add_sat(y, y);
    return q31_add_sat(twice, twice);
}

/* |x| for the meter, one below for negatives (so Q31_MIN fits). */
JIM_INLINE q31 magnitude(q31 x)
{
    return x ^ (x >> 31);
}

/* The picture's level: a block's peak, followed over LEVEL_SHIFT's time (the picture only, not the sound). */
static void follow(q31 *level, q31 peak, uint32_t frames)
{
    const int32_t f = frames > 4096u ? 4096 : (int32_t)frames;
    const q31 next = *level + ((peak - *level) >> LEVEL_SHIFT) * f;
    *level = next < 0 ? 0 : next;
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *out_left, q31 *out_right,
                    uint32_t frames)
{
    volume_state *s = state;
    /* No input (an empty slot): silence through the same path (in place is allowed: each frame read, then written). */
    if (in_left == NULL) {
        for (uint32_t n = 0; n < frames; n++) {
            out_left[n] = 0;
        }
        in_left = out_left;
    }
    if (in_right == NULL) {
        for (uint32_t n = 0; n < frames; n++) {
            out_right[n] = 0;
        }
        in_right = out_right;
    }
    factors now = s->now;
    const factors to = s->target;
    q31 peak_l = 0, peak_r = 0;
    if (now.left == to.left && now.right == to.right && now.width == to.width) {
        const q31 gl = to.left, gr = to.right, k = to.width;
        if (k == 0) { /* the width as it came: no side to scale */
            for (uint32_t n = 0; n < frames; n++) {
                const q31 l = gained(in_left[n], gl), r = gained(in_right[n], gr);
                out_left[n] = l;
                out_right[n] = r;
                const q31 ml = magnitude(l), mr = magnitude(r);
                peak_l = ml > peak_l ? ml : peak_l;
                peak_r = mr > peak_r ? mr : peak_r;
            }
        } else {
            for (uint32_t n = 0; n < frames; n++) {
                const q31 l = in_left[n], r = in_right[n];
                const q31 side = q31_mul_q31((l >> 1) - (r >> 1), k);
                const q31 yl = gained(q31_add_sat(l, side), gl), yr = gained(q31_sub_sat(r, side), gr);
                out_left[n] = yl;
                out_right[n] = yr;
                const q31 ml = magnitude(yl), mr = magnitude(yr);
                peak_l = ml > peak_l ? ml : peak_l;
                peak_r = mr > peak_r ? mr : peak_r;
            }
        }
    } else {
        for (uint32_t n = 0; n < frames; n++) {
            now.left = glide(now.left, to.left);
            now.right = glide(now.right, to.right);
            now.width = glide(now.width, to.width);
            const q31 l = in_left[n], r = in_right[n];
            const q31 side = q31_mul_q31((l >> 1) - (r >> 1), now.width); /* 0 when k is: exactly as it came */
            const q31 yl = gained(q31_add_sat(l, side), now.left), yr = gained(q31_sub_sat(r, side), now.right);
            out_left[n] = yl;
            out_right[n] = yr;
            const q31 ml = magnitude(yl), mr = magnitude(yr);
            peak_l = ml > peak_l ? ml : peak_l;
            peak_r = mr > peak_r ? mr : peak_r;
        }
        s->now = now;
    }
    follow(&s->level[0], peak_l, frames);
    follow(&s->level[1], peak_r, frames);
}

/* ---- The page: the kit's blocks, a picture above them (docs/drawing.md). ---- */

/* An amplitude (Q31, above 0) in tenths of a dB of full scale: 6.02 dB an octave, linear within it (a picture's
 * accuracy, within 0.5 dB). */
static JIM_COLD int32_t tenths_of_db(q31 a)
{
    if (a <= 0) {
        return -1000;
    }
    int e = 30;
    while (e > 0 && (a >> e) == 0) {
        e--;
    }
    const int32_t fraction = e >= 8 ? (a >> (e - 8)) & 255 : (a << (8 - e)) & 255;
    const int32_t log2_q8 = (e - 31) * 256 + fraction;
    return log2_q8 * 6021 / 25600; /* 60.21 tenths an octave */
}

/* Tenths of a dB as the blocks write them: "+12db", "-2.4db", "0db". */
static JIM_COLD void db_text(char *text, uint32_t max, int32_t tenths)
{
    char n[12];
    jim_str_copy(text, (int)max, tenths > 0 ? "+" : tenths < 0 ? "-" : "");
    const int32_t a = tenths < 0 ? -tenths : tenths;
    jim_decimal(n, a / 10);
    jim_str_append(text, (int)max, n);
    if (a % 10 != 0) {
        jim_str_append(text, (int)max, ".");
        jim_decimal(n, a % 10);
        jim_str_append(text, (int)max, n);
    }
    jim_str_append(text, (int)max, "db");
}

/* The gain in decibels ("-inf" at the bottom), the balance ("centre", "left 40", "right 100"), the width ("mono",
 * "150%"); the polarity's choice the host's way. Each gauge where the grid stands. */
static JIM_COLD int show(const void *state, uint32_t param, char *text, uint32_t max)
{
    const volume_state *s = state;
    char n[12];
    if (max < 12u) {
        return -2;
    }
    switch (param) {
    case VOLUME_PARAM_GAIN: {
        int32_t hundredths = 0;
        if (gain_hundredths(s->gain, &hundredths)) {
            jim_str_copy(text, (int)max, "-inf");
        } else {
            db_text(text, max, (hundredths + (hundredths < 0 ? -5 : 5)) / 10);
        }
        return s->gain / 10;
    }
    case VOLUME_PARAM_BALANCE:
        if (s->balance == CENTRE) {
            jim_str_copy(text, (int)max, "centre");
        } else {
            jim_str_copy(text, (int)max, s->balance < CENTRE ? "left " : "right ");
            jim_decimal(n, (s->balance < CENTRE ? CENTRE - s->balance : s->balance - CENTRE) / 50);
            jim_str_append(text, (int)max, n);
        }
        return s->balance / 10;
    case VOLUME_PARAM_WIDTH:
        if (s->width == 0) {
            jim_str_copy(text, (int)max, "mono");
        } else {
            jim_decimal(text, s->width / 50);
            jim_str_append(text, (int)max, "%");
        }
        return s->width / 10;
    default: return -2;
    }
}

/* The encoders' colours as lines on black, and their faded tints (docs/drawing.md, style 3 and 4). */
#define BLUE JIM_RGB(0x5b, 0x8d, 0xff)
#define BLUE_FADED JIM_RGB(0x22, 0x35, 0x60)
#define GREEN JIM_RGB(0x1f, 0xe3, 0x9a)
#define WHITE JIM_RGB(0xee, 0xee, 0xee)
#define WHITE_FADED JIM_RGB(0x59, 0x59, 0x59)
#define ORANGE JIM_RGB(0xff, 0xa6, 0x00)
#define ORANGE_FADED JIM_RGB(0x60, 0x3e, 0x00)
#define BAR_W 10
#define SCALE_LOW (-600) /* the bars' scale: -60 dB at the stage to +12 dB at the top, in tenths */
#define SCALE_SPAN 720

/* A height on the bars' scale, 0..reach pixels. */
static JIM_COLD int height_of(int32_t tenths, int reach)
{
    const int32_t h = (tenths - SCALE_LOW) * reach / SCALE_SPAN;
    return h < 0 ? 0 : h > reach ? reach : (int)h;
}

/* One channel's bar at x, up from the stage: its gain faded behind, its sound bright in front; blue, or orange when its
 * polarity is flipped. */
static JIM_COLD void bar(const jim_canvas *c, int x, int base, int reach, q31 factor, q31 level)
{
    const int flipped = factor < 0;
    const q31 gain = flipped ? (factor == Q31_MIN ? Q31_MAX : -factor) : factor;
    const int set = gain > 0 ? height_of(tenths_of_db(gain) + 120, reach) : 0; /* the quarter: +12.04 dB */
    const int heard = height_of(tenths_of_db(level), reach);
    const int x0 = x - BAR_W / 2, x1 = x0 + BAR_W;
    jim_fill(c, x0, base - set, x1, base, flipped ? ORANGE_FADED : BLUE_FADED);
    jim_fill(c, x0, base - heard, x1, base, flipped ? ORANGE : BLUE);
}

/* The level a note records: "-12db", or "silent" below the bars' scale. */
static JIM_COLD void level_note(const char *name, q31 level, int x, int y)
{
    char text[16];
    const int32_t tenths = tenths_of_db(level);
    if (tenths <= SCALE_LOW) {
        jim_str_copy(text, sizeof text, "silent");
    } else {
        db_text(text, sizeof text, (tenths - 5) / 10 * 10);
    }
    jim_ui_note(name, text, x, y, BAR_W, 1);
}

/*
 * The stage: a faded white line across, the stereo image on it in white as wide as the width (a dot at mono), a green
 * ring where the balance stands, and a bar a channel standing on the image's ends (blue: the gain faded, the sound
 * bright; a flipped channel's in orange). A faint line marks full scale (0 dB). Records "volume.left"
 * and "volume.right": each channel's level.
 */
static JIM_COLD void visual(const void *state, const struct jim_canvas *canvas, int x0, int y0, int x1, int y1)
{
    const volume_state *s = state;
    const jim_canvas *c = canvas;
    const int base = y1 - 7, reach = base - y0 - 4;
    const int cx = (x0 + x1) / 2, half = (x1 - x0) / 2 - 16;
    const int span = BAR_W / 2 + 2 + (half - BAR_W / 2 - 2) * s->width / GRID; /* 0 %: the bars side by side */
    const int full = height_of(0, reach);

    jim_fill(c, x0 + 8, base, x1 - 8, base + 1, WHITE_FADED);
    jim_fill(c, x0 + 8, base - full, x1 - 8, base - full + 1, JIM_UI_LINE);

    jim_path p;
    jim_style line = JIM_STYLE(WHITE);
    line.width = 30; /* a part's outline, 1.9 px */
    jim_path_begin(&p, NULL, 0);
    if (s->width > 0) {
        jim_move(&p, (cx - span) * JIM_SUB, base * JIM_SUB + JIM_SUB / 2);
        jim_line_to(&p, (cx + span) * JIM_SUB, base * JIM_SUB + JIM_SUB / 2);
    } else {
        jim_circle(&p, cx * JIM_SUB, base * JIM_SUB + JIM_SUB / 2, 2 * JIM_SUB);
    }
    jim_stroke(c, &p, &line);

    bar(c, cx - span, base, reach, s->target.left, s->level[0]);
    bar(c, cx + span, base, reach, s->target.right, s->level[1]);

    const int at = cx + (s->balance - CENTRE) * half / CENTRE;
    jim_style ring = JIM_STYLE(GREEN);
    ring.width = 22;
    jim_path_begin(&p, NULL, 0);
    jim_circle(&p, at * JIM_SUB, base * JIM_SUB + JIM_SUB / 2, 4 * JIM_SUB);
    jim_stroke(c, &p, &ring);

    level_note("volume.left", s->level[0], cx - span, base);
    level_note("volume.right", s->level[1], cx + span, base);
}

/* While there is sound to show (above -60 dB), or a level still falling. */
static JIM_COLD int animating(const void *state)
{
    const volume_state *s = state;
    return s->level[0] > (1 << 21) || s->level[1] > (1 << 21);
}

static const char *const invert_choices[] = { "off", "left", "right", "both", NULL };

const jim_module jim_engine_volume = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_EFFECT,
    .listed = { VOLUME_PARAM_GAIN + 1u, VOLUME_PARAM_BALANCE + 1u, VOLUME_PARAM_WIDTH + 1u },
    .id = "org.jimos.volume",
    .name = "volume",
    .state_size = sizeof(volume_state),
    .state_align = _Alignof(volume_state),
    .params = {
        [VOLUME_PARAM_GAIN] = { "gain", VOLUME_GAIN_UNITY },
        [VOLUME_PARAM_BALANCE] = { "balance", 16384 },
        [VOLUME_PARAM_WIDTH] = { "width", 16384 },
        [VOLUME_PARAM_INVERT] = { "invert", 0 },
    },
    .choices = { [VOLUME_PARAM_INVERT] = invert_choices },
    .help = { "0db, centre, 100%: the sound as it came", "width 0% is mono, 200% the sides doubled" },
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .animating = animating,
    .visual = visual,
    .show = show,
};
