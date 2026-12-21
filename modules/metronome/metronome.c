/*
 * The metronome: the clock slot's module (ADR 0009; issue #43; the OP-1 guide 10.1-10.3, p. 32).
 *
 * The tempo: blue turns it a BPM a detent, shift + blue a tenth (10.2); the tempo key pressed on its page taps it:
 * the average of the last four intervals, rounded to a whole BPM, a gap of over 2 s starting again. 40-300 BPM (the
 * owner). Green sets the beats a bar. It asks the core for them (ADR 0012: SET_TEMPO, SET_METER); the core's
 * counter (core/os/src/clock.c) does the arithmetic and every module reads the result in the shared state.
 *
 * The click (10.3): it sounds while the transport runs (the state's `running`: play and stop are the host's, on every
 * page); orange is its level, all the way down off, and pressing orange turns it off and on again, the level kept (the
 * owner, 2026-12-07: white groove, orange click; the pitch stays C6).
 * A short sine with a fast decay (7.5 ms) on every beat, starting on the beat's exact frame, the bar's first
 * beat an octave up and louder. It goes to every output (the owner, ADR 0009): the host adds it after the master.
 *
 * Tap timing: the module counts the frames it has been asked for, and a tap arrives between blocks, so a tap is timed
 * to the block (2.9 ms on the unit); four averaged. The tempo's division is idle()'s, in the main loop, before the
 * page's next frame (taps come from its page): nothing on the audio path divides.
 *
 * Groove (the owner, 2026-12-05; ADR 0014): white turns the song's groove amount (the middle none), shift + white
 * picks the groove. The page asks the core (SET_GROOVE); the core keeps the groove in its state and every sequencer
 * reads it there (jim/dsp/groove.h). The page draws the core's table, so it shows what the sequencers will play.
 *
 * Sync (issue #73; the guide, 10.4-10.6), shift + green: free, send or follow, over USB MIDI (the midi service).
 *   send    while the transport runs, a clock every 4 ticks (24 a quarter note) from the audio path, on the tick's
 *           chunk; start when it starts at the song's start, continue elsewhere, stop when it stops. The core sends
 *           them in its main loop, so each goes out up to a pass late.
 *   follow  start: the song's start, the transport running from the next clock (MIDI's rule: that clock is the first
 *           beat); continue: running from the next clock where it is; stop; song position: there. The tempo is the
 *           last four beats' clocks' average (a message's time is the block it arrived in), steered each beat
 *           by how far the transport's tick is from the clocks' count: half of the gap made up over the next beat,
 *           a gap of over half a beat jumped. Turning or tapping the tempo does nothing while clocks come ("ext" on the
 *           page); with none for 0.5 s the tempo stays where it was. Nothing is sent while following.
 */
#include "jim/engines/metronome.h"

#include <stddef.h>

#include "jim/dsp/groove.h"
#include "jim/dsp/osc_sine.h"
#include "jim/dsp/tick.h"
#include "jim/gfx.h"
#include "jim/ui.h"

#define BPM_MIN 4000u
#define BPM_MAX 30000u
#define FRAMES_X100_A_MINUTE 264600000u /* 60 s * 44100 * 100: bpm_x100 = this / frames a beat */
#define CLICK_FRAMES 1764u              /* 40 ms */
#define DECAY 2141041050                /* 0.997 a frame, Q31: 7.5 ms; 40 ms on it is down 46 dB */
#define METERS 6u
#define CLICK_NOTE 84u                  /* C6; the bar's first an octave up */
#define CLOCK_TICKS (JIM_PPQN / 24u)    /* ticks a MIDI clock: 4 */

static const char *const meter_names[METERS + 1] = { "2/4", "3/4", "4/4", "5/4", "6/4", "7/4", 0 };
static const char *const sync_names[JIM_METRONOME_SYNCS + 1] = { "free", "send", "follow", 0 };

typedef struct metronome_state {
    const jim_transport_service *ts;    /* the transport service (ADR 0020): its requests */
    const jim_transport_status *shared; /* its state (ADR 0012) */
    const jim_clock *clock;  /* the core's: the ticks (in the state's transport) */
    uint16_t bpm_x100;       /* the tempo asked for, as the state had it at the last block (or as just asked) */
    uint8_t beats_per_bar;
    uint8_t groove_type;     /* the groove asked for, as the state had it at the last block (or as just asked) */
    int8_t groove_amount;
    q15 level;
    uint8_t muted;           /* orange pressed: the click off, its level kept */
    uint32_t increment;      /* the click's phase step, and the accent's */
    uint32_t accent_increment;
    /* the click sounding */
    jim_phase phase;
    uint32_t step;
    q31 env;
    uint32_t left;           /* frames of it left */
    /* the beat in the bar */
    uint32_t beat;           /* the last beat counted (tick / 96) */
    uint8_t bar_beat;        /* its place in the bar, 0 the first */
    uint8_t counted;         /* beat holds a beat */
    /* taps */
    uint32_t now;            /* frames processed */
    uint32_t last_tap;
    uint8_t tapped;          /* last_tap holds a tap */
    uint32_t intervals[JIM_METRONOME_TAPS];
    uint8_t interval_count;
    volatile uint8_t tap_pending; /* a tap for idle() to turn into a tempo */
    uint8_t shift;           /* shift held: the blocks show the shift layer (the UI kit's page) */
    jim_tick_reader reader;
    /* sync (issue #73) */
    const jim_midi_service *midi;
    jim_midi_reader in;
    uint8_t sync;            /* JIM_METRONOME_SYNC_* */
    uint8_t sent_running;    /* send: running, as last sent */
    uint8_t start_next;      /* follow: start or continue taken: running from the next clock */
    uint8_t playing;         /* follow: running by the clock: its clocks count the song's position */
    uint8_t beats_held;      /* follow: beat_at's beats held */
    uint8_t heard;           /* follow: a clock has come (last_clock holds it) */
    uint8_t pulse;           /* follow: clocks into the beat, 0-23, for the tempo (counted stopped too) */
    uint32_t block_now;      /* the midi service's `now` at this block, and the frames of it done before this call */
    uint32_t into;
    uint32_t last_clock;     /* follow: the frame of the last clock */
    uint32_t clocks;         /* follow: clocks since the song's start, while playing */
    uint32_t beat_at[JIM_METRONOME_SYNC_BEATS + 1]; /* follow: frames of the last beats' first clocks, newest first */
    /* follow: a beat for idle() to steer by, written by the audio path only while idle() isn't reading it (its flag
     * clear): the frames of the last `beats` beats; on the song's count, the tick the clocks say, the transport's
     * tick at the chunk, how long ago the clock came and a tick's frames then (0: not on the count) */
    volatile uint8_t steer_pending, locate_pending;
    uint32_t span, beats;
    uint32_t want_tick, seen_tick, seen_age, seen_fpt_q16;
    uint32_t locate_tick;
} metronome_state;

/* The song's groove (the core's, ADR 0014): this page asks for it, the sequencers play it. What was asked is kept, as
 * the tempo is, so a type and an amount asked in one block both land. */
static void set_groove(metronome_state *s, uint32_t type, int32_t amount)
{
    s->groove_type = (uint8_t)type;
    s->groove_amount = (int8_t)amount;
    (void)jim_transport_groove(s->ts, type, amount);
}

static int running(const metronome_state *s)
{
    return s->clock && s->clock->running;
}

static void set_bpm(metronome_state *s, int32_t bpm_x100)
{
    s->bpm_x100 = (uint16_t)(bpm_x100 < (int32_t)BPM_MIN ? BPM_MIN : bpm_x100 > (int32_t)BPM_MAX ? BPM_MAX : (uint32_t)bpm_x100);
    (void)jim_transport_tempo(s->ts, s->bpm_x100); /* the OP-1's rule: the tape's speed back to 0, a new grid */
}

static uint32_t choice(q15 value, uint32_t n)
{
    /* The host sends floor(i * Q15_MAX / (n - 1)) for the i-th of n: times n - 1 that is i * 2^15 less under 2^15, so
     * rounding by 2^15 gives i back (n < 128), with a multiply and a shift, no division (the audio path calls this). */
    const uint32_t v = value < 0 ? 0u : (uint32_t)value;
    const uint32_t i = (v * (n - 1u) + 16384u) >> 15;
    return i < n ? i : n - 1u;
}

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    metronome_state *s = state;
    s->ts = config ? config->transport : NULL;
    s->shared = s->ts ? s->ts->state : NULL;
    s->clock = s->shared ? &s->shared->clock : NULL;
    s->bpm_x100 = s->shared ? s->shared->tempo_x100 : 12000;
    s->beats_per_bar = s->shared ? s->shared->clock.beats_per_bar : 4;
    s->level = 16384;
    s->increment = jim_note_to_increment(CLICK_NOTE);
    s->accent_increment = jim_note_to_increment(CLICK_NOTE + 12u);
    s->midi = config ? config->midi : NULL;
    jim_midi_open(&s->in, s->midi);
}

/* A tap (the tempo key on its page): the interval since the last goes in; idle() works out the tempo (a division:
 * the main loop's). */
static void tap(metronome_state *s)
{
    if (s->tapped && s->now - s->last_tap <= JIM_METRONOME_TAP_GAP) {
        if (s->now != s->last_tap) {
            for (uint32_t i = JIM_METRONOME_TAPS - 1u; i > 0; i--) {
                s->intervals[i] = s->intervals[i - 1u];
            }
            s->intervals[0] = s->now - s->last_tap;
            if (s->interval_count < JIM_METRONOME_TAPS) {
                s->interval_count++;
            }
            s->tap_pending = 1;
        }
    } else {
        s->interval_count = 0; /* the first tap, or after a pause: start again */
    }
    s->last_tap = s->now;
    s->tapped = 1;
}

/* A tick's frames at rate 1 (the transport's grid, Q16), for locate: tick x grid >> 16 in 32 bits (a module has no
 * 64-bit multiply), the grid's fraction by the tick's halves. */
static JIM_COLD uint32_t tick_frames(const metronome_state *s, uint32_t tick)
{
    jim_transport_status now;
    jim_transport_read(s->ts, &now);
    const uint32_t whole = now.grid_q16 >> 16, part = now.grid_q16 & 0xFFFFu;
    return tick * whole + (tick >> 16) * part + (((tick & 0xFFFFu) * part + 32768u) >> 16);
}

/* Following (issue #73): the song's position moved, and each beat the tempo steered. Main loop. */
static JIM_COLD void follow_idle(metronome_state *s)
{
    if (s->locate_pending) {
        const uint32_t tick = s->locate_tick;
        s->locate_pending = 0;
        (void)jim_transport_locate(s->ts, tick_frames(s, tick));
    }
    if (!s->steer_pending) {
        return;
    }
    const uint32_t span = s->span, beats = s->beats, want = s->want_tick, seen = s->seen_tick, age = s->seen_age;
    const uint32_t fpt = s->seen_fpt_q16;
    s->steer_pending = 0; /* read: the audio path may write the next */
    if (!span || !beats) {
        return;
    }
    int32_t bpm = (int32_t)((FRAMES_X100_A_MINUTE * beats + span / 2u) / span); /* beats <= 4: under 2^31 */
    if (fpt && age < 32768u) { /* where the transport was when the beat's clock came, against where the clocks say */
        const uint32_t back = (age << 16) / fpt;
        const int32_t gap = (int32_t)(want - (seen - back)); /* ticks: more, the transport is behind */
        if (gap > (int32_t)JIM_PPQN / 2 || gap < -(int32_t)JIM_PPQN / 2) {
            (void)jim_transport_locate(s->ts, tick_frames(s, want + back));
        } else {
            bpm += bpm * gap / (int32_t)(2u * JIM_PPQN); /* half of it over the next beat; under 2^21 */
        }
    }
    if (bpm != (int32_t)s->bpm_x100) {
        set_bpm(s, bpm);
    }
}

/* The tapped tempo: 264,600,000 x count / the intervals' sum, to a whole BPM. Main loop. */
static JIM_COLD void idle(void *state)
{
    metronome_state *s = state;
    if (s->sync == JIM_METRONOME_SYNC_FOLLOW) {
        follow_idle(s);
    }
    if (!s->tap_pending) {
        return;
    }
    s->tap_pending = 0;
    const uint32_t count = s->interval_count;
    uint32_t sum = 0;
    for (uint32_t i = 0; i < count; i++) {
        sum += s->intervals[i];
    }
    if (!count || !sum) {
        return;
    }
    const uint32_t frames_x4 = (sum * 4u + count / 2u) / count; /* a beat, x4: sum < 2^19 */
    const uint32_t bpm = (FRAMES_X100_A_MINUTE / 25u + frames_x4 / 2u) / frames_x4;
    set_bpm(s, (int32_t)(bpm * 100u));
}

/* Following a clock that comes: the tempo is the clock's, not the page's. */
static int clocked(const metronome_state *s)
{
    return s->sync == JIM_METRONOME_SYNC_FOLLOW && s->heard && s->in.state &&
           s->in.state->now - s->last_clock < JIM_METRONOME_SYNC_GAP;
}

static void handle_event(void *state, const jim_event *e)
{
    metronome_state *s = state;
    switch (e->type) {
    case JIM_EVENT_TURN:
        if (clocked(s)) {
            break;
        }
        if (e->param == JIM_METRONOME_PARAM_TEMPO) {
            set_bpm(s, (int32_t)s->bpm_x100 + 100 * (int32_t)e->value);
        } else if (e->param == JIM_METRONOME_PARAM_FINE) {
            set_bpm(s, (int32_t)s->bpm_x100 + 10 * (int32_t)e->value);
        }
        break;
    case JIM_EVENT_PARAM:
        if (e->param == JIM_METRONOME_PARAM_METER) {
            s->beats_per_bar = (uint8_t)(2u + choice(e->value, METERS));
            s->counted = 0; /* count the bar again from the ticks */
            (void)jim_transport_meter(s->ts, s->beats_per_bar);
        } else if (e->param == JIM_METRONOME_PARAM_LEVEL) {
            s->level = e->value;
        } else if (e->param == JIM_METRONOME_PARAM_GROOVE) { /* the middle none, -100 to 100: a shift, no division */
            const int32_t amount = ((int32_t)e->value - 16384) * 100 + 8192;
            set_groove(s, s->groove_type, amount >> 14);
        } else if (e->param == JIM_METRONOME_PARAM_GROOVE_TYPE) {
            set_groove(s, choice(e->value, JIM_GROOVE_TYPES), s->groove_amount);
        } else if (e->param == JIM_METRONOME_PARAM_SYNC) {
            s->sync = (uint8_t)choice(e->value, JIM_METRONOME_SYNCS);
            s->sent_running = running(s); /* sending from now: nothing for what already was */
            s->start_next = s->playing = s->beats_held = s->heard = 0;
        }
        break;
    case JIM_EVENT_TAP:
        if (e->param == JIM_METRONOME_TAP_CLICK) {
            s->muted = !s->muted;
        }
        break;
    case JIM_EVENT_KEY:
        if (e->param == JIM_MKEY_SHIFT) {
            s->shift = e->velocity != 0u;
            break;
        }
        if (!e->velocity) {
            break;
        }
        if (e->param == JIM_MKEY_MODE && !clocked(s)) {
            tap(s);
        }
        break;
    default:
        break;
    }
}

/* floor(x / b) for b in 2..7 and x < 2^26 (a beat count: ticks / 96), by a multiply: ceil(2^32 / b). */
static const uint32_t over[8] = { 0, 0, 0x80000000u, 0x55555556u, 0x40000000u, 0x33333334u, 0x2AAAAAABu, 0x24924925u };

/* A beat at `tick` (a multiple of 96): its place in the bar, counted on from the last, or worked out afresh when the
 * count was lost. No division: the audio path. */
static uint8_t bar_place(metronome_state *s, uint32_t tick)
{
    const uint32_t beat = jim_tick_mul_hi(tick, 0xAAAAAAABu) >> 6; /* tick / 96: / 3 by its magic number, / 32 */
    if (s->counted && beat == s->beat + 1u) {
        s->bar_beat = (uint8_t)(s->bar_beat + 1u < s->beats_per_bar ? s->bar_beat + 1u : 0u);
    } else {
        s->bar_beat = (uint8_t)(beat - jim_tick_mul_hi(beat, over[s->beats_per_bar]) * s->beats_per_bar);
    }
    s->beat = beat;
    s->counted = 1;
    return s->bar_beat;
}

/* A clock followed: the tempo's beats (counted stopped too, gaps starting again), and while playing, the song's count,
 * each beat's place handed to idle() to steer by. `age`: frames since it came. */
static void follow_clock(metronome_state *s, uint32_t frame, uint32_t age)
{
    const jim_clock *c = s->clock;
    if (s->heard && frame - s->last_clock > JIM_METRONOME_SYNC_GAP) {
        s->beats_held = 0; /* the clock stopped a while: measure again */
        s->pulse = 0;
    }
    s->heard = 1;
    s->last_clock = frame;
    int counted = 0; /* on the song's count, the transport running by it */
    if (s->start_next) { /* the first beat: running from here (the transport from the next chunk) */
        s->start_next = 0;
        s->playing = 1;
        s->pulse = (uint8_t)(s->clocks % 24u); /* the beats in step with the song's count */
        (void)jim_transport_start(s->ts);
    } else if (s->playing) {
        s->clocks++;
        counted = c != NULL;
    }
    if (s->pulse == 0u) {
        for (uint32_t i = JIM_METRONOME_SYNC_BEATS; i > 0; i--) {
            s->beat_at[i] = s->beat_at[i - 1u];
        }
        s->beat_at[0] = frame;
        s->beats_held = (uint8_t)(s->beats_held < JIM_METRONOME_SYNC_BEATS + 1u ? s->beats_held + 1u : s->beats_held);
        if (!s->steer_pending) {
            s->beats = s->beats_held - 1u;
            s->span = s->beat_at[0] - s->beat_at[s->beats];
            s->want_tick = s->clocks * CLOCK_TICKS;
            s->seen_tick = counted ? c->tick : 0u;
            s->seen_age = age;
            s->seen_fpt_q16 = counted ? c->frames_per_tick_q16 : 0u;
            s->steer_pending = 1;
        }
    }
    s->pulse = (uint8_t)(s->pulse + 1u < 24u ? s->pulse + 1u : 0u);
}

/* What came over MIDI since the last call: followed, or (free, send) passed over so the reader keeps up. */
static void midi_in(metronome_state *s, uint32_t frames)
{
    const jim_midi_status *st = s->in.state;
    if (!st) {
        return;
    }
    if (st->now != s->block_now) { /* a new block: this call is its start */
        s->block_now = st->now;
        s->into = 0;
    }
    const uint32_t here = s->block_now + s->into;
    s->into += frames;
    jim_midi_message m;
    while (jim_midi_read(&s->in, &m)) {
        if (s->sync != JIM_METRONOME_SYNC_FOLLOW) {
            continue;
        }
        switch (m.kind) {
        case JIM_MIDI_CLOCK:
            follow_clock(s, m.frame, here - m.frame);
            break;
        case JIM_MIDI_START:
            s->beats_held = 0; /* a pause before any of these is no beat: the tempo measured again */
            s->clocks = 0;
            s->start_next = 1;
            s->playing = 0;
            (void)jim_transport_locate(s->ts, 0);
            break;
        case JIM_MIDI_CONTINUE:
            s->beats_held = 0;
            s->start_next = 1;
            s->playing = 0;
            break;
        case JIM_MIDI_STOP:
            s->beats_held = 0;
            s->start_next = s->playing = 0;
            (void)jim_transport_stop(s->ts);
            break;
        case JIM_MIDI_SONG_POSITION: /* sixteenths: 6 clocks, 24 ticks each */
            s->clocks = (uint32_t)m.bend * 6u;
            s->beats_held = 0;
            if (!s->locate_pending) {
                s->locate_tick = (uint32_t)m.bend * 24u;
                s->locate_pending = 1;
            }
            break;
        default:
            break;
        }
    }
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *out_left, q31 *out_right,
                    uint32_t frames)
{
    (void)in_left, (void)in_right;
    metronome_state *s = state;
    midi_in(s, frames);
    const int send = s->sync == JIM_METRONOME_SYNC_SEND;
    if (send && running(s) != s->sent_running) { /* start (at the song's start), continue, or stop */
        s->sent_running = (uint8_t)running(s);
        (void)jim_midi_send(s->midi, !s->sent_running ? JIM_MIDI_STOP
                                     : s->clock->tick < CLOCK_TICKS ? JIM_MIDI_START : JIM_MIDI_CONTINUE, 0, 0, 0);
    }
    uint32_t ticks[4], at[4];
    const jim_clock *c = s->clock;
    if (s->shared) { /* what the state says now: the tempo asked for (by anyone) and the meter */
        s->bpm_x100 = s->shared->tempo_x100;
        s->groove_type = s->shared->groove.type;
        s->groove_amount = s->shared->groove.amount;
        if (s->shared->clock.beats_per_bar != s->beats_per_bar) {
            s->beats_per_bar = s->shared->clock.beats_per_bar;
            s->counted = 0;
        }
    }
    if (!running(s)) {
        s->left = 0; /* stopped: the click with it */
    }
    const uint32_t k = c ? jim_tick_read(&s->reader, c->tick, c->tick_fraction, c->frames_per_tick_q16, frames, ticks,
                                         at, 4)
                         : jim_tick_read_own(&s->reader, frames, ticks, at, 4);
    uint32_t start[4], n = 0;
    uint8_t accent[4];
    for (uint32_t t = 0; t < k; t++) {
        if (send && s->sent_running && ticks[t] % CLOCK_TICKS == 0u) { /* a MIDI clock, 24 a quarter note */
            (void)jim_midi_send(s->midi, JIM_MIDI_CLOCK, 0, 0, 0);
        }
        if (ticks[t] == (jim_tick_mul_hi(ticks[t], 0xAAAAAAABu) >> 6) * JIM_PPQN) { /* a beat: tick % 96 == 0 */
            const uint8_t place = bar_place(s, ticks[t]);
            if (running(s) && s->level > 0 && !s->muted) {
                start[n] = at[t];
                accent[n++] = place == 0u;
            }
        }
    }
    uint32_t next = 0;
    for (uint32_t i = 0; i < frames; i++) {
        if (next < n && start[next] == i) { /* a click begins on its frame */
            s->phase = 0x40000000u; /* a cosine: full at once, a click */
            s->step = accent[next] ? s->accent_increment : s->increment;
            s->env = accent[next] ? q15_to_q31(s->level) : q15_to_q31(s->level) / 2;
            s->left = CLICK_FRAMES;
            next++;
        }
        q31 v = 0;
        if (s->left) {
            v = q31_mul_q31(jim_sine_at(s->phase), s->env);
            s->phase += s->step;
            s->env = q31_mul_q31(s->env, DECAY);
            s->left--;
        }
        out_left[i] = v;
        out_right[i] = v;
    }
    s->now += frames;
}

static JIM_COLD int animating(const void *state)
{
    const metronome_state *s = state;
    return running(s);
}

/* The page (the owner, 2026-12-05; issue #46): the BPM huge, flashing on the bar's first beat; the
 * bar as a tile a beat, the beat playing lit and fading over its length; under it the song's groove, a mark a
 * sixteenth moved by its timing and as tall as its velocity, the playhead sweeping over it; below, the UI kit's
 * blocks (the default look, the owner 2026-12-07: these cards were its model), one an encoder, the shift layer's while
 * shift is held. */
static jim_rgb565 blend(jim_rgb565 a, jim_rgb565 b, int t) /* t 0..256: a to b */
{
    const int r = ((a >> 11) * (256 - t) + (b >> 11) * t) >> 8;
    const int g = (((a >> 5) & 63) * (256 - t) + ((b >> 5) & 63) * t) >> 8;
    const int bl = ((a & 31) * (256 - t) + (b & 31) * t) >> 8;
    return (jim_rgb565)((r << 11) | (g << 5) | bl);
}

static void tenth(char *text, int max, uint32_t x100)
{
    char part[12];
    jim_decimal(text, (int32_t)(x100 / 100u));
    jim_str_append(text, max, ".");
    jim_decimal(part, (int32_t)((x100 / 10u) % 10u));
    jim_str_append(text, max, part);
}

static JIM_COLD void draw(const void *state, const struct jim_canvas *canvas)
{
    const metronome_state *s = state;
    const jim_canvas *c = canvas;
    const jim_rect a = jim_ui_safe();
    const int x0 = a.x0 + JIM_UI_MARGIN, x1 = a.x1 - JIM_UI_MARGIN;
    const int top = a.y0 + JIM_UI_MARGIN;
    char text[24];
    const jim_rgb565 blue = jim_ui_encoder_colour(JIM_ENCODER_1), green = jim_ui_encoder_colour(JIM_ENCODER_2);
    const jim_rgb565 white = jim_ui_encoder_colour(JIM_ENCODER_3), orange = jim_ui_encoder_colour(JIM_ENCODER_4);
    const int run = running(s);
    const uint32_t tick = s->clock ? s->clock->tick : 0u;
    const uint32_t beats = s->beats_per_bar;
    const uint32_t bar_ticks = beats * JIM_PPQN;
    const uint32_t beat_now = run ? (tick / JIM_PPQN) % beats : 0u;
    const int fade = run ? (int)((tick % JIM_PPQN) * 256u / JIM_PPQN) : 256; /* 0 on the beat, 256 at its end */

    /* the tempo heard (the tempo times the tape's speed, the owner, 2026-12-04), huge, its tenth smaller */
    const uint32_t heard = s->clock && s->clock->bpm_x100 ? s->clock->bpm_x100 : s->bpm_x100;
    jim_decimal(text, (int32_t)(heard / 100u));
    jim_text(c, x0, top + 2, 6, text, run && beat_now == 0u ? blend(JIM_WHITE, blue, fade < 128 ? fade * 2 : 256) : blue);
    const int bw = jim_text_width(6, text);
    const char dec[3] = { '.', (char)('0' + (heard / 10u) % 10u), 0 };
    jim_text(c, x0 + bw + 8, top + 23, 3, dec, blend(JIM_BLACK, blue, 170));
    jim_text(c, x0 + bw + 10, top + 4, 1, "bpm", JIM_UI_DIM);
    if (s->sync != JIM_METRONOME_SYNC_FREE) { /* issue #73: "ext" while a clock is followed, "send" sending */
        const int ext = clocked(s);
        const char *said = s->sync == JIM_METRONOME_SYNC_SEND ? "send" : ext ? "ext" : "ext?";
        jim_text(c, x0 + bw + 10, top + 13, 1, said, ext || s->sync == JIM_METRONOME_SYNC_SEND ? green : JIM_UI_DIM);
        jim_ui_note("metronome.sync", said, x0 + bw + 10, top + 13, jim_text_width(1, said), JIM_GLYPH_H);
    }
    tenth(text, sizeof text, heard);
    jim_ui_note("metronome.bpm", text, x0, top, bw, 6 * JIM_GLYPH_H);
    if (heard != s->bpm_x100) { /* the tape's speed moves it: the tempo set, small */
        char set[16];
        jim_str_copy(text, sizeof text, "set ");
        tenth(set, sizeof set, s->bpm_x100);
        jim_str_append(text, sizeof text, set);
        jim_ui_note("metronome.set", text, x0, top + 50, jim_text_width(1, text), JIM_GLYPH_H);
        jim_str_append(text, sizeof text, " / tape speed");
        jim_text(c, x0, top + 50, 1, text, JIM_UI_DIM);
    } else if (s->tapped && s->now - s->last_tap <= JIM_METRONOME_TAP_GAP) { /* tapping: a dot a tap counted */
        for (uint32_t i = 0; i < JIM_METRONOME_TAPS; i++) {
            const int dx = x0 + (int)i * 8;
            jim_fill(c, dx, top + 52, dx + 4, top + 56, i <= s->interval_count ? JIM_UI_ACCENT : JIM_UI_LINE);
        }
        jim_text(c, x0 + 36, top + 51, 1, "tap", JIM_UI_DIM);
    }

    /* the bar: a tile a beat, the first marked */
    const int px = 182, pw = x1 - px, gap = 4, ty = top + 2, th = 20;
    const int tw = (pw - gap * (int)(beats - 1u)) / (int)beats;
    for (uint32_t b = 0; b < beats; b++) {
        const int tx = px + (int)b * (tw + gap);
        const int lit = run && b == beat_now;
        jim_fill(c, tx, ty, tx + tw, ty + th,
                 lit ? blend(b == 0u ? JIM_UI_ACCENT : white, JIM_UI_LINE, fade) : JIM_UI_LINE);
        if (b == 0u) {
            jim_fill(c, tx, ty - 4, tx + tw, ty - 2, JIM_UI_ACCENT);
        }
        const char n[2] = { (char)('1' + b), 0 };
        jim_text(c, tx + (tw - jim_text_width(1, n)) / 2, ty + th / 2 - 3, 1, n,
                 lit && fade < 160 ? JIM_BLACK : JIM_UI_DIM);
    }
    const char playing[2] = { run ? (char)('1' + beat_now) : 0, 0 };
    jim_ui_note("metronome.beat", playing, px, ty, pw, th); /* the beat lit, "" stopped */

    /* the groove over this bar, as the sequencers will play it (the core's table, jim_groove_at) */
    const jim_groove *g = s->shared ? &s->shared->groove : NULL;
    const int ly = ty + th + 6, lh = 16, sy = ly + lh + 2;
    const uint32_t steps = beats * 4u, bar_start = tick - tick % bar_ticks;
    const int span = pw - 3;
    jim_fill(c, px, sy, x1, sy + 1, JIM_UI_LINE);
    for (uint32_t q = 0; q < steps; q++) {
        const jim_groove_hit h = jim_groove_at(g, bar_start + q * 24u, beats);
        const int qx = px + (int)(q * (uint32_t)span / steps) + (int)h.delay * span / (int)(steps * 24u);
        const int v = jim_groove_velocity(127, h);
        const int hgt = 2 + v * (lh - 2) / 127;
        jim_fill(c, qx, ly + lh - hgt, qx + 3, ly + lh, q % 4u ? blend(JIM_BLACK, orange, 150) : orange);
    }
    if (run) {
        const int hx = px + (int)((tick % bar_ticks) * (uint32_t)(pw - 1) / bar_ticks);
        jim_fill(c, px, sy, hx, sy + 1, green);
        jim_fill(c, hx, ly - 2, hx + 1, sy + 2, JIM_UI_TEXT);
    }

    /* the click: on while the transport runs (10.3), off with orange pressed or all the way down */
    const int st = sy + 6, on = s->level > 0 && !s->muted;
    jim_str_copy(text, sizeof text, !on ? "click off" : run ? "click on" : "click: play");
    jim_fill(c, px, st + 1, px + 4, st + 5, run && on ? JIM_GREEN : JIM_UI_LINE);
    jim_text(c, px + 9, st, 1, text, run ? JIM_UI_TEXT : JIM_UI_DIM);
    jim_ui_note("metronome.click", text, px, st, pw, JIM_GLYPH_H);

    /* the blocks, an encoder each (the UI kit's page: the picture above, the shift layer's in their place while
     * shift is held) */
    static char tempo[12], level[12], groove[12];
    tenth(tempo, sizeof tempo, s->bpm_x100);
    if (s->muted) {
        jim_str_copy(level, sizeof level, "off");
    } else if (s->level > 0) {
        jim_decimal(level, s->level * 100 / Q15_MAX);
        jim_str_append(level, sizeof level, "%");
    } else {
        jim_str_copy(level, sizeof level, "off");
    }
    const int amount = g ? g->amount : 0;
    if (amount) {
        groove[0] = amount > 0 ? '+' : '-';
        jim_decimal(groove + 1, amount > 0 ? amount : -amount);
    } else {
        jim_str_copy(groove, sizeof groove, "none");
    }
    const uint32_t type = g ? g->type : 0u;
    const int16_t tempo_at = (int16_t)(s->bpm_x100 - BPM_MIN), tempo_of = (int16_t)(BPM_MAX - BPM_MIN);
    const jim_ui_block blocks[4] = {
        { "tempo", tempo, JIM_UI_GAUGE_SLIDER, tempo_at, tempo_of, 0, "metronome.tempo" },
        { "meter", meter_names[beats - 2u], JIM_UI_GAUGE_DOTS, (int16_t)beats, METERS + 1, 0, "metronome.meter" },
        { "groove", groove, JIM_UI_GAUGE_TEXT, 0, 0, jim_groove_names[type], "metronome.groove" },
        { "click", level, JIM_UI_GAUGE_STAIRS, s->muted ? 0 : s->level, Q15_MAX, 0, "metronome.level" },
    };
    const jim_ui_block shifted[4] = {
        { "fine", tempo, JIM_UI_GAUGE_SLIDER, tempo_at, tempo_of, 0, "metronome.fine" },
        { "sync", sync_names[s->sync], JIM_UI_GAUGE_PICK, (int16_t)s->sync, JIM_METRONOME_SYNCS, 0,
          "metronome.sync_mode" },
        { "groove type", jim_groove_names[type], JIM_UI_GAUGE_PICK, (int16_t)type, JIM_GROOVE_TYPES, 0,
          "metronome.groove_type" },
        { 0, 0, 0, 0, 0, 0, 0 },
    };
    jim_ui_blocks(c, blocks, shifted, s->shift, 1);
    if (!s->shift) {
        jim_ui_note("metronome.groove_type", jim_groove_names[type], 0, 0, 0, 0);
        jim_ui_note("metronome.sync_mode", sync_names[s->sync], 0, 0, 0, 0);
    }
}

static const jim_key_help key_help[] = {
    { JIM_MKEY_MODE, "tap", NULL },
    { 0, NULL, NULL },
};

const jim_module jim_engine_metronome = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_CLOCK,
    .id = "org.jimos.metronome",
    .name = "tempo",
    .state_size = sizeof(metronome_state),
    .state_align = _Alignof(metronome_state),
    .keys = JIM_MKEY_BIT(JIM_MKEY_MODE) | JIM_MKEY_BIT(JIM_MKEY_SHIFT),
    .endless = (1u << JIM_METRONOME_PARAM_TEMPO) | (1u << JIM_METRONOME_PARAM_FINE),
    .params = {
        { "tempo", 0 },
        { "meter", 13106 }, /* 4/4: the 3rd of 6 */
        { "groove", 16384 }, /* the middle: none */
        { "click volume", 16384 },
        { "fine", 0 },
        { "sync", 0 }, /* free */
        { "groove type", 0 },
        { 0, 0 },
    },
    .taps = { [JIM_METRONOME_TAP_CLICK] = "click on/off" },
    .choices = { [JIM_METRONOME_PARAM_METER] = meter_names, [JIM_METRONOME_PARAM_SYNC] = sync_names,
                 [JIM_METRONOME_PARAM_GROOVE_TYPE] = jim_groove_names },
    .help = { "tempo key, again: tap the tempo; 40 to 300 bpm", "the click: every output, while playing",
              "groove: the song's feel, for every sequencer", "sync: free, send midi clock, or follow it (ext)" },
    .key_help = key_help,
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .draw = draw,
    .animating = animating,
    .idle = idle,
};
