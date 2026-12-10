/*
 * The drum sampler (M5, docs/plans/m5-sampler.md; the OP-1 guide v2.2: the drum sampler, pp. 13-14; shift's fine in
 * and out points and orange's two meanings, p.46; sampling, pp. 37-38).
 *
 *   memory   bulk: the recording, 16-bit mono (24 s and a guard sample), then a peak byte per 256 frames (drawing, and
 *            finding the hits)
 *   kit      24 parts, one a key: in and out points, pitch, direction, play mode, level; the encoders edit the key
 *            played last, as the guide's layout (p.14)
 *   voices   eight; a key played again takes its own voice back (a drum machine's habit), else a free one, else the
 *            oldest; through the shared reader (jim/dsp/sample.h)
 *   modes    to the end (a hit rings out whatever the key does), gate (10 ms down when let go), loop (the part over and
 *            over while held, then 10 ms down); a part played to its end fades over its last 64 output frames
 *   mix      each voice at half scale, the sum through the drumsynth's soft knee (as the sampler's)
 *   T2       the dynamic envelope (jim/dsp/drum_env.h; the expression service) over each hit: one pass of its part at its
 *            pitch, applied to the voice's gain at each tick
 *   sampling as the sampler's; a new recording is cut into 24 equal parts, each key keeping its pitch, direction, mode
 *            and level
 *   cut      "cut at hits" (shift + orange click) is a page of its own (E162): orange sets the sensitivity (1-9, 5 the
 *            old fixed rule), the whole recording shows the slices it would make (idle(), from the peaks), keys play
 *            those slices; an orange click applies them to the 24 keys, a blue click, shift + orange click again or the
 *            mic key leaves the kit as it was
 *   screen   the kit's blocks (no draw(): show() gives each block's words, visual() the picture above them: the
 *            waveform and the 24 keys, the sampling page's level and time, the cut page's slices)
 *   zoom     the kit's waveform zooms while an in or out point is turned (E162): coarse, the part fills 70% of the
 *            width; fine (shift), max(part / 16, 10 ms) around the point; 1.5 s without such a turn, another control
 *            or another key, and it eases back to the whole. The time is the audio's frames, counted in process().
 *            Columns of 256 frames or more are drawn from the peaks, narrower ones from the samples (idle())
 */
#include "jim/engines/drumsampler.h"

#include "jim/dsp/drum_env.h"
#include "jim/dsp/env.h"
#include "jim/dsp/sample.h"
#include "jim/gfx.h"
#include "jim/ui.h"

#define KEYS JIM_DRUMSAMPLER_KEYS
#define VOICES 8u
#define TICK 16u
#define MIN_PART 32 /* frames between in and out at least */
#define FADE_TICKS 4
#define PEAK_BYTES ((JIM_DRUMSAMPLER_CAPACITY >> JIM_SAMPLE_PEAK_SHIFT) + 1u)
/* bulk: the recording and its guard sample, the peaks, then (4-byte aligned) what only idle() and draw() use */
#define COLD_AT(capacity) ((((capacity) + 1u) * 2u + ((capacity) >> JIM_SAMPLE_PEAK_SHIFT) + 1u + 3u) & ~3u)
#define BULK_BYTES ((COLD_AT(JIM_DRUMSAMPLER_CAPACITY) + sizeof(cold_data) + 31u) & ~31u)
#define THRESHOLDS 22
#define PEAKS_PER_IDLE 8192u
#define COLUMNS 320u                    /* the waveform's columns at most: one a pixel */
#define ZOOM_IDLE (JIM_SAMPLE_RATE * 3u / 2u) /* 1.5 s without a turn of in or out: back to the whole */
#define ZOOM_HALF 1470u                 /* the view halves its way to where it goes every 33 ms */
#define ZOOM_FINE_MIN 441               /* a fine zoom shows 10 ms at least */
#define SENSITIVITIES 9u
#define SENSITIVITY_DEFAULT 5u          /* the old fixed rule: +6 dB in under 12 ms, above -18 dB of the loudest */

/* The envelope: up in 2 ticks (0.7 ms: a drum's attack kept), held, down 80 dB in 10 ms when a gate or loop ends. */
static const jim_adsr_shape envelope = { Q31_MAX / 2, 0, Q31_MAX, 1537464685 };

static const int16_t thresholds[THRESHOLDS] = {
    0, 33, 46, 65, 92, 130, 184, 260, 368, 519, 734, 1036, 1464, 2067, 2920, 4125, 5827, 8231, 11626, 16422, 23197, 32767,
};

/* Cut at hits' sensitivity, 1-9: a hit rises by rise16 / 16 over the louder of the two blocks before it and reaches
 * floor256 / 256 of the loudest block. Higher finds more: a smaller rise, a lower floor. 5 is the rule it had before E162
 * (x2: +6 dB; 1/8: -18 dB). In dB, as shown: */
static const uint8_t rise16[SENSITIVITIES] = { 64, 51, 45, 36, 32, 28, 25, 23, 20 };
static const uint8_t floor256[SENSITIVITIES] = { 128, 91, 64, 45, 32, 23, 16, 11, 8 };
static const int8_t rise_db[SENSITIVITIES] = { 12, 10, 9, 7, 6, 5, 4, 3, 2 };
static const int8_t floor_db[SENSITIVITIES] = { -6, -9, -12, -15, -18, -21, -24, -27, -30 };

enum { ZOOM_OFF, ZOOM_COARSE, ZOOM_FINE };

typedef struct voice {
    jim_sample_play play;
    jim_adsr env;
    jim_drum_env shape_env; /* T2's envelope over the hit */
    q31 level;
    q31 fade;
    uint32_t age;
    uint8_t active, key, mode;
} voice;

/* What only the main loop and the cut page's events touch, in bulk (SDRAM on the unit), so the state stays inside the
 * drum source's fast share (docs/memory.md): the waveform's columns, the cut's slices, the kit's points kept. */
typedef struct cold_data {
    uint8_t wave_hi[COLUMNS], wave_lo[COLUMNS]; /* the highest and lowest sample a column, 0-255 each side */
    int32_t cut_starts[KEYS];                   /* the slices the sensitivity makes (idle) */
    int32_t kept[KEYS][2];                      /* the kit's in and out points as they were */
} cold_data;

typedef struct drumsampler {
    int16_t *data;
    uint8_t *peaks;
    cold_data *cold; /* in bulk, after the peaks; null without bulk */
    uint32_t capacity, length;
    jim_drumsampler_part parts[KEYS];
    uint8_t current, page, rec_note, gain_db, threshold;
    jim_sample_recorder rec;
    voice voices[VOICES];
    jim_drum_env_shape shape; /* T2's dynamic envelope (the host's drum bank) */
    jim_expression_reader style; /* the channel's expression, the core's (T2): read, E283 */
    uint32_t ages[VOICES], hits;
    uint32_t version, peaks_valid;
    int32_t meter;
    /* time: the audio's frames (process()), for the zoom's pause */
    uint32_t now;
    /* the zoom: what is edited (handle_event), the view eased toward it (idle) */
    uint32_t edited_at, eased_at, view_length;
    uint8_t zoom, zoom_out, easing; /* ZOOM_*; the out point (else the in point); the view on its way */
    int32_t view_start, view_end;
    /* the waveform's columns (cold->wave_*) are for this view (idle) */
    int32_t wave_start, wave_end;
    uint32_t wave_version, wave_columns;
    /* cut at hits (E162): the sensitivity, how many slices it makes (cold->cut_starts) */
    uint8_t sensitivity, cut_dirty, cut_apply, cut_count;
    const jim_input_service *input; /* the input service (its route, gain and monitoring), or null */
    uint8_t seen_route;          /* the input's route as last seen (process) */
} drumsampler;

/* M7: the gain where it does most: the input's gain, asked of the input service (the codec's analog
 * stage, the meter after it), recording at unity; without a host to ask (a test), applied digitally here. */
static JIM_COLD void share_gain(drumsampler *s)
{
    if (s->input) {
        (void)jim_input_gain(s->input, (int32_t)s->gain_db * 2);
        s->rec.gain = jim_sample_gain_db(0);
    } else {
        s->rec.gain = jim_sample_gain_db(s->gain_db);
    }
}

/* Version 2 (E162): the sensitivity in what was a spare byte (version 1: 0 there; loaded as the default). */
typedef struct saved {
    uint32_t length;
    jim_drumsampler_part parts[KEYS];
    uint8_t gain_db, threshold, sensitivity, unused;
} saved;

static int32_t clamp(int32_t v, int32_t lo, int32_t hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

/* ---- the sound ---- */

static void stop_all(drumsampler *s)
{
    for (unsigned v = 0; v < VOICES; v++) {
        s->voices[v].active = 0;
    }
}

static void hit(drumsampler *s, unsigned key, uint8_t velocity)
{
    const jim_drumsampler_part p = s->parts[key];
    if (s->length < (uint32_t)MIN_PART || p.end - p.start < MIN_PART || p.end > (int32_t)s->length || p.level == 0u) {
        return;
    }
    unsigned pick = VOICES;
    for (unsigned v = 0; v < VOICES && pick == VOICES; v++) {
        pick = s->voices[v].active && s->voices[v].key == key ? v : VOICES;
    }
    for (unsigned v = 0; v < VOICES && pick == VOICES; v++) {
        pick = s->voices[v].active ? VOICES : v;
    }
    if (pick == VOICES) {
        pick = 0;
        for (unsigned v = 1; v < VOICES; v++) {
            pick = s->ages[v] < s->ages[pick] ? v : pick;
        }
    }
    voice *v = &s->voices[pick];
    s->ages[pick] = ++s->hits;
    jim_sample_play_start(&v->play, p.start, p.end, p.start, p.mode == JIM_DRUMSAMPLER_LOOP ? JIM_SAMPLE_LOOP
                                                                                            : JIM_SAMPLE_ONCE,
                          p.reverse, (int32_t)p.pitch * 100);
    v->env.level = 0; /* a key played again starts over, as a drum machine's does */
    v->env.stage = JIM_ADSR_IDLE;
    jim_adsr_gate_on(&v->env);
    v->level = q31_mul_q31((q31)((uint32_t)velocity << 23), (q31)(p.level * 21474836u)); /* level / 100 */
    { /* T2: over one pass of the part at its speed (the head's step, its sign dropped) */
        const int32_t w = v->play.head.step_whole;
        const uint32_t f = v->play.head.step_fraction;
        const uint32_t speed = w >= 0 ? ((uint32_t)w << 16) + (f >> 16)
                                      : ((uint32_t)(-w - (f ? 1 : 0)) << 16) + ((0u - f) >> 16);
        jim_drum_env_start(&v->shape_env, jim_drum_env_length((uint32_t)(p.end - p.start), speed), TICK);
    }
    v->fade = Q31_MAX;
    v->age = 0;
    v->key = (uint8_t)key;
    v->mode = p.mode;
    v->active = 1;
}

static void release(drumsampler *s, unsigned key)
{
    for (unsigned v = 0; v < VOICES; v++) {
        voice *o = &s->voices[v];
        if (o->active && o->key == key && o->mode != JIM_DRUMSAMPLER_TO_END) {
            jim_adsr_gate_off(&o->env);
        }
    }
}

static void render(const drumsampler *s, voice *v, q31 *mix, uint32_t frames)
{
    uint32_t n = 0;
    while (n < frames) {
        if ((v->age & (TICK - 1u)) == 0u) {
            const q31 e = jim_adsr_tick(&v->env, &envelope);
            if (v->env.stage == JIM_ADSR_IDLE) {
                v->active = 0;
                return;
            }
            if (v->play.mode == JIM_SAMPLE_ONCE) {
                const int32_t w = v->play.head.step_whole, speed = w >= 0 ? w + 1 : -w;
                if (v->fade < Q31_MAX || jim_sample_play_left(&v->play) <= FADE_TICKS * (int32_t)TICK * speed) {
                    v->fade = v->fade > Q31_MAX / FADE_TICKS ? v->fade - Q31_MAX / FADE_TICKS : 0;
                }
            }
            const q31 target = jim_drum_env_apply(&v->shape_env, &s->shape,
                                                  q31_mul_q31(q31_mul_q31(e, v->level), v->fade)); /* T2 */
            v->play.head.gain_step = (target >> 4) - (v->play.head.gain >> 4);
        }
        uint32_t run = TICK - (v->age & (TICK - 1u));
        run = run < frames - n ? run : frames - n;
        if (!jim_sample_play_run(&v->play, s->data, mix + n, run)) {
            v->active = 0;
            return;
        }
        v->age += run;
        n += run;
    }
}

/* 24 equal parts of the recording, one a key; each key keeps its pitch, direction, mode and level. */
static void cut_evenly(drumsampler *s)
{
    for (unsigned k = 0; k < KEYS; k++) {
        s->parts[k].start = (int32_t)(s->length / KEYS * k);
        s->parts[k].end = k + 1u == KEYS ? (int32_t)s->length : (int32_t)(s->length / KEYS * (k + 1u));
    }
}

static void finish(drumsampler *s)
{
    const uint32_t length = jim_sample_record_end(&s->rec);
    if (length == 0u) {
        return;
    }
    s->length = length;
    cut_evenly(s);
    s->peaks_valid = length;
    s->version++;
    s->page = JIM_DRUMSAMPLER_PAGE_KIT;
}

static void open_page(drumsampler *s, unsigned page)
{
    if (page == s->page) {
        return;
    }
    if (s->rec.state != JIM_SAMPLE_REC_OFF) {
        finish(s);
    }
    s->page = (uint8_t)page;
    if (s->page == JIM_DRUMSAMPLER_PAGE_SAMPLING) {
        share_gain(s);
    }
}

/* Turns come as events, a few a second: off the audio path's L1 (E95), like the screen (not inlined into
 * handle_event, which would bring it back). */
static JIM_COLD __attribute__((noinline)) void turn(drumsampler *s, unsigned param, int32_t d)
{
    if (s->page == JIM_DRUMSAMPLER_PAGE_SAMPLING) {
        if (param == JIM_DRUMSAMPLER_THRESHOLD) {
            s->threshold = (uint8_t)clamp(s->threshold + d, 0, THRESHOLDS - 1);
            s->rec.threshold = thresholds[s->threshold];
        } else if (param == JIM_DRUMSAMPLER_GAIN) {
            s->gain_db = (uint8_t)clamp(s->gain_db + d, 0, 24);
            share_gain(s);
        }
        return;
    }
    if (s->page == JIM_DRUMSAMPLER_PAGE_CUT) { /* only orange: the sensitivity; idle() works out its slices */
        if (param == JIM_DRUMSAMPLER_SENSITIVITY) {
            s->sensitivity = (uint8_t)clamp(s->sensitivity + d, 1, SENSITIVITIES);
            s->cut_dirty = 1;
        }
        return;
    }
    /* the zoom follows an in or out point turned; any other control ends it */
    const int point = param == JIM_DRUMSAMPLER_IN || param == JIM_DRUMSAMPLER_IN_FINE || param == JIM_DRUMSAMPLER_OUT ||
                      param == JIM_DRUMSAMPLER_OUT_FINE;
    s->zoom = !point ? ZOOM_OFF : param == JIM_DRUMSAMPLER_IN || param == JIM_DRUMSAMPLER_OUT ? ZOOM_COARSE : ZOOM_FINE;
    s->zoom_out = param == JIM_DRUMSAMPLER_OUT || param == JIM_DRUMSAMPLER_OUT_FINE;
    s->edited_at = s->now;
    jim_drumsampler_part *p = &s->parts[s->current];
    const int32_t length = (int32_t)s->length;
    const int32_t coarse = length >> 8 > 1 ? length >> 8 : 1, fine = length >> 13 > 1 ? length >> 13 : 1;
    switch (param) {
    case JIM_DRUMSAMPLER_PITCH:
        p->pitch = (int8_t)clamp(p->pitch + d, -12, 12);
        break;
    case JIM_DRUMSAMPLER_DIRECTION:
        p->reverse = d > 0 ? 1u : d < 0 ? 0u : p->reverse;
        break;
    case JIM_DRUMSAMPLER_IN:
    case JIM_DRUMSAMPLER_IN_FINE:
        if (length >= MIN_PART) {
            p->start = clamp(p->start + d * (param == JIM_DRUMSAMPLER_IN ? coarse : fine), 0, p->end - MIN_PART);
        }
        break;
    case JIM_DRUMSAMPLER_OUT:
    case JIM_DRUMSAMPLER_OUT_FINE:
        if (length >= MIN_PART) {
            p->end = clamp(p->end + d * (param == JIM_DRUMSAMPLER_OUT ? coarse : fine), p->start + MIN_PART, length);
        }
        break;
    case JIM_DRUMSAMPLER_MODE:
        p->mode = (uint8_t)clamp(p->mode + d, JIM_DRUMSAMPLER_TO_END, JIM_DRUMSAMPLER_LOOP);
        break;
    case JIM_DRUMSAMPLER_LEVEL:
        p->level = (uint8_t)clamp(p->level + 2 * d, 0, 100);
        break;
    default:
        break;
    }
}

static unsigned key_of(uint8_t note)
{
    return note >= JIM_DRUMSAMPLER_NOTE_BASE && note < JIM_DRUMSAMPLER_NOTE_BASE + KEYS
               ? note - JIM_DRUMSAMPLER_NOTE_BASE
               : note % KEYS;
}

/* The owner (2026-12-05): the sampling page samples the mic or the line in. With an input module as the input (the
 * library), the module's page is where a sample comes from: the input heard is asked for, and the host shows its page
 * (ADR 0012: the shell follows `monitor`); what it gives comes back as this instrument's sample. */
static int module_input(const drumsampler *s)
{
    return s->input && s->input->state->route == JIM_ROUTE_NONE; /* the input makes its own sound (the library) */
}

static void want_input(drumsampler *s)
{
    if (!module_input(s)) {
        open_page(s, JIM_DRUMSAMPLER_PAGE_SAMPLING);
    } else {
        (void)jim_input_monitor(s->input, 1);
    }
}

/* Cut at hits, the page (E162): entered with the kit's points kept, left applying the slices (idle() writes them, from
 * the peaks) or with the points put back. Events, a few a second: cold. */
static JIM_COLD __attribute__((noinline)) void cut_page(drumsampler *s, int action)
{
    if (action == 0) { /* enter */
        if (s->length < (uint32_t)MIN_PART || s->cut_apply || !s->cold) {
            return;
        }
        for (unsigned k = 0; k < KEYS; k++) {
            s->cold->kept[k][0] = s->parts[k].start;
            s->cold->kept[k][1] = s->parts[k].end;
        }
        s->cut_dirty = 1;
        s->cut_count = 0;
        s->zoom = ZOOM_OFF;
        s->page = JIM_DRUMSAMPLER_PAGE_CUT;
    } else if (action == 1) { /* apply */
        s->cut_apply = 1;
        s->page = JIM_DRUMSAMPLER_PAGE_KIT;
    } else { /* cancel: the kit as it was (a key played here took its slice) */
        for (unsigned k = 0; k < KEYS; k++) {
            s->parts[k].start = s->cold->kept[k][0];
            s->parts[k].end = s->cold->kept[k][1];
        }
        s->cut_dirty = 0;
        s->page = JIM_DRUMSAMPLER_PAGE_KIT;
    }
}

/* A key played on the cut page plays the slice it would get: the slices again in order past the last (as applied). */
static JIM_COLD __attribute__((noinline)) void cut_preview(drumsampler *s, unsigned key)
{
    const unsigned count = s->cut_count;
    if (!s->cold) {
        return;
    }
    if (count == 0u || count > KEYS) {
        s->parts[key].start = s->cold->kept[key][0];
        s->parts[key].end = s->cold->kept[key][1];
        return;
    }
    unsigned h = key;
    while (h >= count) { /* key mod count (no division helper for a remainder on the unit's build) */
        h -= count;
    }
    s->parts[key].start = s->cold->cut_starts[h];
    s->parts[key].end = h + 1u < count ? s->cold->cut_starts[h + 1u] : (int32_t)s->length;
}

/* The channel's expression (T2), as the core has it now (the expression service, jim/module.h): taken
 * when its serial moved. A call of its own, so handle_event() and process() carry only the check. */
static __attribute__((noinline)) void restyle(drumsampler *s)
{
    jim_drum_env_follow(&s->shape, s->style.state->setting);
}

static void handle_event(void *state, const jim_event *e)
{
    drumsampler *s = state;
    if (jim_expression_changed(&s->style)) {
        restyle(s);
    }
    switch (e->type) {
    case JIM_EVENT_NOTE_ON:
        if (s->page == JIM_DRUMSAMPLER_PAGE_SAMPLING) {
            if (s->rec.state == JIM_SAMPLE_REC_OFF && s->rec.data) {
                stop_all(s);
                s->rec.frames = 0;
                s->rec.peak = 0;
                s->rec.state = JIM_SAMPLE_REC_WAITING;
                s->rec_note = e->note;
            }
        } else {
            const unsigned key = key_of(e->note);
            if (key != s->current) {
                s->zoom = ZOOM_OFF; /* another key: the zoom ends (the same key again keeps it: trim and listen) */
            }
            if (s->page == JIM_DRUMSAMPLER_PAGE_CUT) {
                cut_preview(s, key);
            }
            s->current = (uint8_t)key;
            hit(s, s->current, e->velocity ? e->velocity : 1u);
        }
        break;
    case JIM_EVENT_NOTE_OFF:
        if (s->rec.state != JIM_SAMPLE_REC_OFF && e->note == s->rec_note) {
            finish(s);
        } else {
            release(s, key_of(e->note));
        }
        break;
    case JIM_EVENT_TURN:
        turn(s, e->param, e->value);
        break;
    case JIM_EVENT_TAP:
        s->zoom = ZOOM_OFF;
        if (s->page == JIM_DRUMSAMPLER_PAGE_CUT) { /* orange click applies; blue click or shift + orange click leaves */
            if (e->param == 3u) {
                cut_page(s, 1);
            } else if (e->param == 0u || e->param == 7u) {
                cut_page(s, 2);
            }
        } else if (e->param == 3u && s->page == JIM_DRUMSAMPLER_PAGE_KIT) {
            want_input(s);
        } else if (e->param == 7u && s->page == JIM_DRUMSAMPLER_PAGE_KIT) {
            cut_page(s, 0);
        } else if (e->param == 0u && s->page == JIM_DRUMSAMPLER_PAGE_SAMPLING) {
            open_page(s, JIM_DRUMSAMPLER_PAGE_KIT);
        }
        break;
    case JIM_EVENT_KEY:
        if (e->param == JIM_MKEY_MIC && e->velocity) {
            s->zoom = ZOOM_OFF;
            if (s->page == JIM_DRUMSAMPLER_PAGE_CUT) {
                cut_page(s, 2); /* the mic key leaves the cut page as it leaves the sampling page */
            } else {
                open_page(s, s->page == JIM_DRUMSAMPLER_PAGE_KIT ? JIM_DRUMSAMPLER_PAGE_SAMPLING
                                                                 : JIM_DRUMSAMPLER_PAGE_KIT);
            }
        }
        break;
    case JIM_EVENT_STOP:
        stop_all(s);
        break;
    default:
        break;
    }
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *left, q31 *right, uint32_t frames)
{
    drumsampler *s = state;
    if (jim_expression_changed(&s->style)) {
        restyle(s);
    }
    s->now += frames; /* the module's clock: the zoom's pause (E162) */
    if (s->input && s->input->state->route != s->seen_route) { /* the input changed: an input module isn't sampled */
        s->seen_route = s->input->state->route;
        if (module_input(s) && s->page == JIM_DRUMSAMPLER_PAGE_SAMPLING && s->rec.state == JIM_SAMPLE_REC_OFF) {
            open_page(s, JIM_DRUMSAMPLER_PAGE_KIT);
        }
    }
    if (s->page == JIM_DRUMSAMPLER_PAGE_SAMPLING || s->rec.state != JIM_SAMPLE_REC_OFF) {
        jim_sample_record(&s->rec, in_left, in_right, frames);
        if (s->rec.state == JIM_SAMPLE_REC_FULL) {
            finish(s);
        }
    }
    for (uint32_t n = 0; n < frames; n++) {
        left[n] = 0;
    }
    unsigned sounding = 0;
    for (unsigned v = 0; v < VOICES; v++) {
        if (s->voices[v].active) {
            render(s, &s->voices[v], left, frames);
            sounding++;
        }
    }
    if (sounding == 0u) {
        for (uint32_t n = 0; n < frames; n++) {
            left[n] = right[n] = 0;
        }
        return;
    }
    for (uint32_t n = 0; n < frames; n++) { /* the drumsynth's knee (E98) */
        const q31 g = q31_mul_q31(left[n], 0x55555555);
        left[n] = right[n] = q31_soft_clip(q31_add_sat(g, g));
    }
}

/* ---- set-up, presets ---- */

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    drumsampler *s = state;
    s->input = config ? config->input : 0;
    s->seen_route = s->input ? s->input->state->route : 0;
    uint32_t capacity = 0;
    if (config->bulk && config->bulk_bytes >= 4096u) {
        capacity = (config->bulk_bytes - 3u) / 2u;
        capacity = capacity > JIM_DRUMSAMPLER_CAPACITY ? JIM_DRUMSAMPLER_CAPACITY : capacity;
        while (capacity && COLD_AT(capacity) + sizeof(cold_data) > config->bulk_bytes) {
            capacity -= 256u < capacity ? 256u : capacity;
        }
    }
    s->capacity = capacity;
    s->data = capacity ? (int16_t *)config->bulk : 0;
    s->peaks = capacity ? (uint8_t *)config->bulk + (capacity + 1u) * 2u : 0;
    s->cold = capacity ? (cold_data *)(void *)((uint8_t *)config->bulk + COLD_AT(capacity)) : 0;
    s->rec.data = s->data;
    s->rec.peaks = s->peaks;
    s->rec.capacity = capacity;
    s->rec.gain = jim_sample_gain_db(0);
    s->sensitivity = SENSITIVITY_DEFAULT;
    jim_drum_env_init(&s->shape);
    jim_expression_open(&s->style, config ? config->expression : 0);
    for (unsigned k = 0; k < KEYS; k++) {
        s->parts[k] = (jim_drumsampler_part){ 0, 0, 0, 0, JIM_DRUMSAMPLER_TO_END, 100 };
    }
}

static JIM_COLD uint32_t save(const void *state, void *out, uint32_t max)
{
    const drumsampler *s = state;
    if (s->rec.state != JIM_SAMPLE_REC_OFF || max < sizeof(saved)) {
        return 0;
    }
    saved *o = out;
    o->length = s->length;
    for (unsigned k = 0; k < KEYS; k++) {
        o->parts[k] = s->parts[k];
        if (s->page == JIM_DRUMSAMPLER_PAGE_CUT && s->cold) { /* the kit as it is, not the slices being tried */
            o->parts[k].start = s->cold->kept[k][0];
            o->parts[k].end = s->cold->kept[k][1];
        }
    }
    o->gain_db = s->gain_db;
    o->threshold = s->threshold;
    o->sensitivity = s->sensitivity;
    o->unused = 0;
    return sizeof(saved);
}

static JIM_COLD int load(void *state, const void *in, uint32_t bytes, uint16_t version)
{
    drumsampler *s = state;
    if (!in) { /* a sample on its own (the library's): `bytes` of it in bulk, cut in 24; a proposal to the host */
        s->length = bytes / 2u > s->capacity ? s->capacity : bytes / 2u;
        cut_evenly(s);
        if (s->data) {
            s->data[s->length] = s->length ? s->data[s->length - 1u] : 0;
        }
        s->peaks_valid = 0;
        s->version++;
        s->page = s->page == JIM_DRUMSAMPLER_PAGE_CUT ? JIM_DRUMSAMPLER_PAGE_KIT : s->page; /* a new sample: a new kit */
        s->cut_apply = 0;
        return 0;
    }
    if ((version != 1u && version != 2u) || bytes != sizeof(saved)) {
        return -1;
    }
    const saved *i = in;
    s->length = i->length > s->capacity ? s->capacity : i->length;
    const int32_t length = (int32_t)s->length;
    for (unsigned k = 0; k < KEYS; k++) {
        jim_drumsampler_part p = i->parts[k];
        p.end = clamp(p.end, 0, length);
        p.start = clamp(p.start, 0, p.end);
        p.pitch = (int8_t)clamp(p.pitch, -12, 12);
        p.reverse = p.reverse ? 1u : 0u;
        p.mode = (uint8_t)clamp(p.mode, JIM_DRUMSAMPLER_TO_END, JIM_DRUMSAMPLER_LOOP);
        p.level = (uint8_t)clamp(p.level, 0, 100);
        s->parts[k] = p;
    }
    s->gain_db = (uint8_t)clamp(i->gain_db, 0, 24);
    share_gain(s);
    s->threshold = (uint8_t)clamp(i->threshold, 0, THRESHOLDS - 1);
    s->rec.threshold = thresholds[s->threshold];
    s->sensitivity = version >= 2u ? (uint8_t)clamp(i->sensitivity, 1, SENSITIVITIES) : SENSITIVITY_DEFAULT;
    if (s->data) {
        s->data[s->length] = s->length ? s->data[s->length - 1u] : 0;
    }
    s->peaks_valid = 0;
    s->version++;
    s->page = s->page == JIM_DRUMSAMPLER_PAGE_CUT ? JIM_DRUMSAMPLER_PAGE_KIT : s->page;
    s->cut_apply = 0;
    return 0;
}

static JIM_COLD uint32_t bulk_used(const void *state)
{
    return ((const drumsampler *)state)->length * 2u;
}

/* ---- the main loop: peaks, hits, the zoom, the waveform ---- */

/*
 * Cut at hits: a hit is a peak block that rises by the sensitivity's step over the louder of the two before it (in under
 * 12 ms; 5: +6 dB) and reaches its floor under the loudest block (5: -18 dB). Each hit starts a slice (a block early,
 * for its attack) that ends where the next begins; with fewer than 24 hits, the keys after them take the hits again in
 * order. The slices go to cut_starts (cut_count; 0: none found).
 */
static JIM_COLD void find_hits(drumsampler *s)
{
    const uint32_t blocks = (s->length + JIM_SAMPLE_PEAK_FRAMES - 1u) >> JIM_SAMPLE_PEAK_SHIFT;
    const unsigned level = (s->sensitivity >= 1u && s->sensitivity <= SENSITIVITIES ? s->sensitivity
                                                                                     : SENSITIVITY_DEFAULT) - 1u;
    const uint32_t rise = rise16[level];
    uint32_t loudest = 0;
    for (uint32_t b = 0; b < blocks; b++) {
        loudest = s->peaks[b] > loudest ? s->peaks[b] : loudest;
    }
    const uint32_t floor = loudest * floor256[level] / 256u;
    unsigned count = 0;
    for (uint32_t b = 0; b < blocks && count < KEYS && loudest; b++) {
        const uint32_t before = b == 0u ? 0u : b == 1u ? s->peaks[0] : s->peaks[b - 1u] > s->peaks[b - 2u]
                                                                           ? s->peaks[b - 1u]
                                                                           : s->peaks[b - 2u];
        if (16u * s->peaks[b] > rise * before && s->peaks[b] >= floor) {
            s->cold->cut_starts[count++] = (int32_t)((b ? b - 1u : 0u) << JIM_SAMPLE_PEAK_SHIFT);
        }
    }
    s->cut_count = (uint8_t)count;
}

/* The applied cut: the slices to the 24 keys (none found: the kit as it was). */
static JIM_COLD void apply_hits(drumsampler *s)
{
    const unsigned count = s->cut_count;
    for (unsigned k = 0, h = 0; k < KEYS; k++, h = h + 1u < count ? h + 1u : 0u) {
        s->parts[k].start = count ? s->cold->cut_starts[h] : s->cold->kept[k][0];
        s->parts[k].end = !count ? s->cold->kept[k][1] : h + 1u < count ? s->cold->cut_starts[h + 1u] : (int32_t)s->length;
    }
}

/* Where the view goes: the whole recording, or while an in or out point is being turned (and for 1.5 s after), the
 * key's part filling 70% of the width (coarse) or max(part / 16, 10 ms) around the point (fine); clamped to it. */
static JIM_COLD void zoom_target(const drumsampler *s, int32_t *start, int32_t *end)
{
    const int32_t length = (int32_t)s->length;
    *start = 0;
    *end = length;
    if (s->zoom == ZOOM_OFF || s->page != JIM_DRUMSAMPLER_PAGE_KIT || s->now - s->edited_at >= ZOOM_IDLE ||
        length < MIN_PART) {
        return;
    }
    const jim_drumsampler_part p = s->parts[s->current];
    const int32_t part = p.end - p.start > 0 ? p.end - p.start : 0;
    int32_t width, centre;
    if (s->zoom == ZOOM_COARSE) {
        width = part / 7 * 10 + part % 7 * 10 / 7;
        centre = p.start + part / 2;
    } else {
        width = part / 16 > ZOOM_FINE_MIN ? part / 16 : ZOOM_FINE_MIN;
        centre = s->zoom_out ? p.end : p.start;
    }
    width = width < MIN_PART ? MIN_PART : width;
    if (width >= length) {
        return;
    }
    *start = clamp(centre - width / 2, 0, length - width);
    *end = *start + width;
}

/* The view eases toward its target: half the way every 33 ms of the audio's time, the rest carried to the next call,
 * the first half at once when it starts from rest (idle() isn't called while nothing moves, so the time before means
 * nothing); there once both edges are within width / 160 frames (the sampler's feel, the same numbers). */
static JIM_COLD void ease_view(drumsampler *s)
{
    int32_t to_start, to_end;
    zoom_target(s, &to_start, &to_end);
    if (s->view_length != s->length) { /* a new recording: the whole of it at once */
        s->view_length = s->length;
        s->view_start = to_start;
        s->view_end = to_end;
        s->eased_at = s->now;
        s->easing = 0;
        return;
    }
    if (s->view_start == to_start && s->view_end == to_end) {
        s->easing = 0;
        return;
    }
    if (!s->easing) {
        s->easing = 1;
        s->eased_at = s->now - ZOOM_HALF;
    }
    uint32_t elapsed = s->now - s->eased_at;
    if (elapsed >= 32u * ZOOM_HALF) { /* away a long while (another page): there */
        s->view_start = to_start;
        s->view_end = to_end;
        elapsed = 0;
    }
    for (; elapsed >= ZOOM_HALF; elapsed -= ZOOM_HALF) {
        s->view_start += (to_start - s->view_start) / 2;
        s->view_end += (to_end - s->view_end) / 2;
    }
    s->eased_at = s->now - elapsed;
    const int32_t near = (to_end - to_start) / 160 > 1 ? (to_end - to_start) / 160 : 1;
    const int32_t ds = s->view_start - to_start, de = s->view_end - to_end;
    if (ds <= near && ds >= -near && de <= near && de >= -near) {
        s->view_start = to_start;
        s->view_end = to_end;
    }
}

/* The waveform's columns for the view: a column of 256 frames or more from the peaks (both sides alike), a narrower one
 * from the samples, its highest and lowest (a zoomed view, a short recording). */
static JIM_COLD void columns_for_view(drumsampler *s, uint32_t columns)
{
    if (!s->cold) {
        s->wave_columns = 0; /* no bulk: no recording, nothing drawn */
        return;
    }
    const uint32_t start = (uint32_t)s->view_start, span = (uint32_t)(s->view_end - s->view_start);
    const uint32_t blocks = (s->length + JIM_SAMPLE_PEAK_FRAMES - 1u) >> JIM_SAMPLE_PEAK_SHIFT;
    for (uint32_t c = 0; c < columns; c++) {
        uint32_t f0 = start + span * c / columns, f1 = start + span * (c + 1u) / columns;
        f1 = f1 > f0 ? f1 : f0 + 1u;
        f1 = f1 < s->length ? f1 : s->length;
        uint32_t hi = 0, lo = 0;
        if (f1 - f0 >= JIM_SAMPLE_PEAK_FRAMES || !s->data) {
            for (uint32_t b = f0 >> JIM_SAMPLE_PEAK_SHIFT; b << JIM_SAMPLE_PEAK_SHIFT < f1 && b < blocks; b++) {
                hi = s->peaks[b] > hi ? s->peaks[b] : hi;
            }
            lo = hi;
        } else {
            int32_t most = 0, least = 0;
            for (uint32_t f = f0; f < f1; f++) {
                most = s->data[f] > most ? s->data[f] : most;
                least = s->data[f] < least ? s->data[f] : least;
            }
            hi = (uint32_t)most >> 7;
            lo = (uint32_t)(-least) >> 7;
        }
        s->cold->wave_hi[c] = (uint8_t)(hi > 255u ? 255u : hi);
        s->cold->wave_lo[c] = (uint8_t)(lo > 255u ? 255u : lo);
    }
    s->wave_start = s->view_start;
    s->wave_end = s->view_end;
    s->wave_columns = columns;
    s->wave_version = s->version;
}

static JIM_COLD void idle(void *state)
{
    drumsampler *s = state;
    s->meter = s->rec.meter;
    s->rec.meter = 0;
    const int recording = s->rec.state == JIM_SAMPLE_REC_ON || s->rec.state == JIM_SAMPLE_REC_FULL;
    if (!recording && s->rec.state == JIM_SAMPLE_REC_OFF && s->peaks_valid < s->length && s->data) {
        uint32_t to = s->peaks_valid + PEAKS_PER_IDLE;
        to = to > s->length ? s->length : to;
        for (uint32_t b = s->peaks_valid >> JIM_SAMPLE_PEAK_SHIFT; (b << JIM_SAMPLE_PEAK_SHIFT) < to; b++) {
            const uint32_t b0 = b << JIM_SAMPLE_PEAK_SHIFT, b1 = b0 + JIM_SAMPLE_PEAK_FRAMES;
            int32_t most = 0;
            for (uint32_t f = b0; f < b1 && f < s->length; f++) {
                const int32_t a = s->data[f] < 0 ? -s->data[f] : s->data[f];
                most = a > most ? a : most;
            }
            s->peaks[b] = (uint8_t)((most >> 7) > 255 ? 255 : most >> 7);
        }
        s->peaks_valid = to;
        s->wave_version = s->version - 1u; /* the columns again, with these peaks */
    }
    if (recording || s->rec.state != JIM_SAMPLE_REC_OFF) {
        return; /* the sampling page: no waveform */
    }
    const int peaks_ready = s->peaks_valid >= s->length;
    if (peaks_ready && s->cold && (s->cut_apply || (s->cut_dirty && s->page == JIM_DRUMSAMPLER_PAGE_CUT))) {
        if (s->cut_dirty) {
            find_hits(s);
            s->cut_dirty = 0;
        }
        if (s->cut_apply) {
            apply_hits(s);
            s->cut_apply = 0;
        }
    }
    const jim_rect a = jim_ui_safe(); /* one column a pixel of the width visual() is given (the page area) */
    const int w = a.x1 - a.x0 - 2 * JIM_UI_MARGIN;
    const uint32_t columns = w > 0 && w < (int)COLUMNS ? (uint32_t)w : COLUMNS - 2u * JIM_UI_MARGIN;
    ease_view(s);
    if (s->wave_version != s->version || s->wave_start != s->view_start || s->wave_end != s->view_end ||
        s->wave_columns != columns) {
        columns_for_view(s, columns);
    }
}

static JIM_COLD int animating(const void *state)
{
    const drumsampler *s = state;
    /* while a loaded recording's peaks are still being worked out (idle(), a stretch a frame), frames keep coming; and
     * while zoomed (for its pause to end) or easing */
    const int zoomed = s->zoom != ZOOM_OFF && s->page == JIM_DRUMSAMPLER_PAGE_KIT && s->now - s->edited_at < ZOOM_IDLE;
    return s->page == JIM_DRUMSAMPLER_PAGE_SAMPLING || s->peaks_valid < s->length || zoomed || s->cut_dirty ||
           s->cut_apply || s->view_start != 0 || s->view_end != (int32_t)s->length ||
           jim_drumsampler_voices_sounding(state) != 0u;
}

/* ---- the screen ---- */

static JIM_COLD void seconds(char *out, int max, uint32_t frames)
{
    const uint32_t centis = frames / 441u;
    char n[12];
    jim_decimal(n, (int32_t)(centis / 100u));
    jim_str_copy(out, max, n);
    jim_str_append(out, max, centis % 100u < 10u ? ".0" : ".");
    jim_decimal(n, (int32_t)(centis % 100u));
    jim_str_append(out, max, n);
    jim_str_append(out, max, " s");
}

static JIM_COLD void signed_text(char *out, int max, int32_t v, const char *unit)
{
    char n[12];
    jim_str_copy(out, max, v > 0 ? "+" : "");
    jim_decimal(n, v);
    jim_str_append(out, max, n);
    jim_str_append(out, max, unit);
}

/* A frame's x in the waveform drawn (the view: the whole recording, or zoomed); off either side, a pixel past it. */
static JIM_COLD int frame_x(const drumsampler *s, int32_t frame, int x0, int w)
{
    const int32_t span = s->wave_end - s->wave_start;
    if (span <= 0 || frame < s->wave_start) {
        return span <= 0 ? x0 : x0 - 1;
    }
    if (frame > s->wave_end) {
        return x0 + w + 1;
    }
    return x0 + (int)((uint32_t)(frame - s->wave_start) * (uint32_t)w / (uint32_t)span);
}

/* The waveform as idle() worked it out, a column a pixel; `bright` between two x (the key's part), the rest dim. */
static JIM_COLD void waveform(const drumsampler *s, const jim_canvas *c, int x0, int w, int top, int height, int bright0,
                              int bright1)
{
    const int mid = top + height / 2;
    const uint32_t columns = s->cold ? s->wave_columns : 0u;
    for (int x = x0; x < x0 + w && columns; x++) {
        const unsigned col = (unsigned)(x - x0) * columns / (unsigned)w;
        const int hi = s->cold->wave_hi[col] * (height / 2) / 255, lo = s->cold->wave_lo[col] * (height / 2) / 255;
        jim_fill(c, x, mid - hi, x + 1, mid + lo + 1, x >= bright0 && x < bright1 ? JIM_UI_TEXT : JIM_UI_LINE);
    }
}

/* Zoomed: where the view is in the whole recording, a thin line over the waveform. */
static JIM_COLD void view_bar(const drumsampler *s, const jim_canvas *c, int x0, int w, int y)
{
    if (s->length == 0u || (s->wave_start == 0 && s->wave_end == (int32_t)s->length)) {
        return;
    }
    const uint32_t step = (s->length + (uint32_t)w - 1u) / (uint32_t)w;
    const int a = x0 + (int)((uint32_t)s->wave_start / step), b = x0 + (int)((uint32_t)s->wave_end / step);
    jim_fill(c, x0, y, x0 + w, y + 1, JIM_UI_LINE);
    jim_fill(c, a, y - 1, b > a ? b : a + 1, y + 2, JIM_UI_DIM);
}

/* The 24 keys, two rows of twelve, each `kh` high from y: key `accent` yellow, those in `lit` (bit k) bright, the rest
 * dim. */
static JIM_COLD void key_grid(const jim_canvas *c, int x0, int w, int y, int kh, uint32_t lit, unsigned accent)
{
    const int kw = w / 12;
    for (unsigned k = 0; k < KEYS; k++) {
        const int kx = x0 + (int)(k % 12u) * kw, ky = y + (int)(k / 12u) * (kh + 2);
        const jim_rgb565 colour = k == accent ? JIM_UI_ACCENT : (lit >> k) & 1u ? JIM_UI_TEXT : JIM_UI_LINE;
        jim_fill(c, kx + 1, ky, kx + kw - 1, ky + kh, colour);
    }
}

/* The cut page's sensitivity, 0-8 (a stray value: the default's). */
static JIM_COLD unsigned sensitivity_of(const drumsampler *s)
{
    return (s->sensitivity >= 1u && s->sensitivity <= SENSITIVITIES ? s->sensitivity : SENSITIVITY_DEFAULT) - 1u;
}

/* A block's words and gauge (the core's standard page: docs/plans/ui-kit.md, "Blocks"); the parameters are the page
 * shown's (`controls`), the kit's those of the key played last: "-7 st", "0.12 s", "gate", "<- back", "80%". */
static JIM_COLD int show(const void *state, uint32_t param, char *text, uint32_t max)
{
    const drumsampler *s = state;
    const int m = (int)max;
    if (s->page == JIM_DRUMSAMPLER_PAGE_SAMPLING) {
        if (param == JIM_DRUMSAMPLER_THRESHOLD) {
            if (s->threshold) {
                signed_text(text, m, (int32_t)s->threshold * 3 - 63, " db");
            } else {
                jim_str_copy(text, m, "off");
            }
            return s->threshold * 1000 / (THRESHOLDS - 1);
        }
        if (param == JIM_DRUMSAMPLER_GAIN) {
            signed_text(text, m, s->gain_db, " db");
            return s->gain_db * 1000 / 24;
        }
        return -2;
    }
    if (s->page == JIM_DRUMSAMPLER_PAGE_CUT) {
        if (param != JIM_DRUMSAMPLER_SENSITIVITY) {
            return -2;
        }
        const unsigned level = sensitivity_of(s);
        jim_decimal(text, (int32_t)level + 1);
        return (int)(level + 1u) * 1000 / (int)SENSITIVITIES;
    }
    const jim_drumsampler_part *p = &s->parts[s->current];
    const int32_t length = s->length >= (uint32_t)MIN_PART ? (int32_t)s->length : 0;
    static const char *const modes[3] = { "to end", "gate", "loop" };
    switch (param) {
    case JIM_DRUMSAMPLER_PITCH:
        signed_text(text, m, p->pitch, " st");
        return -1;
    case JIM_DRUMSAMPLER_IN:
    case JIM_DRUMSAMPLER_IN_FINE:
        seconds(text, m, (uint32_t)p->start);
        return length ? (int)(p->start * 1000 / length) : -1;
    case JIM_DRUMSAMPLER_OUT:
    case JIM_DRUMSAMPLER_OUT_FINE:
        seconds(text, m, (uint32_t)p->end);
        return length ? (int)(p->end * 1000 / length) : -1;
    case JIM_DRUMSAMPLER_MODE:
        jim_str_copy(text, m, modes[p->mode < 3u ? p->mode : 0]);
        return -1;
    case JIM_DRUMSAMPLER_DIRECTION:
        jim_str_copy(text, m, p->reverse ? "<- back" : "-> fwd");
        return -1;
    case JIM_DRUMSAMPLER_LEVEL:
        jim_decimal(text, p->level);
        jim_str_append(text, m, "%");
        return p->level * 10;
    default:
        return -2;
    }
}

/* The encoders' values in the record as their blocks show them ("drumsampler.in": "0.29 s"), whichever layer the
 * encoders reach: what sessions ask for. Each over its block, under the picture. */
static JIM_COLD void note_values(const drumsampler *s, const char *const *names, const uint32_t *params, int count,
                                 int x0, int y1, int w)
{
    char text[24];
    for (int i = 0; i < count; i++) {
        (void)show(s, params[i], text, sizeof text);
        jim_ui_note(names[i], text, x0 + (int)(params[i] % JIM_ENCODER_COUNT) * w / JIM_ENCODER_COUNT, y1,
                    w / JIM_ENCODER_COUNT, JIM_GLYPH_H);
    }
}

/* A label, dim, then its value, at x; returns the x after it and a gap. */
static JIM_COLD int labelled(const jim_canvas *c, int x, int y, const char *label, const char *value, const char *record)
{
    jim_text(c, x, y, 1, label, JIM_UI_DIM);
    const int vx = x + jim_text_width(1, label) + 6;
    jim_text(c, vx, y, 1, value, JIM_UI_TEXT);
    jim_ui_note(record, value, vx, y, jim_text_width(1, value), JIM_GLYPH_H);
    return vx + jim_text_width(1, value) + 12;
}

/* The cut page's picture (E162): the whole recording, a line (orange, the sensitivity's) where each slice would start,
 * the keys each lit that a slice of its own would go to, how many hits, the rise and floor the sensitivity means, and
 * how to leave: an orange click applies, a blue click cancels (the confirm pop-up's pair, jim_ui_confirm). */
static JIM_COLD void cut_visual(const drumsampler *s, const jim_canvas *c, int x0, int y0, int x1, int y1)
{
    const int w = x1 - x0, ry = y1 - JIM_GLYPH_H - 3, kh = 5, ky = ry - 5 - (2 * kh + 2);
    const int top = y0 + 4, height = ky - 5 - top;
    char text[32];
    waveform(s, c, x0, w, top, height, x0, x1);
    const unsigned count = s->cut_dirty || !s->cold ? 0u : s->cut_count;
    for (unsigned h = 0; h < count && h < KEYS; h++) {
        const int x = frame_x(s, s->cold->cut_starts[h], x0, w);
        jim_fill(c, x, top - 3, x + 1, top + height + 3, jim_ui_encoder_colour(JIM_ENCODER_4));
    }
    seconds(text, sizeof text, s->length);
    jim_ui_note("drumsampler.length", text, x0, top, w, height);
    key_grid(c, x0, w, ky, kh, count >= KEYS ? (1u << KEYS) - 1u : (1u << count) - 1u, KEYS);

    if (s->cut_dirty) {
        jim_str_copy(text, sizeof text, "...");
    } else if (count) {
        jim_decimal(text, (int32_t)count);
    } else {
        jim_str_copy(text, sizeof text, "none");
    }
    int x = labelled(c, x0, ry, "hits", text, "drumsampler.hits");
    const unsigned level = sensitivity_of(s);
    signed_text(text, sizeof text, rise_db[level], " db");
    x = labelled(c, x, ry, "rise", text, "drumsampler.rise");
    signed_text(text, sizeof text, floor_db[level], " db");
    (void)labelled(c, x, ry, "over", text, "drumsampler.floor");

    const int iy = ry + JIM_GLYPH_H / 2, cw = 16 + jim_text_width(1, "cancel"), aw = 16 + jim_text_width(1, "apply");
    const int bx = x1 - cw, ax = bx - 12 - aw;
    jim_ui_icon(c, ax + 6, iy, JIM_ENCODER_4, 1);
    jim_text(c, ax + 16, ry, 1, "apply", jim_ui_encoder_colour(JIM_ENCODER_4));
    jim_ui_note("drumsampler.apply", "orange click", ax, ry - 3, aw, 13);
    jim_ui_icon(c, bx + 6, iy, JIM_ENCODER_1, 1);
    jim_text(c, bx + 16, ry, 1, "cancel", jim_ui_encoder_colour(JIM_ENCODER_1));
    jim_ui_note("drumsampler.cancel", "blue click", bx, ry - 3, cw, 13);

    static const char *const names[1] = { "drumsampler.sensitivity" };
    static const uint32_t params[1] = { JIM_DRUMSAMPLER_SENSITIVITY };
    note_values(s, names, params, 1, x0, y1, w);
}

/* The sampling page's picture: what it is doing, the input's level with the threshold on it, the time used. */
static JIM_COLD void sampling_visual(const drumsampler *s, const jim_canvas *c, int x0, int y0, int x1, int y1)
{
    const int w = x1 - x0;
    char text[32];
    const char *status = s->rec.state == JIM_SAMPLE_REC_WAITING ? "waiting for sound"
                         : s->rec.state == JIM_SAMPLE_REC_OFF  ? "hold a key to sample"
                                                               : "recording";
    jim_text(c, x0, y0 + 2, 2, status, s->rec.state == JIM_SAMPLE_REC_OFF ? JIM_UI_TEXT : JIM_UI_ACCENT);
    jim_ui_note("drumsampler.status", status, x0, y0 + 2, jim_text_width(2, status), 2 * JIM_GLYPH_H);
    const int hy = y0 + 2 + 2 * JIM_GLYPH_H + 4;
    if (!s->capacity) {
        jim_text(c, x0, hy, 1, "no memory", JIM_UI_ACCENT);
        jim_ui_note("drumsampler.memory", "none", x0, hy, w, JIM_GLYPH_H);
    } else if (s->rec.state == JIM_SAMPLE_REC_OFF) { /* the owner (2026-12-04): which input it samples is shift + mic's */
        static const char change[] = "shift + mic: change input";
        jim_text(c, x0, hy, 1, change, JIM_UI_DIM);
        jim_ui_note("drumsampler.input_hint", change, x0, hy, jim_text_width(1, change), JIM_GLYPH_H);
    }
    const int mh = 10, my = y1 - 3 - JIM_GLYPH_H - 7 - mh;
    jim_frame(c, x0, my, x1, my + mh, JIM_UI_LINE);
    const int32_t meter = s->meter > s->rec.meter ? s->meter : s->rec.meter;
    jim_fill(c, x0 + 1, my + 1, x0 + 1 + (w - 2) * meter / 32767, my + mh - 1, JIM_UI_TEXT);
    if (s->threshold) {
        const int tx = x0 + 1 + (w - 2) * s->threshold / (THRESHOLDS - 1);
        jim_fill(c, tx, my - 3, tx + 2, my + mh + 3, jim_ui_encoder_colour(JIM_ENCODER_3));
    }
    jim_ui_note("drumsampler.meter", "", x0, my, w, mh);
    const int ty = my + mh + 5;
    const uint32_t used = s->rec.state == JIM_SAMPLE_REC_OFF || s->rec.state == JIM_SAMPLE_REC_WAITING ? 0 : s->rec.frames;
    seconds(text, sizeof text, used);
    jim_str_append(text, sizeof text, " / ");
    char most[12];
    seconds(most, sizeof most, s->capacity);
    jim_str_append(text, sizeof text, most);
    const int tw = jim_text_width(1, text), lx1 = x1 - tw - 8;
    jim_fill(c, x0, ty + 2, lx1, ty + 4, JIM_UI_LINE);
    if (s->capacity) {
        jim_fill(c, x0, ty + 2, x0 + (int)((uint32_t)(lx1 - x0) * (used / 441u) / (s->capacity / 441u)), ty + 4,
                 JIM_UI_ACCENT);
    }
    jim_text(c, x1 - tw, ty, 1, text, JIM_UI_DIM);
    jim_ui_note("drumsampler.time", text, x1 - tw, ty, tw, JIM_GLYPH_H);
    static const char *const names[2] = { "drumsampler.threshold", "drumsampler.gain" };
    static const uint32_t params[2] = { JIM_DRUMSAMPLER_THRESHOLD, JIM_DRUMSAMPLER_GAIN };
    note_values(s, names, params, 2, x0, y1, w);
}

/* Nothing recorded: the words, and how to record (the mic key; shift + mic for what it samples). */
static JIM_COLD void empty_visual(const jim_canvas *c, int x0, int y0, int x1, int y1)
{
    static const char title[] = "no sample", sample[] = "sample", change[] = "change input";
    const int mid = (x0 + x1) / 2, tw = jim_text_width(2, title);
    const int ty = y0 + (y1 - y0 - 2 * JIM_GLYPH_H - 22) / 2, cy = ty + 2 * JIM_GLYPH_H + 16;
    jim_text(c, mid - tw / 2, ty, 2, title, JIM_UI_TEXT);
    jim_ui_note("empty", title, mid - tw / 2, ty, tw, 2 * JIM_GLYPH_H);
    const int w = 16 + jim_text_width(1, sample) + 20 + 28 + jim_text_width(1, change);
    int x = mid - w / 2;
    jim_ui_key_icon(c, x + 6, cy, JIM_UI_KEY_MIC); /* as jim_ui_empty spaces its hints */
    jim_text(c, x + 16, cy - JIM_GLYPH_H / 2, 1, sample, JIM_UI_DIM);
    x += 16 + jim_text_width(1, sample) + 20;
    jim_ui_icon_shift(c, x + 4, cy);
    jim_ui_key_icon(c, x + 18, cy, JIM_UI_KEY_MIC);
    jim_text(c, x + 28, cy - JIM_GLYPH_H / 2, 1, change, JIM_UI_DIM);
}

/* The page's picture, over the encoders' blocks (the kit's page, docs/plans/ui-kit.md, "Blocks"): the recording (or,
 * while an in or out point is turned, the part of it around that: E162), the key's part bright, its in point green and
 * out point white, the playheads; under it the 24 keys, the edited one yellow, sounding ones lit. The sampling and cut
 * pages draw their own. Records "drumsampler.page", the view, and each value the blocks show ("drumsampler.in"). */
static JIM_COLD void visual(const void *state, const jim_canvas *c, int x0, int y0, int x1, int y1)
{
    const drumsampler *s = state;
    jim_ui_note("drumsampler.page", s->page == JIM_DRUMSAMPLER_PAGE_SAMPLING ? "sampling"
                                    : s->page == JIM_DRUMSAMPLER_PAGE_CUT    ? "cut"
                                                                             : "kit",
                x0, y0, 1, 1);
    if (s->page == JIM_DRUMSAMPLER_PAGE_SAMPLING) {
        sampling_visual(s, c, x0, y0, x1, y1);
        return;
    }
    if (s->page == JIM_DRUMSAMPLER_PAGE_CUT) {
        cut_visual(s, c, x0, y0, x1, y1);
        return;
    }
    const int w = x1 - x0;
    static const char *const names[6] = { "drumsampler.pitch", "drumsampler.in",        "drumsampler.out",
                                           "drumsampler.mode",  "drumsampler.direction", "drumsampler.level" };
    static const uint32_t params[6] = { JIM_DRUMSAMPLER_PITCH, JIM_DRUMSAMPLER_IN,        JIM_DRUMSAMPLER_OUT,
                                        JIM_DRUMSAMPLER_MODE,  JIM_DRUMSAMPLER_DIRECTION, JIM_DRUMSAMPLER_LEVEL };
    note_values(s, names, params, 6, x0, y1, w);
    if (s->length == 0u) {
        empty_visual(c, x0, y0, x1, y1);
        return;
    }
    const int kh = 6, ky = y1 - 1 - (2 * kh + 2), top = y0 + 5, height = ky - 6 - top;
    const jim_drumsampler_part *p = &s->parts[s->current];
    char text[32];
    const int sx = frame_x(s, p->start, x0, w), ex = frame_x(s, p->end, x0, w);
    waveform(s, c, x0, w, top, height, sx, ex);
    if (sx >= x0 && sx < x1) {
        jim_fill(c, sx, top - 3, sx + 1, top + height + 3, jim_ui_encoder_colour(JIM_ENCODER_2));
    }
    if (ex > x0 && ex <= x1) {
        jim_fill(c, ex - 1, top - 3, ex, top + height + 3, jim_ui_encoder_colour(JIM_ENCODER_3));
    }
    for (unsigned v = 0; v < VOICES; v++) {
        if (s->voices[v].active) {
            const int px = frame_x(s, s->voices[v].play.head.index, x0, w);
            if (px >= x0 && px < x1) {
                jim_fill(c, px, top, px + 1, top + height, JIM_UI_ACCENT);
            }
        }
    }
    view_bar(s, c, x0, w, y0 + 1);
    seconds(text, sizeof text, s->length);
    jim_ui_note("drumsampler.length", text, x0, top, w, height);
    if (s->wave_start == 0 && s->wave_end == (int32_t)s->length) { /* as the sampler's sampler.view */
        jim_str_copy(text, sizeof text, "whole");
    } else {
        char t[12];
        seconds(text, sizeof text, (uint32_t)s->wave_start);
        seconds(t, sizeof t, (uint32_t)s->wave_end);
        jim_str_append(text, sizeof text, " - ");
        jim_str_append(text, sizeof text, t);
    }
    jim_ui_note("drumsampler.view", text, x0, top, w, height);
    const int zooming = s->zoom != ZOOM_OFF && s->now - s->edited_at < ZOOM_IDLE;
    jim_ui_note("drumsampler.zoom", !zooming ? "off" : s->zoom == ZOOM_COARSE ? "coarse" : "fine", x0, top, w, height);

    unsigned sounding = 0;
    for (unsigned v = 0; v < VOICES; v++) {
        sounding |= s->voices[v].active ? 1u << s->voices[v].key : 0u;
    }
    key_grid(c, x0, w, ky, kh, sounding, s->current);
    jim_decimal(text, (int32_t)s->current + 1);
    jim_ui_note("drumsampler.key", text, x0, ky, w, 2 * kh + 2);
}

/* ---- the pages' controls ---- */

static const jim_key_help kit_keys[] = { { JIM_MKEY_MIC, "sample", 0 }, { 0, 0, 0 } };
static const jim_key_help sampling_keys[] = { { JIM_MKEY_MIC, "back", 0 }, { 0, 0, 0 } };
static const jim_param_info kit_params[JIM_PARAM_COUNT] = {
    { "pitch", 0 }, { "in", 0 }, { "out", 0 }, { "play mode", 0 },
    { "direction", 0 }, { "in fine", 0 }, { "out fine", 0 }, { "level", 0 },
};
static const char *const kit_taps[JIM_TAP_COUNT] = { 0, 0, 0, "sample", 0, 0, 0, "cut at hits" };
static const char *const kit_help[JIM_HELP_LINES] = { "a key plays its part, knobs edit it", "a new sample is cut in 24",
                                                      0, 0 };
static const jim_param_info sampling_params[JIM_PARAM_COUNT] = {
    { 0, 0 }, { 0, 0 }, { "threshold", 0 }, { "gain", 0 }, { 0, 0 }, { 0, 0 }, { 0, 0 }, { 0, 0 },
};
static const char *const sampling_taps[JIM_TAP_COUNT] = { "back", 0, 0, 0, 0, 0, 0, 0 };
static const char *const sampling_help[JIM_HELP_LINES] = { "hold a key: record while held", "shift + mic: the input",
                                                           0, 0 };
/* The cut page (E162): orange alone turns; an orange click applies, a blue click (or shift + orange click, which came
 * in, or the mic key) leaves as it was: the confirm pop-up's pair (jim_ui_confirm). */
static const jim_key_help cut_keys[] = { { JIM_MKEY_MIC, "cancel", 0 }, { 0, 0, 0 } };
static const jim_param_info cut_params[JIM_PARAM_COUNT] = {
    { 0, 0 }, { 0, 0 }, { 0, 0 }, { "sensitivity", 0 }, { 0, 0 }, { 0, 0 }, { 0, 0 }, { 0, 0 },
};
static const char *const cut_taps[JIM_TAP_COUNT] = { "cancel", 0, 0, "apply", 0, 0, 0, "cancel" };
static const char *const cut_help[JIM_HELP_LINES] = { "lines: where each key's slice starts",
                                                      "a key plays the slice it would get", "more sensitive: more hits",
                                                      0 };
static const jim_controls pages[3] = {
    { kit_params, kit_taps, 0xFFu, kit_help, kit_keys },
    { sampling_params, sampling_taps, 0xFFu, sampling_help, sampling_keys },
    { cut_params, cut_taps, 0xFFu, cut_help, cut_keys },
};

static JIM_COLD const jim_controls *controls(const void *state)
{
    const unsigned page = ((const drumsampler *)state)->page;
    return &pages[page < 3u ? page : 0u];
}

/* ---- for tests and tools ---- */

JIM_COLD uint32_t jim_drumsampler_length(const void *state)
{
    return ((const drumsampler *)state)->length;
}

JIM_COLD unsigned jim_drumsampler_page(const void *state)
{
    return ((const drumsampler *)state)->page;
}

JIM_COLD unsigned jim_drumsampler_recording(const void *state)
{
    return ((const drumsampler *)state)->rec.state;
}

JIM_COLD unsigned jim_drumsampler_current_key(const void *state)
{
    return ((const drumsampler *)state)->current;
}

JIM_COLD unsigned jim_drumsampler_voices_sounding(const void *state)
{
    const drumsampler *s = state;
    unsigned n = 0;
    for (unsigned v = 0; v < VOICES; v++) {
        n += s->voices[v].active;
    }
    return n;
}

JIM_COLD unsigned jim_drumsampler_sensitivity(const void *state)
{
    return ((const drumsampler *)state)->sensitivity;
}

JIM_COLD unsigned jim_drumsampler_hits(const void *state)
{
    const drumsampler *s = state;
    return s->cut_dirty ? 0u : s->cut_count;
}

JIM_COLD void jim_drumsampler_view(const void *state, int32_t *start, int32_t *end)
{
    const drumsampler *s = state;
    *start = s->view_start;
    *end = s->view_end;
}

JIM_COLD jim_drumsampler_part jim_drumsampler_part_of(const void *state, unsigned key)
{
    return ((const drumsampler *)state)->parts[key % KEYS];
}

const jim_module jim_engine_drumsampler = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_DRUM,
    .id = "org.jimos.drumsampler",
    .name = "drumsampler",
    .state_size = sizeof(drumsampler),
    .state_align = _Alignof(drumsampler),
    .bulk_size = BULK_BYTES,
    .keys = JIM_MKEY_BIT(JIM_MKEY_MIC),
    .endless = 0xFFu, /* all eight: they edit the key played last */
    .params = {
        { "pitch", 0 }, { "in", 0 }, { "out", 0 }, { "play mode", 0 },
        { "direction", 0 }, { "in fine", 0 }, { "out fine", 0 }, { "level", 0 },
    },
    .taps = { 0, 0, 0, "sample", 0, 0, 0, "cut at hits" },
    .help = { "a key plays its part, knobs edit it", "a new sample is cut in 24" },
    .key_help = kit_keys,
    .state_version = 2, /* E162: the cut's sensitivity; 1 still loads */
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .visual = visual,
    .show = show,
    .animating = animating,
    .idle = idle,
    .save = save,
    .load = load,
    .bulk_used = bulk_used,
    .controls = controls,
};
