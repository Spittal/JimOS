/*
 * The sampler (M5, docs/further-reading/plans/m5-sampler.md; the OP-1 guide v2.2's synth sampler, pp. 13-14, and sampling, pp. 37-38).
 *
 *   memory   bulk: the recording, 16-bit mono (12 s and a guard sample), then a peak byte per 256 frames (drawing)
 *   voices   the shared voice (jim/dsp/voice.h; the expression service; E161): T2's envelope, play mode, glide, unison and
 *            bend, eight voices. A gate opening plays the region from start to end (from end to start, reversed)
 *            through the shared reader (jim/dsp/sample.h) at 2^((pitch - 60 + tune) / 12), the pitch the shared
 *            voice's (glide, bend and unison detune in it); legato only retunes. A voice still audible when its gate
 *            opens again (mono's retrigger, a voice taken) fades to 0 over a step first, so the jump never clicks.
 *   fades    a region played once also fades over its last 64 output frames, so its end never clicks
 *   mix      each voice at half scale (velocity 127: 0.5), the sum through the drumsynth's soft knee (unity for one
 *            voice's ordinary levels; several together saturate smoothly); unison's voices are not panned (mono)
 *   sampling the mic key or an orange click opens the sampling page; a key held there records the input (the capability "input")
 *            from when it crosses the threshold until the key is let go or the memory is full, then the page closes
 *   screen   the kit's blocks (no draw(): show() gives each block's words, visual() the waveform above them, or the
 *            sampling page's level and time); the waveform zooms while start or end is turned (coarse: the region at 70 %; fine: max(region / 16,
 *            10 ms) about the point), easing back 1.5 s after (the drum sampler's the same); idle() works out each
 *            column's highest and lowest sample, from the peaks or, zoomed in, from the samples
 *
 * Block-size invariance: the shared voice ticks every 32 frames on an absolute grid; the gains ramp in 16-frame steps
 * between (the envelope interpolated, the fades a step at a time); the recorder works frame by frame.
 */
#include "jim/engines/sampler.h"

#include "jim/dsp/sample.h"
#include "jim/dsp/voice.h"
#include "jim/gfx.h"
#include "jim/ui.h"

#define VOICES JIM_VOICES
#define TICK JIM_VOICE_TICK /* 32 frames: the shared voice's control tick, on an absolute grid */
#define STEP 16u            /* frames a gain step: the envelope and the fades ramp between steps, two a tick */
#define MIN_REGION 64       /* frames between start and end at least */
#define FADE_STEPS 4        /* a ONCE region's last 64 frames fade */
#define OVERVIEW 160u       /* columns the screen draws */
#define PEAK_BYTES ((JIM_SAMPLER_CAPACITY >> JIM_SAMPLE_PEAK_SHIFT) + 1u)
#define BULK_BYTES ((((JIM_SAMPLER_CAPACITY + 1u) * 2u + PEAK_BYTES) + 31u) & ~31u)
#define THRESHOLDS 22
#define PEAKS_PER_IDLE 8192u /* frames of a loaded sample whose peaks idle() works out each call */

/* The auto-zoom (the owner, 2026-12-06; the same feel as the drum sampler's): */
#define ZOOM_HOLD 66150u   /* 1.5 s of frames with no turn of start or end: back to the whole recording */
#define ZOOM_EASE 1470u    /* frames (33 ms) for each halving of the view's distance to where it is going */
#define ZOOM_FINE_MIN 441  /* a fine turn's window: at least 10 ms of frames */

/* The threshold's steps: off, then -60 dB to 0 dB in 3 dB steps, as 16-bit levels. */
static const int16_t thresholds[THRESHOLDS] = {
    0, 33, 46, 65, 92, 130, 184, 260, 368, 519, 734, 1036, 1464, 2067, 2920, 4125, 5827, 8231, 11626, 16422, 23197, 32767,
};

/* A voice: the region's reader, under the shared voice i (s->shared.voice[i]: the envelope, pitch and velocity). */
typedef struct voice {
    jim_sample_play play;
    q31 env;        /* the shared envelope's level at the last step boundary (0..Q31_MAX) */
    q31 env_target; /* its level at the next tick */
    q31 fade;       /* 1 until a ONCE region's last frames */
    uint8_t active; /* the region plays (it hasn't ended, or the envelope hasn't) */
    uint8_t restart; /* the gate opened on an audible voice: 2, 1 steps to go, fading to 0, then the region again */
} voice;

typedef struct sampler {
    int16_t *data;
    uint8_t *peaks;
    uint32_t capacity; /* frames the bulk holds */
    uint32_t length;   /* frames recorded */
    int32_t start, end, loop_start;
    uint8_t loop_mode, reverse, page, rec_note;
    int8_t semis, cents;
    uint8_t gain_db, threshold;
    jim_sample_recorder rec;
    voice voices[VOICES];
    jim_voices shared; /* voice i is shared.voice[i]: the host's voice bank (T2) */
    jim_expression_reader style; /* the channel's expression, the core's (T2): read, E283 */
    uint32_t tick_pos; /* frames since the last tick, 0..TICK-1 */
    uint32_t due;      /* a step boundary passed: the next span (in this block or the next) starts with the voices' steps */
    uint32_t awake;    /* voices to tick and render (bit i): a gate opened, until the shared voice and the region end */
    /* the screen: process bumps `version` when the recording changes; idle() works the peaks and overview out */
    uint32_t version, drawn_version, peaks_valid;
    int32_t meter;
    int8_t over_hi[OVERVIEW], over_lo[OVERVIEW]; /* each column's highest and lowest sample, >> 8 */
    /* the auto-zoom: process counts frames (`clock`), a turn of start or end notes which and when; idle() eases the
     * view (frames view_lo..view_hi) towards where it should be */
    uint32_t clock, zoom_at, eased_at, ease_carry;
    int32_t view_lo, view_hi, drawn_lo, drawn_hi;
    uint8_t zoom_param; /* JIM_SAMPLER_START.._END_FINE + 1 while editing, 0 not */
    uint8_t view_version;
    const jim_input_service *input; /* the input service (its route, gain and monitoring), or null */
    uint8_t seen_route;          /* the input's route as last seen (process) */
    jim_voices_expression expression; /* E326: the notes' own bend, pressure and timbre (per-note expression) */
} sampler;

/* M7: the gain where it does most: the input's gain, asked of the input service (the codec's analog
 * stage, the meter after it), recording at unity; without a host to ask (a test), applied digitally here. */
static JIM_COLD void share_gain(sampler *s)
{
    if (s->input) {
        (void)jim_input_gain(s->input, (int32_t)s->gain_db * 2);
        s->rec.gain = jim_sample_gain_db(0);
    } else {
        s->rec.gain = jim_sample_gain_db(s->gain_db);
    }
}

/* What save() writes (state_version 1). */
typedef struct saved {
    uint32_t length;
    int32_t start, end, loop_start;
    int8_t semis, cents;
    uint8_t reverse, gain_db, threshold, unused[3];
} saved;

/* ---- the sound ---- */

/* The shared voice's pitch (1/256 semitones, bend and unison in it) as the reader's cents: C4 plays as recorded. */
static int32_t voice_cents(const sampler *s, unsigned i)
{
    const int32_t at = s->shared.voice[i].at;
    return (((at - (int32_t)JIM_SAMPLER_ROOT * 256) * 25) >> 6) + s->semis * 100 + s->cents;
}

/* The reader's speed for the voice's pitch now, keeping its direction (ping-pong may be going back). */
static void retune(sampler *s, unsigned i)
{
    jim_sample_head *h = &s->voices[i].play.head;
    const int backwards = h->step_whole < 0;
    jim_sample_step(h, voice_cents(s, i));
    if (backwards) {
        jim_sample_backwards(h);
    }
}

/* The region from its beginning, silent, at the voice's pitch now. */
static void begin(sampler *s, unsigned i)
{
    voice *v = &s->voices[i];
    const uint8_t mode = s->loop_mode == 0 ? JIM_SAMPLE_ONCE : s->loop_mode == 1 ? JIM_SAMPLE_LOOP : JIM_SAMPLE_PINGPONG;
    jim_sample_play_start(&v->play, s->start, s->end, s->loop_start, mode, s->reverse, voice_cents(s, i));
    s->shared.voice[i].moved = 0;
    v->fade = Q31_MAX;
    v->restart = 0;
    v->active = 1;
}

/* A step's gain ramp: `r` frames to the next step boundary, `to_tick` to the next tick. The envelope's level moves
 * linearly from tick to tick; a ONCE region fades over its last FADE_STEPS steps; a restart fades to 0 first. */
static void step(sampler *s, unsigned i, uint32_t r, uint32_t to_tick)
{
    voice *v = &s->voices[i];
    jim_sample_head *h = &v->play.head;
    if (v->restart == 1u) { /* faded out over the last step: the region again */
        begin(s, i);
    } else if (v->restart) {
        v->restart--;
    }
    const q31 d = v->env_target - v->env; /* a tick's first step goes halfway; a step cut by an event, its share */
    v->env += r == to_tick ? d : r == STEP && to_tick == TICK ? d >> 1 : d / (int32_t)to_tick * (int32_t)r;
    if (v->play.mode == JIM_SAMPLE_ONCE && !v->restart) {
        const int32_t w = h->step_whole, speed = w >= 0 ? w + 1 : -w;
        if (v->fade < Q31_MAX || jim_sample_play_left(&v->play) <= FADE_STEPS * (int32_t)STEP * speed) {
            v->fade = v->fade > Q31_MAX / FADE_STEPS ? v->fade - Q31_MAX / FADE_STEPS : 0;
        }
    }
    /* half scale at full velocity, as before the shared voice */
    const q31 target = v->restart ? 0 : q31_mul_q31(q31_mul_q15(v->env, s->shared.voice[i].velocity) >> 1, v->fade);
    h->gain_step = r == STEP ? (target >> 4) - (h->gain >> 4) : (target - h->gain) / (int32_t)r;
}

/* Every tick: bend, then each awake voice's envelope and pitch. */
static void follow(sampler *s, uint32_t mask);

static void control_tick(sampler *s)
{
    const uint32_t started = jim_voices_tick(&s->shared);
    if (__builtin_expect(started != 0u, 0)) {
        follow(s, started); /* E349: a stolen voice's note, started after its fade */
    }
    for (unsigned i = 0; i < VOICES; i++) {
        if (!(s->awake & (1u << i))) {
            continue;
        }
        jim_voice *sv = &s->shared.voice[i];
        voice *v = &s->voices[i];
        const q31 level = sv->active ? jim_voice_tick(&s->shared, i) : 0;
        v->env = v->env_target;
        v->env_target = level;
        if (sv->moved) {
            sv->moved = 0;
            if (v->active) {
                retune(s, i);
            }
        }
        if (v->active && !sv->active && v->env == 0) {
            v->active = 0; /* released and silent */
        }
        if (!v->active && !v->restart && !sv->active && v->env_target == 0) {
            s->awake &= ~(1u << i);
        }
    }
}

/* What the shared voice did at an event, for the voices in `mask`: a gate opened plays the region from its beginning
 * (at once if the voice is silent, else after a step's fade, so a retrigger or a stolen voice never clicks). */
static void follow(sampler *s, uint32_t mask)
{
    const uint32_t r = STEP - (s->tick_pos & (STEP - 1u)), to_tick = TICK - s->tick_pos;
    s->awake |= mask;
    for (unsigned i = 0; mask; i++, mask >>= 1) {
        if (!(mask & 1u)) {
            continue;
        }
        const uint32_t news = jim_voice_take(&s->shared, i);
        voice *v = &s->voices[i];
        if (news & JIM_VOICE_STARTED) { /* a fresh envelope, ticked once now (as every engine on the shared voice) */
            v->env = 0;
            v->env_target = jim_voice_tick(&s->shared, i);
        }
        if (news & JIM_VOICE_TRIGGERED) {
            if (s->length < (uint32_t)MIN_REGION) {
                continue;
            }
            if (!v->active || (v->play.head.gain >> 16) == 0) { /* silent: the gain's top 16 bits scale */
                begin(s, i);
                v->play.head.gain = 0;
            } else {
                v->restart = 2;
                continue; /* the current step runs on; the next fades to 0 */
            }
            if (!s->due) { /* at a boundary the next span steps it with the rest */
                step(s, i, r, to_tick);
            }
        }
    }
    for (unsigned i = 0; i < VOICES; i++) { /* a new pitch (legato, glide off) lands at the event's frame */
        if (s->shared.voice[i].moved) {
            s->shared.voice[i].moved = 0;
            if (s->voices[i].active) {
                retune(s, i);
            }
        }
    }
}

/* Recording starts: every voice silent at once (the recording overwrites what they read), the held notes forgotten. */
static void cut_all(sampler *s)
{
    (void)jim_voices_stop(&s->shared);
    for (unsigned i = 0; i < VOICES; i++) {
        (void)jim_voice_take(&s->shared, i);
        s->voices[i].active = 0;
        s->voices[i].restart = 0;
    }
}

/* One voice through `frames` frames (within a step), added into `mix`. */
static void render(const sampler *s, voice *v, q31 *mix, uint32_t frames)
{
    if (!jim_sample_play_run(&v->play, s->data, mix, frames)) {
        v->active = 0; /* a ONCE region ended (faded out on the way); a restart pending still comes */
    }
}

/* The recording ends (the key let go, or the memory full): what was recorded becomes the sound. */
static void finish(sampler *s)
{
    const uint32_t length = jim_sample_record_end(&s->rec);
    if (length == 0u) {
        return; /* it never started: the old recording is untouched; stay on the page */
    }
    s->length = length;
    s->start = 0;
    s->end = (int32_t)length;
    s->loop_start = 0;
    s->peaks_valid = length;
    s->version++;
    s->page = JIM_SAMPLER_PAGE_SOUND;
}

static int32_t clamp(int32_t v, int32_t lo, int32_t hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

/* Turns come as events, a few a second: off the audio path's L1 (E95), like the screen (not inlined into
 * handle_event, which would bring it back). */
static JIM_COLD __attribute__((noinline)) void turn(sampler *s, unsigned param, int32_t detents)
{
    const int edit = s->page == JIM_SAMPLER_PAGE_SOUND && (param == JIM_SAMPLER_START || param == JIM_SAMPLER_END ||
                                                         param == JIM_SAMPLER_START_FINE || param == JIM_SAMPLER_END_FINE);
    s->zoom_param = edit ? (uint8_t)(param + 1u) : 0u; /* the auto-zoom: on start or end, off for any other control */
    s->zoom_at = s->clock;
    if (s->page == JIM_SAMPLER_PAGE_SAMPLING) {
        if (param == JIM_SAMPLER_THRESHOLD) {
            s->threshold = (uint8_t)clamp(s->threshold + detents, 0, THRESHOLDS - 1);
            s->rec.threshold = thresholds[s->threshold];
        } else if (param == JIM_SAMPLER_GAIN) {
            s->gain_db = (uint8_t)clamp(s->gain_db + detents, 0, 24);
            share_gain(s);
        }
        return;
    }
    const int32_t length = (int32_t)s->length;
    if (length < MIN_REGION && param != JIM_SAMPLER_TUNE && param != JIM_SAMPLER_CENTS && param != JIM_SAMPLER_LOOP) {
        return;
    }
    const int32_t coarse = length >> 7 > 1 ? length >> 7 : 1, fine = length >> 12 > 1 ? length >> 12 : 1;
    switch (param) {
    case JIM_SAMPLER_START:
    case JIM_SAMPLER_START_FINE:
        s->start = clamp(s->start + detents * (param == JIM_SAMPLER_START ? coarse : fine), 0, s->end - MIN_REGION);
        s->loop_start = clamp(s->loop_start, s->start, s->end - 1);
        break;
    case JIM_SAMPLER_END:
    case JIM_SAMPLER_END_FINE:
        s->end = clamp(s->end + detents * (param == JIM_SAMPLER_END ? coarse : fine), s->start + MIN_REGION, length);
        s->loop_start = clamp(s->loop_start, s->start, s->end - 1);
        break;
    case JIM_SAMPLER_LOOP_START:
        s->loop_start = clamp(s->loop_start + detents * coarse, s->start, s->end - 1);
        break;
    case JIM_SAMPLER_LOOP:
        s->loop_mode = (uint8_t)clamp(s->loop_mode + detents, 0, 2);
        break;
    case JIM_SAMPLER_TUNE:
        s->semis = (int8_t)clamp(s->semis + detents, -24, 24);
        break;
    case JIM_SAMPLER_CENTS:
        s->cents = (int8_t)clamp(s->cents + detents, -50, 50);
        break;
    default:
        break;
    }
}

static void open_page(sampler *s, unsigned page)
{
    if (page == s->page) {
        return;
    }
    if (s->rec.state != JIM_SAMPLE_REC_OFF) {
        finish(s);
    }
    s->page = (uint8_t)page;
    if (s->page == JIM_SAMPLER_PAGE_SAMPLING) {
        share_gain(s);
    }
}

/* The owner (2026-12-05): the sampling page samples the mic or the line in. With an input module as the input (the
 * library), the module's page is where a sample comes from: the input heard is asked for, and the host shows its page
 * (ADR 0012: the shell follows `monitor`); what it gives comes back as this instrument's sample. */
static int module_input(const sampler *s)
{
    return s->input && s->input->state->route == JIM_ROUTE_NONE; /* the input makes its own sound (the library) */
}

static void want_input(sampler *s)
{
    if (!module_input(s)) {
        open_page(s, JIM_SAMPLER_PAGE_SAMPLING);
    } else {
        (void)jim_input_monitor(s->input, 1);
    }
}

/* The channel's expression (T2), as the core has it now (the expression service, jim/module.h): taken
 * when its serial moved. A call of its own, so handle_event() carries only the check. */
static __attribute__((noinline)) void restyle(sampler *s)
{
    follow(s, JIM_EXPRESSION_FOLLOW(&s->shared, s->style.state));
}

static void handle_event(void *state, const jim_event *e)
{
    sampler *s = state;
    if (jim_expression_changed(&s->style)) {
        restyle(s);
    }
    switch (e->type) {
    case JIM_EVENT_NOTE_ON:
        if (s->page == JIM_SAMPLER_PAGE_SAMPLING) {
            if (s->rec.state == JIM_SAMPLE_REC_OFF && s->rec.data) { /* a key held: record (from the threshold) */
                cut_all(s);
                s->rec.frames = 0;
                s->rec.peak = 0;
                s->rec.state = JIM_SAMPLE_REC_WAITING;
                s->rec_note = e->note;
            }
        } else {
            follow(s, jim_voices_note_on_id(&s->shared, e->note, e->velocity ? e->velocity : 1u, JIM_NOTE_ID(e)));
        }
        break;
    case JIM_EVENT_NOTE_OFF:
        if (s->rec.state != JIM_SAMPLE_REC_OFF && e->note == s->rec_note) {
            finish(s);
        } else {
            follow(s, jim_voices_note_off_id(&s->shared, e->note, JIM_NOTE_ID(e)));
        }
        break;
    case JIM_EVENT_EXPRESSION: /* a note's own bend and pressure (E314, E326): the shared voices play both */
        jim_voices_express(&s->shared, e->velocity, e->note, e->param, e->value);
        follow(s, 0);
        break;
    case JIM_EVENT_BEND:
        jim_voices_bend(&s->shared, e->value);
        break;
    case JIM_EVENT_TURN:
        turn(s, e->param, e->value);
        break;
    case JIM_EVENT_PARAM:
        if (e->param == JIM_SAMPLER_LOOP) { /* a value set by the host (a preset's): 0, Q15_MAX / 2, Q15_MAX */
            s->loop_mode = (uint8_t)clamp((e->value * 2 + Q15_MAX / 2) / Q15_MAX, 0, 2);
        }
        break;
    case JIM_EVENT_TAP:
        s->zoom_param = 0; /* another control: the auto-zoom eases back */
        if (e->param == 3u && s->page == JIM_SAMPLER_PAGE_SOUND) {
            want_input(s);
        } else if (e->param == 7u && s->page == JIM_SAMPLER_PAGE_SOUND) {
            s->reverse = !s->reverse;
        } else if (e->param == 0u && s->page == JIM_SAMPLER_PAGE_SAMPLING) {
            open_page(s, JIM_SAMPLER_PAGE_SOUND);
        }
        break;
    case JIM_EVENT_KEY:
        s->zoom_param = 0;
        if (e->param == JIM_MKEY_MIC && e->velocity) { /* the mic key: the sampling page, or back */
            open_page(s, s->page == JIM_SAMPLER_PAGE_SOUND ? JIM_SAMPLER_PAGE_SAMPLING : JIM_SAMPLER_PAGE_SOUND);
        }
        break;
    case JIM_EVENT_STOP: /* every voice released (the shared voice's STOP), the held notes forgotten */
        follow(s, jim_voices_stop(&s->shared));
        break;
    default:
        break;
    }
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *left, q31 *right, uint32_t frames)
{
    sampler *s = state;
    if (jim_expression_changed(&s->style)) {
        /* the settings only (a shallow call: process()'s stack is counted): what a change leaves for the voices (a
         * play mode changed lets them all go, a unison voice moved) is theirs at the next control tick, and the news
         * is still there for the next event's follow() */
        (void)JIM_EXPRESSION_FOLLOW(&s->shared, s->style.state);
    }
    if (s->input && s->input->state->route != s->seen_route) { /* the input changed: an input module isn't sampled */
        s->seen_route = s->input->state->route;
        if (module_input(s) && s->page == JIM_SAMPLER_PAGE_SAMPLING && s->rec.state == JIM_SAMPLE_REC_OFF) {
            open_page(s, JIM_SAMPLER_PAGE_SOUND);
        }
    }
    if (s->page == JIM_SAMPLER_PAGE_SAMPLING || s->rec.state != JIM_SAMPLE_REC_OFF) {
        jim_sample_record(&s->rec, in_left, in_right, frames); /* the meter, and the recording once a key is held */
        if (s->rec.state == JIM_SAMPLE_REC_FULL) {
            finish(s);
        }
    }
    s->clock += frames; /* the screen's clock (the auto-zoom): frames heard */
    for (uint32_t n = 0; n < frames; n++) {
        left[n] = 0;
    }
    if (s->awake == 0u) { /* nothing playing: the grid and the bend move on */
        s->tick_pos += frames;
        while (s->tick_pos >= TICK) {
            s->tick_pos -= TICK;
            jim_voices_tick(&s->shared);
        }
        s->due = (s->tick_pos & (STEP - 1u)) == 0u;
        for (uint32_t n = 0; n < frames; n++) {
            right[n] = 0;
        }
        return;
    }
    unsigned sounding = 0;
    uint32_t done = 0;
    while (done < frames) {
        uint32_t span = STEP - (s->tick_pos & (STEP - 1u));
        span = span < frames - done ? span : frames - done;
        const uint32_t due = s->due, awake = s->awake;
        s->due = 0;
        for (unsigned i = 0; i < VOICES; i++) {
            voice *v = &s->voices[i];
            if (!(awake & (1u << i))) {
                continue;
            }
            if (due && (v->active || v->restart)) { /* a step boundary (a tick's first or middle): its ramp */
                step(s, i, STEP, TICK - s->tick_pos);
            }
            if (v->active) {
                render(s, v, left + done, span);
                sounding++;
            }
        }
        done += span;
        s->tick_pos += span;
        if (s->tick_pos == TICK) {
            s->tick_pos = 0;
            control_tick(s);
        }
        s->due = (s->tick_pos & (STEP - 1u)) == 0u; /* the next span starts a step */
    }
    if (sounding == 0u) {
        for (uint32_t n = 0; n < frames; n++) {
            right[n] = 0;
        }
        return;
    }
    /* The bus (the drumsynth's knee, E98): the half-scale sum s as u - 4/27 u^3 of 4/3 s, so 2 s for small levels. */
    for (uint32_t n = 0; n < frames; n++) {
        const q31 g = q31_mul_q31(left[n], 0x55555555);
        left[n] = right[n] = q31_soft_clip(q31_add_sat(g, g));
    }
}

/* ---- set-up, presets ---- */

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    sampler *s = state;
    s->input = config ? config->input : 0;
    s->seen_route = s->input ? s->input->state->route : 0;
    uint32_t capacity = 0;
    if (config->bulk && config->bulk_bytes >= 4096u) {
        /* frames f fit when (f + 1) x 2 + (f >> 8) + 1 <= bytes */
        capacity = (config->bulk_bytes - 3u) / 2u;
        capacity = capacity > JIM_SAMPLER_CAPACITY ? JIM_SAMPLER_CAPACITY : capacity;
        while (capacity && (capacity + 1u) * 2u + (capacity >> JIM_SAMPLE_PEAK_SHIFT) + 1u > config->bulk_bytes) {
            capacity -= 256u < capacity ? 256u : capacity;
        }
    }
    s->capacity = capacity;
    s->data = capacity ? (int16_t *)config->bulk : 0;
    s->peaks = capacity ? (uint8_t *)config->bulk + (capacity + 1u) * 2u : 0;
    s->rec.data = s->data;
    s->rec.peaks = s->peaks;
    s->rec.capacity = capacity;
    s->gain_db = 0;
    s->rec.gain = jim_sample_gain_db(0);
    s->threshold = 0;
    s->rec.threshold = 0;
    s->end = MIN_REGION;
    jim_voices_init(&s->shared);
    jim_voices_expressive(&s->shared, &s->expression); /* E326 */
    jim_expression_open(&s->style, config ? config->expression : 0);
}

static JIM_COLD uint32_t save(const void *state, void *out, uint32_t max)
{
    const sampler *s = state;
    if (s->rec.state != JIM_SAMPLE_REC_OFF || max < sizeof(saved)) {
        return 0;
    }
    saved *o = out;
    *o = (saved){ s->length, s->start, s->end, s->loop_start, s->semis, s->cents, s->reverse, s->gain_db, s->threshold,
                  { 0, 0, 0 } };
    return sizeof(saved);
}

static JIM_COLD int load(void *state, const void *in, uint32_t bytes, uint16_t version)
{
    sampler *s = state;
    if (!in) { /* a sample on its own (the library's): `bytes` of it in bulk, played whole; a proposal to the host */
        s->length = bytes / 2u > s->capacity ? s->capacity : bytes / 2u;
        s->length = s->length < (uint32_t)MIN_REGION ? 0u : s->length;
        s->start = 0;
        s->end = s->length ? (int32_t)s->length : MIN_REGION;
        s->loop_start = 0;
        if (s->data) {
            s->data[s->length] = s->length ? s->data[s->length - 1u] : 0;
        }
        s->peaks_valid = 0;
        s->version++;
        return 0;
    }
    if (version != 1u || bytes != sizeof(saved)) {
        return -1;
    }
    const saved *i = in;
    s->length = i->length > s->capacity ? s->capacity : i->length;
    const int32_t length = (int32_t)s->length;
    if (length < MIN_REGION) {
        s->length = 0;
        s->start = 0;
        s->end = MIN_REGION;
    } else {
        s->end = clamp(i->end, MIN_REGION, length);
        s->start = clamp(i->start, 0, s->end - MIN_REGION);
    }
    s->loop_start = clamp(i->loop_start, s->start, s->end - 1);
    s->semis = (int8_t)clamp(i->semis, -24, 24);
    s->cents = (int8_t)clamp(i->cents, -50, 50);
    s->reverse = i->reverse ? 1u : 0u;
    s->gain_db = (uint8_t)clamp(i->gain_db, 0, 24);
    share_gain(s);
    s->threshold = (uint8_t)clamp(i->threshold, 0, THRESHOLDS - 1);
    s->rec.threshold = thresholds[s->threshold];
    if (s->data) {
        s->data[s->length] = s->length ? s->data[s->length - 1u] : 0; /* the guard */
    }
    s->peaks_valid = 0; /* the host filled bulk: idle() works the peaks out */
    s->version++;
    return 0;
}

static JIM_COLD uint32_t bulk_used(const void *state)
{
    return ((const sampler *)state)->length * 2u;
}

/* ---- the screen ---- */

/* The auto-zoom (the owner, 2026-12-06): while start or end is being turned, the view closes in on it. A coarse turn
 * shows the region at 70% of the width; a fine one (shift) a window of max(region / 16, 10 ms) centred on the point
 * moved. 1.5 s without such a turn, or another control used, and it goes back to the whole recording. */
static JIM_COLD int zooming(const sampler *s)
{
    return s->zoom_param != 0u && s->clock - s->zoom_at < ZOOM_HOLD && s->length >= (uint32_t)MIN_REGION;
}

static JIM_COLD void zoom_target(const sampler *s, int32_t *lo, int32_t *hi)
{
    const int32_t length = (int32_t)s->length;
    *lo = 0;
    *hi = length;
    if (!zooming(s)) {
        return;
    }
    const unsigned param = s->zoom_param - 1u;
    const int32_t region = s->end - s->start;
    int32_t width, centre;
    if (param == JIM_SAMPLER_START || param == JIM_SAMPLER_END) {
        width = region * 10 / 7;
        centre = s->start + region / 2;
    } else {
        width = region / 16 > ZOOM_FINE_MIN ? region / 16 : ZOOM_FINE_MIN;
        centre = param == JIM_SAMPLER_START_FINE ? s->start : s->end;
    }
    if (width >= length) {
        return;
    }
    int32_t l = centre - width / 2;
    l = l < 0 ? 0 : l + width > length ? length - width : l;
    *lo = l;
    *hi = l + width;
}

static JIM_COLD int32_t distance(int32_t a, int32_t b)
{
    return a > b ? a - b : b - a;
}

/* The view eases towards its target: half the distance every ZOOM_EASE frames heard, landing within a frame a
 * column. A new recording shows whole at once. */
static JIM_COLD void ease(sampler *s, int recording)
{
    int32_t lo, hi;
    zoom_target(s, &lo, &hi);
    uint32_t elapsed = s->clock - s->eased_at;
    s->eased_at = s->clock;
    if (recording || (uint8_t)s->version != s->view_version || s->view_hi <= s->view_lo) {
        s->view_version = (uint8_t)s->version;
        s->view_lo = lo;
        s->view_hi = hi;
        s->ease_carry = 0;
        return;
    }
    if (s->view_lo == lo && s->view_hi == hi) {
        s->ease_carry = 0;
        return;
    }
    if (s->ease_carry == 0u) { /* it was still (and idle() isn't called while nothing moves): the first step now */
        elapsed = ZOOM_EASE;
    }
    s->ease_carry += elapsed;
    uint32_t steps = s->ease_carry / ZOOM_EASE;
    s->ease_carry = s->ease_carry % ZOOM_EASE + 1u; /* + 1: moving (0 means still) */
    steps = steps > 32u ? 32u : steps;
    for (uint32_t k = 0; k < steps; k++) {
        s->view_lo += (lo - s->view_lo) / 2;
        s->view_hi += (hi - s->view_hi) / 2;
    }
    const int32_t near = (hi - lo) / (int32_t)OVERVIEW > 1 ? (hi - lo) / (int32_t)OVERVIEW : 1;
    if (distance(s->view_lo, lo) <= near && distance(s->view_hi, hi) <= near) {
        s->view_lo = lo;
        s->view_hi = hi;
        s->ease_carry = 0;
    }
}

/* Each column's highest and lowest sample over frames lo..hi of `length`: from the peak bytes where a column spans a
 * peak's 256 frames or more, from the samples themselves where it is narrower (zoomed in). */
static JIM_COLD void overview(sampler *s, int32_t lo, int32_t hi, uint32_t length)
{
    const uint32_t span = hi > lo ? (uint32_t)(hi - lo) : 0u;
    for (uint32_t c = 0; c < OVERVIEW; c++) {
        uint32_t f0 = (uint32_t)lo + c * span / OVERVIEW, f1 = (uint32_t)lo + (c + 1u) * span / OVERVIEW;
        f1 = f1 > f0 ? f1 : f0 + 1u;
        f1 = f1 > length ? length : f1;
        int32_t most = 0, least = 0;
        if (f1 - f0 >= JIM_SAMPLE_PEAK_FRAMES || !s->data) {
            for (uint32_t b = f0 >> JIM_SAMPLE_PEAK_SHIFT; s->peaks && f1 > f0 && b <= (f1 - 1u) >> JIM_SAMPLE_PEAK_SHIFT; b++) {
                most = s->peaks[b] > most ? s->peaks[b] : most;
            }
            most >>= 1; /* |s| >> 7 as s >> 8 */
            least = -most;
        } else {
            for (uint32_t f = f0; f < f1; f++) {
                const int32_t v = s->data[f] >> 8;
                most = v > most ? v : most;
                least = v < least ? v : least;
            }
        }
        s->over_hi[c] = (int8_t)(most > 127 ? 127 : most);
        s->over_lo[c] = (int8_t)(least < -128 ? -128 : least);
    }
}

/* Main loop: the peaks of a loaded recording (a stretch a call), and the overview the screen draws. */
static JIM_COLD void idle(void *state)
{
    sampler *s = state;
    s->meter = s->rec.meter;
    s->rec.meter = 0;
    const int recording = s->rec.state == JIM_SAMPLE_REC_ON || s->rec.state == JIM_SAMPLE_REC_FULL;
    if (!recording && s->rec.state == JIM_SAMPLE_REC_OFF && s->peaks_valid < s->length && s->data) {
        uint32_t from = s->peaks_valid, to = from + PEAKS_PER_IDLE;
        to = to > s->length ? s->length : to;
        for (uint32_t b = from >> JIM_SAMPLE_PEAK_SHIFT; (b << JIM_SAMPLE_PEAK_SHIFT) < to; b++) {
            const uint32_t b0 = b << JIM_SAMPLE_PEAK_SHIFT, b1 = b0 + JIM_SAMPLE_PEAK_FRAMES;
            int32_t most = 0;
            for (uint32_t f = b0; f < b1 && f < s->length; f++) {
                const int32_t a = s->data[f] < 0 ? -s->data[f] : s->data[f];
                most = a > most ? a : most;
            }
            s->peaks[b] = (uint8_t)((most >> 7) > 255 ? 255 : most >> 7);
        }
        s->peaks_valid = to;
        s->drawn_version = s->version - 1u; /* draw again */
    }
    ease(s, recording);
    if (!recording && s->drawn_version == s->version && s->drawn_lo == s->view_lo && s->drawn_hi == s->view_hi) {
        return;
    }
    overview(s, recording ? 0 : s->view_lo, recording ? (int32_t)s->rec.frames : s->view_hi,
             recording ? s->rec.frames : s->length);
    s->drawn_version = s->version;
    s->drawn_lo = s->view_lo;
    s->drawn_hi = s->view_hi;
}

static JIM_COLD int animating(const void *state)
{
    const sampler *s = state;
    /* while a loaded recording's peaks are still being worked out (idle(), a stretch a frame), frames keep coming; and
     * while the view is zoomed or easing (the auto-zoom's time runs out unseen otherwise) */
    int32_t lo, hi;
    zoom_target(s, &lo, &hi);
    return s->page == JIM_SAMPLER_PAGE_SAMPLING || s->peaks_valid < s->length || jim_sampler_voices_sounding(state) != 0u ||
           zooming(s) || s->view_lo != lo || s->view_hi != hi;
}

/* "1.23 s" from frames. */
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

/* Where a frame falls across the view lo..hi drawn w wide (outside the view: left of x0 or right of x0 + w). */
static JIM_COLD int frame_x(int32_t frame, int32_t lo, int32_t hi, int x0, int w)
{
    return hi > lo ? x0 + (int)((frame - lo) * w / (hi - lo)) : x0;
}

/* A frame's place in the recording, 0-1000: a block's gauge (none without a recording). */
static JIM_COLD int gauge_at(const sampler *s, int32_t frame)
{
    return s->length >= (uint32_t)MIN_REGION ? (int)(frame * 1000 / (int32_t)s->length) : -1;
}

/* The tune as one value: "-5", "+7 -12 ct". */
static JIM_COLD void tune_text(const sampler *s, char *text, int max)
{
    signed_text(text, max, s->semis, "");
    if (s->cents) {
        char ct[12];
        signed_text(ct, sizeof ct, s->cents, " ct");
        jim_str_append(text, max, " ");
        jim_str_append(text, max, ct);
    }
}

/* A block's words and gauge (the core's standard page: docs/further-reading/plans/ui-kit.md, "Blocks"); the parameters are the page
 * shown's (`controls`): "0.41 s", "ping-pong", "-5", "-51 db". */
static JIM_COLD int show(const void *state, uint32_t param, char *text, uint32_t max)
{
    const sampler *s = state;
    const int m = (int)max;
    if (s->page == JIM_SAMPLER_PAGE_SAMPLING) {
        if (param == JIM_SAMPLER_THRESHOLD) {
            if (s->threshold) {
                signed_text(text, m, (int32_t)s->threshold * 3 - 63, " db");
            } else {
                jim_str_copy(text, m, "off");
            }
            return s->threshold * 1000 / (THRESHOLDS - 1);
        }
        if (param == JIM_SAMPLER_GAIN) {
            signed_text(text, m, s->gain_db, " db");
            return s->gain_db * 1000 / 24;
        }
        return -2;
    }
    static const char *const loops[3] = { "off", "loop", "ping-pong" };
    switch (param) {
    case JIM_SAMPLER_START:
    case JIM_SAMPLER_START_FINE:
        seconds(text, m, (uint32_t)s->start);
        return gauge_at(s, s->start);
    case JIM_SAMPLER_END:
    case JIM_SAMPLER_END_FINE:
        seconds(text, m, (uint32_t)s->end);
        return gauge_at(s, s->end);
    case JIM_SAMPLER_LOOP:
        jim_str_copy(text, m, loops[s->loop_mode < 3u ? s->loop_mode : 0]);
        return -1;
    case JIM_SAMPLER_LOOP_START:
        seconds(text, m, (uint32_t)s->loop_start);
        return gauge_at(s, s->loop_start);
    case JIM_SAMPLER_TUNE:
        tune_text(s, text, m);
        return -1;
    case JIM_SAMPLER_CENTS:
        signed_text(text, m, s->cents, " ct");
        return (s->cents + 50) * 10;
    default:
        return -2;
    }
}

/* The encoders' values in the record as their blocks show them ("sampler.start": "0.41 s"), whichever layer the
 * encoders reach: what sessions ask for. Each over its block, under the picture. */
static JIM_COLD void note_values(const sampler *s, const char *const *names, const uint32_t *params, int count, int x0,
                                 int y1, int w)
{
    char text[24];
    for (int i = 0; i < count; i++) {
        (void)show(s, params[i], text, sizeof text);
        jim_ui_note(names[i], text, x0 + (int)(params[i] % JIM_ENCODER_COUNT) * w / JIM_ENCODER_COUNT, y1,
                    w / JIM_ENCODER_COUNT, JIM_GLYPH_H);
    }
}

/* The sampling page's picture: what it is doing, the input's level with the threshold on it, the time used. */
static JIM_COLD void sampling_visual(const sampler *s, const jim_canvas *c, int x0, int y0, int x1, int y1)
{
    const int w = x1 - x0;
    char text[32];
    const char *status = s->rec.state == JIM_SAMPLE_REC_WAITING ? "waiting for sound"
                         : s->rec.state == JIM_SAMPLE_REC_OFF  ? "hold a key to sample"
                                                               : "recording";
    jim_text(c, x0, y0 + 2, 2, status, s->rec.state == JIM_SAMPLE_REC_OFF ? JIM_UI_TEXT : JIM_UI_ACCENT);
    jim_ui_note("sampler.status", status, x0, y0 + 2, jim_text_width(2, status), 2 * JIM_GLYPH_H);
    const int hy = y0 + 2 + 2 * JIM_GLYPH_H + 4;
    if (!s->capacity) {
        jim_text(c, x0, hy, 1, "no memory", JIM_UI_ACCENT);
        jim_ui_note("sampler.memory", "none", x0, hy, w, JIM_GLYPH_H);
    } else if (s->rec.state == JIM_SAMPLE_REC_OFF) { /* the owner (2026-12-04): which input it samples is shift + mic's */
        static const char change[] = "shift + mic: change input";
        jim_text(c, x0, hy, 1, change, JIM_UI_DIM);
        jim_ui_note("sampler.input_hint", change, x0, hy, jim_text_width(1, change), JIM_GLYPH_H);
    }

    /* the input's level, the threshold a mark on it in its encoder's colour (white) */
    const int mh = 10, my = y1 - 3 - JIM_GLYPH_H - 7 - mh;
    jim_frame(c, x0, my, x1, my + mh, JIM_UI_LINE);
    const int32_t meter = s->meter > s->rec.meter ? s->meter : s->rec.meter;
    jim_fill(c, x0 + 1, my + 1, x0 + 1 + (w - 2) * meter / 32767, my + mh - 1, JIM_UI_TEXT);
    if (s->threshold) {
        const int tx = x0 + 1 + (w - 2) * s->threshold / (THRESHOLDS - 1);
        jim_fill(c, tx, my - 3, tx + 2, my + mh + 3, jim_ui_encoder_colour(JIM_ENCODER_3));
    }
    jim_ui_note("sampler.meter", "", x0, my, w, mh);

    /* the time used: a line, and its words at the right */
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
    jim_ui_note("sampler.time", text, x1 - tw, ty, tw, JIM_GLYPH_H);

    static const char *const names[2] = { "sampler.threshold", "sampler.gain" };
    static const uint32_t params[2] = { JIM_SAMPLER_THRESHOLD, JIM_SAMPLER_GAIN };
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

/* The page's picture, over the encoders' blocks (the kit's page, docs/further-reading/plans/ui-kit.md, "Blocks"): the recording, or
 * the part the auto-zoom shows, its region bright, the rest dim; the region's ends blue and green, the loop's start
 * white under it, the playheads; the sampling page's level and time. Records "sampler.page", the view, and each
 * value the blocks show ("sampler.start": "0.41 s"). */
static JIM_COLD void visual(const void *state, const jim_canvas *c, int x0, int y0, int x1, int y1)
{
    const sampler *s = state;
    jim_ui_note("sampler.page", s->page == JIM_SAMPLER_PAGE_SAMPLING ? "sampling" : "sound", x0, y0, 1, 1);
    if (s->page == JIM_SAMPLER_PAGE_SAMPLING) {
        sampling_visual(s, c, x0, y0, x1, y1);
        return;
    }
    const int w = x1 - x0;
    static const char *const names[4] = { "sampler.start", "sampler.end", "sampler.loop", "sampler.tune" };
    static const uint32_t params[4] = { JIM_SAMPLER_START, JIM_SAMPLER_END, JIM_SAMPLER_LOOP, JIM_SAMPLER_TUNE };
    note_values(s, names, params, 4, x0, y1, w);
    jim_ui_note("sampler.reverse", s->reverse ? "on" : "off", x0, y0, 1, 1);
    if (s->length == 0u) {
        empty_visual(c, x0, y0, x1, y1);
        return;
    }
    const int top = y0 + 5, height = y1 - y0 - 12, mid = top + height / 2;
    char text[32];
    const int32_t lo = s->view_hi > s->view_lo ? s->view_lo : 0, hi = s->view_hi > s->view_lo ? s->view_hi : (int32_t)s->length;
    const int sx = frame_x(s->start, lo, hi, x0, w), ex = frame_x(s->end, lo, hi, x0, w);
    for (int x = x0; x < x1; x++) { /* each column the highest and lowest sample in it */
        const unsigned col = (unsigned)(x - x0) * OVERVIEW / (unsigned)w;
        const int yh = mid - s->over_hi[col] * (height / 2) / 128, yl = mid - s->over_lo[col] * (height / 2) / 128;
        jim_fill(c, x, yh, x + 1, yl + 1, x >= sx && x < ex ? JIM_UI_TEXT : JIM_UI_LINE);
    }
    if (sx >= x0 && sx < x1) {
        jim_fill(c, sx, top - 4, sx + 1, top + height + 4, jim_ui_encoder_colour(JIM_ENCODER_1));
    }
    if (ex > x0 && ex <= x1) {
        jim_fill(c, ex - 1, top - 4, ex, top + height + 4, jim_ui_encoder_colour(JIM_ENCODER_2));
    }
    if (s->loop_mode) {
        const int lx = frame_x(s->loop_start, lo, hi, x0, w);
        const int l0 = lx < x0 ? x0 : lx, l1 = ex > x1 ? x1 : ex;
        if (l1 > l0) {
            jim_fill(c, l0, top + height + 2, l1, top + height + 4, jim_ui_encoder_colour(JIM_ENCODER_3));
        }
    }
    for (unsigned v = 0; v < VOICES; v++) { /* the playheads */
        if (s->voices[v].active) {
            const int px = frame_x(s->voices[v].play.head.index, lo, hi, x0, w);
            if (px >= x0 && px < x1) {
                jim_fill(c, px, top, px + 1, top + height, JIM_UI_ACCENT);
            }
        }
    }
    if (s->reverse) { /* orange's shift click: played backwards, said at the top right */
        static const char rev[] = "<- reverse";
        jim_text(c, x1 - jim_text_width(1, rev), y0, 1, rev, JIM_UI_ACCENT);
    }
    /* what the view shows, for `expect ui`: the whole recording, or the stretch zoomed in on */
    if (lo == 0 && hi == (int32_t)s->length) {
        jim_str_copy(text, sizeof text, "whole");
    } else {
        char t[12];
        seconds(text, sizeof text, (uint32_t)lo);
        seconds(t, sizeof t, (uint32_t)hi);
        jim_str_append(text, sizeof text, " - ");
        jim_str_append(text, sizeof text, t);
    }
    jim_ui_note("sampler.view", text, x0, top, w, height);
    const unsigned zoom = zooming(s) ? s->zoom_param - 1u : 99u;
    jim_ui_note("sampler.zoom", zoom == 99u ? "off" : zoom == JIM_SAMPLER_START || zoom == JIM_SAMPLER_END ? "coarse" : "fine",
                x0, top, 1, 1);
    seconds(text, sizeof text, s->length);
    jim_ui_note("sampler.length", text, x0, top, w, height);
}

/* ---- the pages' controls ---- */

static const jim_key_help sound_keys[] = { { JIM_MKEY_MIC, "sample", 0 }, { 0, 0, 0 } };
static const jim_key_help sampling_keys[] = { { JIM_MKEY_MIC, "back", 0 }, { 0, 0, 0 } };

static const jim_param_info sound_params[JIM_PARAM_COUNT] = {
    { "start", 0 }, { "end", 0 }, { "loop", 0 }, { "tune", 0 },
    { "start fine", 0 }, { "end fine", 0 }, { "loop start", 0 }, { "fine tune", 0 },
};
static const char *const sound_taps[JIM_TAP_COUNT] = { 0, 0, 0, "sample", 0, 0, 0, "reverse" };
static const char *const sound_help[JIM_HELP_LINES] = { "a key plays the sample", "c4 plays it as recorded", 0, 0 };

static const jim_param_info sampling_params[JIM_PARAM_COUNT] = {
    { 0, 0 }, { 0, 0 }, { "threshold", 0 }, { "gain", 0 }, { 0, 0 }, { 0, 0 }, { 0, 0 }, { 0, 0 },
};
static const char *const sampling_taps[JIM_TAP_COUNT] = { "back", 0, 0, 0, 0, 0, 0, 0 };
static const char *const sampling_help[JIM_HELP_LINES] = { "hold a key: record while held", "shift + mic: the input",
                                                           0, 0 };

static const jim_controls pages[2] = {
    { sound_params, sound_taps, 0xFFu, sound_help, sound_keys },
    { sampling_params, sampling_taps, 0xFFu, sampling_help, sampling_keys },
};

static JIM_COLD const jim_controls *controls(const void *state)
{
    return &pages[((const sampler *)state)->page ? 1 : 0];
}

/* ---- for tests and tools ---- */

JIM_COLD uint32_t jim_sampler_length(const void *state)
{
    return ((const sampler *)state)->length;
}

JIM_COLD unsigned jim_sampler_page(const void *state)
{
    return ((const sampler *)state)->page;
}

JIM_COLD unsigned jim_sampler_recording(const void *state)
{
    return ((const sampler *)state)->rec.state;
}

JIM_COLD unsigned jim_sampler_voices_sounding(const void *state)
{
    const sampler *s = state;
    unsigned n = 0;
    for (unsigned v = 0; v < VOICES; v++) {
        n += s->voices[v].active;
    }
    return n;
}

JIM_COLD void jim_sampler_region(const void *state, int32_t *start, int32_t *end, int32_t *loop_start)
{
    const sampler *s = state;
    *start = s->start;
    *end = s->end;
    *loop_start = s->loop_start;
}

JIM_COLD void jim_sampler_view(const void *state, int32_t *lo, int32_t *hi)
{
    const sampler *s = state;
    *lo = s->view_lo;
    *hi = s->view_hi;
}

const jim_module jim_engine_sampler = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_SYNTH,
    .id = "org.jimos.sampler",
    .name = "sampler",
    .state_size = sizeof(sampler),
    .state_align = _Alignof(sampler),
    .bulk_size = BULK_BYTES,
    .keys = JIM_MKEY_BIT(JIM_MKEY_MIC),
    .endless = 0xFFu, /* all eight: the module keeps them (the loop too, a step a detent), so both pages agree */
    .params = {
        { "start", 0 }, { "end", 0 }, { "loop", 0 }, { "tune", 0 },
        { "start fine", 0 }, { "end fine", 0 }, { "loop start", 0 }, { "fine tune", 0 },
    },
    .taps = { 0, 0, 0, "sample", 0, 0, 0, "reverse" },
    .help = { "a key plays the sample", "c4 plays it as recorded" }, /* notes only (ui-kit.md) */
    .key_help = sound_keys,
    .state_version = 1,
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
