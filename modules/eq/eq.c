/*
 * EQ: six fixed bands, a dry/wet mix and a spectrum analyser (M4.3's second effect; E96, E97).
 *
 *   band   kind         centre                            Q
 *   1      low shelf    100 Hz                            0.71
 *   2-5    bells        250 Hz, 700 Hz, 2 kHz, 5 kHz      1
 *   6      high shelf   10 kHz                            0.71
 *
 * Analog-matched (E97). Each band is a state-variable filter in Simper's trapezoidal form (jim_svf_step_g) whose
 * coefficients come from gen_coefs.py: the analog prototype (the RBJ cookbook's shelves and bell) at each whole dB
 * from -12 to +12, with its poles mapped exactly (z = e^(sT)) and its numerator fitted to the analog magnitude over
 * the whole band (Vicanek's matched design, least squares). So a band's curve follows the analog one up to Nyquist
 * instead of cramping towards it: within 0.3 dB everywhere from 20 Hz to 20 kHz, where the plain design (E96) was
 * 1.1 dB off at 5 kHz and 1.6 dB at 10 kHz. Between whole dB the coefficients are interpolated.
 *
 * A band's output is its input plus a correction (m0 - 1) v0 + m1 v1 + m2 v2 (v0 the input, v1 the band-pass, v2 the
 * low-pass), exactly 0 at 0 dB: a band in the middle passes its input bit for bit, and is skipped.
 *
 * Control rate. The gains glide on a 16-frame tick on the absolute frame count (time constant 128 frames); a band
 * whose gain moved gets its coefficients from the table (no division). Flat bands are skipped and their filters
 * cleared, decided at a tick: the output never depends on the host's block size, and a flat EQ copies its input.
 *
 * The signal runs band by band through a buffer of at most one tick, so each band's loop keeps its values in
 * registers. The filters run at a quarter of full scale; the signal between bands is full scale and saturates there.
 * Fixed point: Q31 signals, Q28 mixes, every product q31_mul_q31 (its Blackfin fast path: E94).
 *
 * The analyser (E97; ABI 3's idle). process() writes the output (mono) into a ring in the module's bulk memory;
 * idle(), from the main loop before each frame, windows the last 1024 samples, runs jim/dsp/fft.h's real FFT and
 * keeps a level per display column that rises at once and falls 1.5 dB a frame. The EQ's own curve comes from the same
 * FFT: an impulse through copies of the live bands (and the mix), transformed, so the picture is exactly what the
 * audio gets. It is recomputed only when a band or the mix moved. draw() only paints what idle() left.
 */
#include "jim/engines/eq.h"

#include <stddef.h>

#include "coefs.h"
#include "jim/dsp/fft.h"
#include "jim/dsp/svf.h"
#include "jim/gfx.h"
#include "jim/ui.h"

/* coefs.h (private, beside the generated tables) and the public header count the same bands and columns. */
_Static_assert(EQ_BANDS == JIM_EQ_BANDS && EQ_COLUMNS == JIM_EQ_COLUMNS, "coefs.h and eq.h disagree");

#define TICK 16u           /* frames between control updates */
#define GLIDE_SHIFT 3      /* 1/8 of the way each tick: a time constant of 128 frames */
#define FILTER_SHIFT 2     /* the filters' input: a quarter of full scale */
#define CORRECTION_SHIFT 5 /* (v/4 * m/8) back to full scale: times 32 */

/* A band's position: dB above -12, in 1/32768 dB (0..24 << 15); flat is 12 << 15. */
#define POSITION_FLAT (12 << 15)
#define FLAT_SNAP 164 /* half a screen step (Q15_MAX / 200) */

/* The analyser. */
#define RING (1u << EQ_SPECTRUM_BITS)
#define RESPONSE (1u << EQ_RESPONSE_BITS)
#define DB16(db) ((int16_t)((db) * 16)) /* levels are kept in 1/16 dB */
#define SPECTRUM_FLOOR DB16(-96)
#define SPECTRUM_FALL DB16(1.5)  /* per frame */
#define TOP_FALL DB16(0.25)      /* E106: the screen's top easing down, per frame */
#define SCALE_RANGE DB16(30)     /* the curve's scale, +-15 dB over the graph; the spectrum's too (one scale) */
#define HANN_GAIN_Q8 1541        /* +6.02 dB: the Hann window's coherent gain of 1/2, in 1/256 dB */
#define IMPULSE 0x08000000       /* 1/16: the response's test impulse */
#define IMPULSE_GAIN_Q8 21578    /* 20 log10(0.5 N / (1/16)) for N = 2048: |X| back to |H|, in 1/256 dB */

/* The parameter of each band: bands 1-3 on the encoders, 4-6 on shift + the encoders. */
static const uint8_t band_param[JIM_EQ_BANDS] = {
    JIM_EQ_PARAM_LOW, JIM_EQ_PARAM_250, JIM_EQ_PARAM_700, JIM_EQ_PARAM_2K, JIM_EQ_PARAM_5K, JIM_EQ_PARAM_HIGH,
};
static const char *const band_label[JIM_EQ_BANDS] = { "100", "250", "700", "2k", "5k", "10k" };

typedef struct band_state {
    int32_t position, target; /* gliding */
    eq_coefs c;
    q31 ic1[2], ic2[2]; /* the filter, per channel (left, right) */
} band_state;

typedef struct eq_state {
    band_state bands[JIM_EQ_BANDS];
    q31 mix, mix_target; /* Q15 << 16, gliding with the bands */
    uint32_t frame;      /* frames processed: the tick grid */
    uint32_t active;     /* bands not flat, as of the last tick */

    /* The analyser: written by process() (ring, ring_pos, peak), the rest by idle(); draw() reads. */
    q31 *ring;                       /* RING mono samples in bulk memory, or null: no analyser */
    q31 *scratch;                    /* RESPONSE samples in bulk memory: the FFTs' buffer */
    uint32_t ring_pos;               /* samples written */
    q31 peak;                        /* the last block's largest output sample */
    int16_t spectrum[EQ_COLUMNS];    /* dBFS of a sine, 1/16 dB */
    int16_t display_top;             /* E106: the spectrum's top on screen (1/16 dB): follows the loudest column */
    int16_t response[EQ_COLUMNS];    /* the EQ's gain, 1/16 dB */
    int32_t drawn_positions[JIM_EQ_BANDS]; /* what the response was computed for */
    q31 drawn_mix;
    uint8_t response_valid;
} eq_state;

/* A band's coefficients at a position (0..24 << 15), interpolated between whole dB. */
static eq_coefs design(uint32_t band, int32_t position)
{
    uint32_t index = (uint32_t)position >> 15;
    if (index >= EQ_STEPS - 1u) {
        return eq_coef_table[band][EQ_STEPS - 1u];
    }
    const eq_coefs *lo = &eq_coef_table[band][index], *hi = lo + 1;
    const q31 f = (position & 0x7FFF) << 16;
    return (eq_coefs){
        lo->a1 + q31_mul_q31(hi->a1 - lo->a1, f), lo->a2 + q31_mul_q31(hi->a2 - lo->a2, f),
        lo->g_half + q31_mul_q31(hi->g_half - lo->g_half, f), lo->m0 + q31_mul_q31(hi->m0 - lo->m0, f),
        lo->m1 + q31_mul_q31(hi->m1 - lo->m1, f), lo->m2 + q31_mul_q31(hi->m2 - lo->m2, f),
    };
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
            /* POSITION_FLAT at JIM_EQ_FLAT, and within half a screen step of it (0.12 dB): the core's values go
             * through the screen's 0..100, so a flat band comes back as 16383; it must still cost nothing (E145) */
            const int32_t off = (int32_t)value - JIM_EQ_FLAT;
            s->bands[b].target = off > -FLAT_SNAP && off < FLAT_SNAP ? POSITION_FLAT : (int32_t)value * 24;
        }
    }
}

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    eq_state *s = state;
    for (uint8_t p = 0; p < JIM_PARAM_COUNT; p++) {
        if (jim_engine_eq.params[p].name != NULL) {
            set_param(s, p, jim_engine_eq.params[p].initial);
        }
    }
    for (uint32_t b = 0; b < JIM_EQ_BANDS; b++) {
        s->bands[b].position = s->bands[b].target;
        s->bands[b].c = design(b, s->bands[b].position);
    }
    s->mix = s->mix_target;
    /* active is set by the first tick, at frame 0. */
    if (config->bulk != NULL && config->bulk_bytes >= (RING + RESPONSE) * sizeof(q31)) {
        s->ring = config->bulk;
        s->scratch = s->ring + RING;
        if (config->idle_scratch != NULL && config->idle_scratch_bytes >= RESPONSE * sizeof(q31) &&
            ((uintptr_t)config->idle_scratch & 3u) == 0) {
            s->scratch = config->idle_scratch; /* E101: the FFTs in fast memory: in bulk (SDRAM) they shifted the
                                                * unit's picture; only idle() uses it */
        }
    }
    for (uint32_t c = 0; c < EQ_COLUMNS; c++) {
        s->spectrum[c] = SPECTRUM_FLOOR;
        s->display_top = SPECTRUM_FLOOR + SCALE_RANGE;
    }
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
    s->active = 0;
    for (uint32_t b = 0; b < JIM_EQ_BANDS; b++) {
        band_state *band = &s->bands[b];
        int32_t position = glide(band->position, band->target);
        if (position != band->position) {
            band->position = position;
            band->c = design(b, position);
        }
        if (position == POSITION_FLAT) {
            band->ic1[0] = band->ic1[1] = band->ic2[0] = band->ic2[1] = 0;
        }
        s->active += position != POSITION_FLAT;
    }
    s->mix = glide(s->mix, s->mix_target);
}

/* The correction terms a band computes (gen_coefs.py's TERMS: the others are zero in its table). */
enum { TERMS_V1 = 1, TERMS_V1_V2 = 2, TERMS_ALL = 3 };
static const uint8_t band_terms[JIM_EQ_BANDS] = { TERMS_V1_V2, TERMS_V1, TERMS_ALL, TERMS_ALL, TERMS_ALL, TERMS_ALL };

/* One band over a buffer of one channel, in place; ic1, ic2 its filter's state. `terms` is a constant at each call
 * (run_band below), so each loop is compiled with only its products. */
JIM_INLINE void run_band_terms(const eq_coefs *c, q31 *ic1_p, q31 *ic2_p, q31 *buffer, uint32_t frames, int terms)
{
    const q31 a1 = c->a1, a2 = c->a2, g_half = c->g_half, m0 = c->m0, m1 = c->m1, m2 = c->m2;
    const q31 high = Q31_MAX >> CORRECTION_SHIFT, low = -high - 1;
    jim_svf f = { *ic1_p, *ic2_p };
    for (uint32_t n = 0; n < frames; n++) {
        q31 y = buffer[n];
        q31 v0 = y >> FILTER_SHIFT;
        const jim_svf_out v = jim_svf_step_g(&f, a1, a2, g_half, v0); /* the three-product step: the table has g */
        q31 correction = q31_mul_q31(v.band, m1);
        if (terms >= TERMS_V1_V2) {
            correction = q31_add_sat(correction, q31_mul_q31(v.low, m2));
        }
        if (terms == TERMS_ALL) {
            correction = q31_add_sat(correction, q31_mul_q31(v0, m0));
        }
        correction = correction > high ? high : correction;
        correction = correction < low ? low : correction;
        buffer[n] = q31_add_sat(y, (q31)((uint32_t)correction << CORRECTION_SHIFT));
    }
    *ic1_p = f.ic1;
    *ic2_p = f.ic2;
}

static void run_band(uint32_t band, const eq_coefs *c, q31 *ic1, q31 *ic2, q31 *buffer, uint32_t frames)
{
    switch (band_terms[band]) {
    case TERMS_V1: run_band_terms(c, ic1, ic2, buffer, frames, TERMS_V1); break;
    case TERMS_V1_V2: run_band_terms(c, ic1, ic2, buffer, frames, TERMS_V1_V2); break;
    default: run_band_terms(c, ic1, ic2, buffer, frames, TERMS_ALL); break;
    }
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
        if (band->position != POSITION_FLAT) {
            run_band(b, &band->c, &band->ic1[ch], &band->ic2[ch], buffer, frames);
        }
    }
    /* Reads in[n] before writing out[n]: in place is allowed (ADR 0007). */
    const q31 mix = s->mix;
    for (uint32_t n = 0; n < frames; n++) {
        out[n] = q31_crossfade(in != NULL ? in[n] : 0, buffer[n], mix);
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
    if (s->ring != NULL) { /* the analyser's input: what comes out, mono */
        q31 peak = 0;
        uint32_t pos = s->ring_pos;
        for (uint32_t n = 0; n < frames; n++) {
            q31 m = (out_left[n] >> 1) + (out_right[n] >> 1);
            s->ring[pos++ & (RING - 1u)] = m;
            m = m < 0 ? -m : m;
            peak = m > peak ? m : peak;
        }
        s->ring_pos = pos; /* last: idle() reads behind it */
        s->peak = peak;
    }
}

/* ---- The analyser (main loop). ---- */

/* E99: the analyser and the screen run from the main loop: JIM_COLD, in SDRAM on the unit (L1 code is for audio). */
static JIM_COLD void analyse_spectrum(eq_state *s)
{
    q31 *x = s->scratch;
    const uint32_t end = s->ring_pos; /* the newest RING samples, oldest first */
    for (uint32_t n = 0; n < RING; n++) {
        x[n] = s->ring[(end + n) & (RING - 1u)];
    }
    jim_fft_hann(x, EQ_SPECTRUM_BITS);
    jim_fft_real((jim_complex *)x, EQ_SPECTRUM_BITS);
    const jim_complex *bins = (const jim_complex *)x;
    for (uint32_t c = 0; c < EQ_COLUMNS; c++) {
        int32_t level = JIM_FFT_DB_FLOOR;
        for (uint32_t k = eq_column_first[c]; k <= eq_column_last[c]; k++) {
            int32_t db = jim_fft_db(bins[k]);
            level = db > level ? db : level;
        }
        int32_t now = (level + HANN_GAIN_Q8) / 16; /* 1/256 dB to 1/16 */
        now = now < SPECTRUM_FLOOR ? SPECTRUM_FLOOR : now;
        int32_t fallen = s->spectrum[c] - SPECTRUM_FALL;
        s->spectrum[c] = (int16_t)(now > fallen ? now : fallen);
    }
    /* E106 (the owner: the bars should move, and show): the screen's top follows the loudest column, 3 dB above it,
     * up at once and down slowly (TOP_FALL a frame), never under the floor's first SCALE_RANGE. So any level of sound
     * fills the graph, and a band moves the bars as far as the curve (one scale). */
    int32_t loudest = SPECTRUM_FLOOR;
    for (uint32_t c = 0; c < EQ_COLUMNS; c++) {
        loudest = s->spectrum[c] > loudest ? s->spectrum[c] : loudest;
    }
    int32_t top = loudest + DB16(3);
    top = top > DB16(0) ? DB16(0) : top < SPECTRUM_FLOOR + SCALE_RANGE ? SPECTRUM_FLOOR + SCALE_RANGE : top;
    const int32_t eased = s->display_top - TOP_FALL;
    s->display_top = (int16_t)(top > eased ? top : eased);
}

static JIM_COLD int response_current(const eq_state *s)
{
    if (!s->response_valid || s->drawn_mix != s->mix) {
        return 0;
    }
    for (uint32_t b = 0; b < JIM_EQ_BANDS; b++) {
        if (s->drawn_positions[b] != s->bands[b].position) {
            return 0;
        }
    }
    return 1;
}

/* The EQ's gain per column: an impulse through copies of the live bands and the mix, transformed. */
static JIM_COLD void analyse_response(eq_state *s)
{
    q31 *x = s->scratch;
    for (uint32_t n = 0; n < RESPONSE; n++) {
        x[n] = n == 0 ? IMPULSE : 0;
    }
    for (uint32_t b = 0; b < JIM_EQ_BANDS; b++) {
        const band_state *band = &s->bands[b];
        s->drawn_positions[b] = band->position;
        if (band->position != POSITION_FLAT) {
            const eq_coefs c = band->c; /* a copy: process() may redesign the band meanwhile */
            q31 ic1 = 0, ic2 = 0;
            run_band(b, &c, &ic1, &ic2, x, RESPONSE);
        }
    }
    s->drawn_mix = s->mix;
    x[0] = q31_crossfade(IMPULSE, x[0], s->mix);
    for (uint32_t n = 1; n < RESPONSE; n++) {
        x[n] = q31_crossfade(0, x[n], s->mix);
    }
    jim_fft_real((jim_complex *)x, EQ_RESPONSE_BITS);
    const jim_complex *bins = (const jim_complex *)x;
    for (uint32_t c = 0; c < EQ_COLUMNS; c++) {
        /* Between the two bins either side of the column's centre, in dB. */
        uint32_t k = eq_column_centre[c] >> 8, f = eq_column_centre[c] & 0xFFu;
        int32_t lo = jim_fft_db(k == 0 ? (jim_complex){ bins[0].re, 0 } : bins[k]);
        int32_t hi = jim_fft_db(bins[k + 1u]);
        int32_t db = lo + (int32_t)(((hi - lo) * (int32_t)f) / 256) + IMPULSE_GAIN_Q8;
        s->response[c] = (int16_t)(db / 16);
    }
    s->response_valid = 1;
}

static JIM_COLD void idle(void *state)
{
    eq_state *s = state;
    if (s->ring == NULL) {
        return;
    }
    analyse_spectrum(s);
    if (!response_current(s)) {
        analyse_response(s);
    }
}

static JIM_COLD int animating(const void *state)
{
    const eq_state *s = state;
    if (s->ring == NULL) {
        return 0;
    }
    if (s->peak > 0x00008000 || !response_current(s)) { /* sound (above -96 dB), or a curve to redraw */
        return 1;
    }
    for (uint32_t c = 0; c < EQ_COLUMNS; c++) {
        if (s->spectrum[c] > SPECTRUM_FLOOR) {
            return 1; /* still falling */
        }
    }
    return 0;
}

int32_t jim_eq_spectrum(const void *state, unsigned column)
{
    const eq_state *s = state;
    return column < EQ_COLUMNS ? s->spectrum[column] : SPECTRUM_FLOOR;
}

int32_t jim_eq_response(const void *state, unsigned column)
{
    const eq_state *s = state;
    return column < EQ_COLUMNS && s->response_valid ? s->response[column] : 0;
}

/* ---- The screen. ---- */

/* E104, E106 (the owner): the spectrum and the curve share one scale, the curve's own (+-15 dB over the graph's
 * height), so a band cut 12 dB moves the bars under it as far as the curve. The spectrum's top follows the sound
 * (display_top), so the 30 dB shown are the 30 dB that matter. */
#define CURVE_RANGE (SCALE_RANGE / 2)

/* "+3.5 dB" from a band's target position (flat at POSITION_FLAT, 1/32768 dB a step). The offset is taken here: taken
 * by the caller, the compiler kept -POSITION_FLAT (0xFFFA0000) in a pointer register, which mkjmod refuses as an
 * address in the processor's registers. */
static JIM_COLD void db_text(char *out, int32_t target)
{
    const int32_t offset = target - POSITION_FLAT;
    int32_t tenths = (offset * 10 + (offset >= 0 ? 16384 : -16384)) / 32768;
    char n[12];
    int at = 0;
    out[at++] = tenths < 0 ? '-' : '+';
    tenths = tenths < 0 ? -tenths : tenths;
    jim_decimal(n, tenths / 10);
    for (int i = 0; n[i]; i++) {
        out[at++] = n[i];
    }
    out[at++] = '.';
    out[at++] = (char)('0' + tenths % 10);
    out[at] = 0;
    jim_str_append(out, 16, " dB");
}

/* The dry/wet as recorded: "wet 100%". */
static JIM_COLD void mix_text(const eq_state *s, char *out, int max)
{
    char n[12];
    jim_decimal(n, (int32_t)(((s->mix_target >> 16) * 100 + 16383) / Q15_MAX));
    jim_str_copy(out, max, "wet ");
    jim_str_append(out, max, n);
    jim_str_append(out, max, "%");
}

/* A block's words and gauge (the core's standard page: docs/further-reading/plans/ui-kit.md, "Blocks"): a band's "+3.5 dB" (its
 * gauge where the band stands, flat in the middle), the dry/wet's "100%". */
static JIM_COLD int show(const void *state, uint32_t param, char *text, uint32_t max)
{
    const eq_state *s = state;
    if (param == JIM_EQ_PARAM_MIX) {
        const int32_t percent = (int32_t)(((s->mix_target >> 16) * 100 + 16383) / Q15_MAX);
        jim_decimal(text, percent);
        jim_str_append(text, (int)max, "%");
        return (int)(percent * 10);
    }
    for (uint32_t b = 0; b < JIM_EQ_BANDS; b++) {
        if (band_param[b] == param) {
            if (max < 16u) { /* db_text writes up to 16 bytes; the core gives 16 */
                return -2;
            }
            db_text(text, s->bands[b].target);
            return (int)(s->bands[b].target / 24 * 1000 / Q15_MAX); /* 0..24 x Q15_MAX: the value the core sent */
        }
    }
    return -2;
}

/* The page's picture, over the blocks: the spectrum and the curve on the curve's scale, the bands as dots on it in
 * their encoders' colours (the shift layer's hollow). Records "eq.<band>" ("eq.2k": "+0.0 dB") and "eq.mix" ("wet
 * 100%"). */
static JIM_COLD void visual(const void *state, const struct jim_canvas *canvas, int x0, int y0, int x1, int y1)
{
    const eq_state *s = state;
    const jim_canvas *c = canvas;
    y0 += 2;
    y1 -= 2;
    const int mid = (y0 + y1) / 2, w = x1 - x0, h = y1 - y0;
    char text[24];

    /* The grid: 0 dB, +-12 dB, and 100 Hz, 1 kHz, 10 kHz. */
    jim_fill(c, x0, mid, x1, mid + 1, JIM_UI_DIM);
    for (int sign = -1; sign <= 1; sign += 2) {
        const int y = mid - sign * (h / 2) * DB16(12) / CURVE_RANGE;
        jim_fill(c, x0, y, x1, y + 1, JIM_UI_LINE);
    }
    static const uint16_t decades[] = { 3817, 9279, 14740 }; /* 100 Hz, 1 kHz, 10 kHz as columns, Q8 (gen_coefs.py) */
    for (unsigned i = 0; i < 3; i++) {
        const int x = x0 + (int)(decades[i] * (uint32_t)w / (EQ_COLUMNS * 256u));
        jim_fill(c, x, y0, x + 1, y1, JIM_UI_LINE);
    }

    if (s->ring != NULL) {
        /* The spectrum: a bar a column, the top following the sound (display_top), 30 dB below it at the bottom. */
        const int32_t spectrum_top = s->display_top, spectrum_bottom = s->display_top - SCALE_RANGE;
        for (int col = 0; col < EQ_COLUMNS; col++) {
            const int cx0 = x0 + col * w / EQ_COLUMNS, cx1 = x0 + (col + 1) * w / EQ_COLUMNS - 1;
            const int32_t level = s->spectrum[col] > spectrum_top      ? spectrum_top
                                  : s->spectrum[col] < spectrum_bottom ? spectrum_bottom
                                                                       : s->spectrum[col];
            const int top = y1 - (int)((level - spectrum_bottom) * h / SCALE_RANGE);
            if (top < y1) {
                jim_fill(c, cx0, top, cx1 > cx0 ? cx1 : cx0 + 1, y1, JIM_RGB(40, 70, 110));
            }
        }
        /* The EQ's curve, joined column to column. */
        if (s->response_valid) {
            int last_y = 0;
            for (int col = 0; col < EQ_COLUMNS; col++) {
                int32_t db = s->response[col];
                db = db > CURVE_RANGE ? CURVE_RANGE : db < -CURVE_RANGE ? -CURVE_RANGE : db;
                const int y = mid - (int)(db * (h / 2) / CURVE_RANGE);
                const int cx0 = x0 + col * w / EQ_COLUMNS, cx1 = x0 + (col + 1) * w / EQ_COLUMNS;
                const int top = col == 0 ? y : (y < last_y ? y : last_y), bottom = col == 0 ? y : (y > last_y ? y : last_y);
                jim_fill(c, cx0, top - 1, cx0 + 2, bottom + 1, JIM_UI_ACCENT);
                jim_fill(c, cx0, y - 1, cx1, y + 1, JIM_UI_ACCENT);
                last_y = y;
            }
        }
    } else {
        jim_text(c, x0 + 4, y0 + 4, 1, "no memory for the analyser", JIM_UI_DIM);
    }

    /* The bands: a dot on the curve's frequency, the encoder's colour (their values are the blocks'). */
    const int cell = w / (int)JIM_EQ_BANDS;
    for (uint32_t b = 0; b < JIM_EQ_BANDS; b++) {
        const int32_t db = ((s->bands[b].target - POSITION_FLAT) * 16) >> 15; /* the target: what was asked */
        const int x = x0 + (int)(eq_band_column[b] * (uint32_t)w / (EQ_COLUMNS * 256u));
        int32_t clamped = db > CURVE_RANGE ? CURVE_RANGE : db < -CURVE_RANGE ? -CURVE_RANGE : db;
        const int y = mid - (int)(clamped * (h / 2) / CURVE_RANGE);
        const jim_rgb565 colour = jim_ui_encoder_colour((jim_encoder)(b % 3u));
        jim_fill(c, x - 2, y - 2, x + 3, y + 3, colour);
        if (b >= 3u) { /* the shift layer's: hollow */
            jim_fill(c, x - 1, y - 1, x + 2, y + 2, JIM_BLACK);
        }
        db_text(text, s->bands[b].target);
        char name[16] = "eq.";
        jim_str_append(name, sizeof name, band_label[b]);
        jim_ui_note(name, text, x0 + (int)b * cell, y1, cell, JIM_GLYPH_H);
    }
    mix_text(s, text, sizeof text);
    jim_ui_note("eq.mix", text, x0, y1, w, JIM_GLYPH_H);
}

const jim_module jim_engine_eq = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .listed = { 0, 0, JIM_EQ_PARAM_MIX + 1u }, /* the effects list: its dry/wet, on white (ABI 5) */
    .kind = JIM_MODULE_EFFECT,
    .id = "org.jimos.eq",
    .name = "eq",
    .state_size = sizeof(eq_state),
    .state_align = _Alignof(eq_state),
    .bulk_size = (RING + RESPONSE) * sizeof(q31), /* the analyser: its ring and the FFTs' buffer (12 KB) */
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
    .help = { "each band: middle flat, +-12 dB" }, /* notes only: the host shows the controls (ui-kit.md) */
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .animating = animating,
    .idle = idle,
    .visual = visual,
    .show = show,
};
