/*
 * The shared voice (jim/dsp/voice.h) and its primitives, alone, in the Blackfin simulator: cycles per call. An
 * instruction-level estimate (docs/architecture.md, "What simulator cycle counts mean"); an instrument's own figures
 * are `jimos module bench`'s (E404).
 */
#include "jim/dsp/osc_blep.h"
#include "jim/dsp/pitch.h"
#include "jim/dsp/voice.h"
#include "jim/platform/sim.h"

#define CALLS 256u

static volatile uint32_t sink;

static void report(const char *what, uint32_t cycles, uint32_t calls)
{
    jim_sim_puts(what);
    jim_sim_puts(": ");
    jim_sim_put_u32((cycles + calls / 2u) / calls);
    jim_sim_puts(" cycles\n");
}

/* Ticks of all eight voices, `rounds` times: the per-voice cost of a control tick. */
static uint32_t tick_all(jim_voices *vs, uint32_t rounds)
{
    uint32_t start = jim_cycles();
    for (uint32_t r = 0; r < rounds; r++) {
        jim_voices_tick(vs);
        for (unsigned i = 0; i < JIM_VOICES; i++) {
            sink += (uint32_t)jim_voice_tick(vs, i);
        }
    }
    return jim_cycles() - start;
}

static void held(jim_voices *vs, int glide)
{
    jim_voices_init(vs);
    static jim_curve full; /* the classic curve at its initial knobs, held at full level */
    jim_curve_classic(&full, JIM_CURVE_INITIAL_RISE, JIM_CURVE_INITIAL_FALL, Q15_MAX, JIM_CURVE_INITIAL_END);
    jim_voices_set_curve(vs, &full);
    if (glide) {
        jim_voices_set(vs, JIM_VOICE_GLIDE, Q15_MAX);
        jim_voices_note_on(vs, 90, 100);
        jim_voices_note_off(vs, 90);
    }
    for (uint8_t n = 0; n < JIM_VOICES; n++) {
        jim_voices_note_on(vs, (uint8_t)(40 + 3 * n), 100);
    }
    tick_all(vs, 64); /* past the attack */
}

int main(void)
{
    static jim_voices vs;
    uint32_t start;

    held(&vs, 0);
    report("jim_voice_tick, steady (a voice, a tick)", tick_all(&vs, CALLS), CALLS * JIM_VOICES);
    held(&vs, 1);
    report("jim_voice_tick, gliding (a voice, a tick)", tick_all(&vs, CALLS), CALLS * JIM_VOICES);

    start = jim_cycles();
    for (uint32_t i = 0; i < CALLS; i++) {
        sink += jim_pitch_increment((int32_t)(i * 97u));
    }
    report("jim_pitch_increment", jim_cycles() - start, CALLS);

    static uint32_t increments[CALLS];
    for (uint32_t i = 0; i < CALLS; i++) {
        increments[i] = jim_pitch_increment((int32_t)(i * 97u));
    }
    start = jim_cycles();
    for (uint32_t i = 0; i < CALLS; i++) {
        sink += (uint32_t)jim_blep_norm_for(increments[i]).recip;
    }
    report("jim_blep_norm_for", jim_cycles() - start, CALLS);

    start = jim_cycles();
    for (uint32_t i = 0; i < CALLS; i++) {
        sink += (1u << 30) / ((increments[i] >> 10) | (1u << 14));
    }
    report("a 32-bit division, for comparison", jim_cycles() - start, CALLS);

    jim_voices_init(&vs);
    start = jim_cycles();
    for (uint32_t i = 0; i < CALLS; i++) {
        sink += jim_voices_note_on(&vs, (uint8_t)(36 + (i % 48u)), 100);
        sink += jim_voice_take(&vs, i % JIM_VOICES);
    }
    report("jim_voices_note_on, poly, stealing", jim_cycles() - start, CALLS);

    /* E293: the settings off their defaults. A voice whose curve is paced (velocity on its times, a soft note: a
     * quarter of the speed) in its attack; a note with velocity and key tracking on level and times; a tuned note. */
    jim_voices_init(&vs);
    static jim_curve slow; /* an attack long enough to stay in */
    jim_curve_classic(&slow, Q15_MAX, JIM_CURVE_INITIAL_FALL, Q15_MAX, JIM_CURVE_INITIAL_END);
    jim_voices_set_curve(&vs, &slow);
    jim_voices_set(&vs, JIM_VOICE_VELOCITY_TIME, Q15_MAX);
    for (uint8_t n = 0; n < JIM_VOICES; n++) {
        jim_voices_note_on(&vs, (uint8_t)(40 + 3 * n), 1);
    }
    report("jim_voice_tick, a paced curve at 1/4 speed, attack", tick_all(&vs, CALLS), CALLS * JIM_VOICES);
    jim_voices_set(&vs, JIM_VOICE_VELOCITY_TIME, 0);
    for (uint8_t n = 0; n < JIM_VOICES; n++) {
        jim_voices_note_on(&vs, (uint8_t)(40 + 3 * n), 1);
    }
    report("jim_voice_tick, a paced curve at 4x speed, attack", tick_all(&vs, 64), 64 * JIM_VOICES);
    tick_all(&vs, 4000); /* at the wait: nothing to pace */
    report("jim_voice_tick, a paced curve, held", tick_all(&vs, CALLS), CALLS * JIM_VOICES);

    jim_voices_init(&vs);
    jim_voices_set(&vs, JIM_VOICE_VELOCITY, 16384);
    jim_voices_set(&vs, JIM_VOICE_VELOCITY_TIME, Q15_MAX);
    jim_voices_set(&vs, JIM_VOICE_KEY_LEVEL, Q15_MAX);
    jim_voices_set(&vs, JIM_VOICE_KEY_TIME, Q15_MAX);
    start = jim_cycles();
    for (uint32_t i = 0; i < CALLS; i++) {
        sink += jim_voices_note_on(&vs, (uint8_t)(36 + (i % 48u)), 60);
        sink += jim_voice_take(&vs, i % JIM_VOICES);
    }
    report("jim_voices_note_on, velocity and key tracking on level and times", jim_cycles() - start, CALLS);

    jim_voices_init(&vs);
    static jim_tuning tuning = { { 0, -100, 39, 156, -137, -20, -117, 20, -78, -156, 176, -117 }, -318, 0 };
    jim_voices_set_tuning(&vs, &tuning);
    start = jim_cycles();
    for (uint32_t i = 0; i < CALLS; i++) {
        sink += jim_voices_note_on(&vs, (uint8_t)(36 + (i % 48u)), 100);
        sink += jim_voice_take(&vs, i % JIM_VOICES);
    }
    report("jim_voices_note_on, tuned", jim_cycles() - start, CALLS);

    /* E314: per-note expression. An engine that plays it (its block named), with none arriving: the note on and the
     * steady tick again; then every note bent and pressed: the event, the ticks while the values are on their way,
     * and the note on that takes a voice from an expressed note. */
    static jim_voices_expression expression;
    jim_voices_init(&vs);
    jim_voices_expressive(&vs, &expression);
    start = jim_cycles();
    for (uint32_t i = 0; i < CALLS; i++) {
        sink += jim_voices_note_on_id(&vs, (uint8_t)(36 + (i % 48u)), 100, (uint8_t)(1u + (i & 7u)));
        sink += jim_voice_take(&vs, i % JIM_VOICES);
    }
    report("jim_voices_note_on_id, poly, stealing, an expressive engine, nothing expressed", jim_cycles() - start, CALLS);
    held(&vs, 0);
    jim_voices_expressive(&vs, &expression);
    report("jim_voice_tick, steady, an expressive engine, nothing expressed", tick_all(&vs, CALLS), CALLS * JIM_VOICES);
    start = jim_cycles();
    for (uint32_t i = 0; i < CALLS; i++) {
        jim_voices_express(&vs, 0, (uint8_t)(40 + 3 * (i % JIM_VOICES)), i & 1u, (q15)(i * 331u & 0x7FFFu));
    }
    report("jim_voices_express (a note's bend or pressure)", jim_cycles() - start, CALLS);
    start = jim_cycles();
    for (uint32_t r = 0; r < CALLS / 8u; r++) {
        jim_voices_express(&vs, 0, JIM_NOTE_ANY, JIM_VOICE_EXPRESS_BEND, (q15)(r & 1u ? 20000 : -20000));
        jim_voices_express(&vs, 0, JIM_NOTE_ANY, JIM_VOICE_EXPRESS_PRESSURE, (q15)(r & 1u ? 30000 : 2000));
        sink += tick_all(&vs, 8);
    }
    report("jim_voice_tick, every note's bend and pressure on their way", jim_cycles() - start, CALLS * JIM_VOICES);
    start = jim_cycles();
    for (uint32_t i = 0; i < CALLS; i++) {
        sink += jim_voices_note_on_id(&vs, (uint8_t)(36 + (i % 48u)), 100, (uint8_t)(1u + (i & 7u)));
        jim_voices_express(&vs, (uint8_t)(1u + (i & 7u)), 0, JIM_VOICE_EXPRESS_PRESSURE | JIM_VOICE_EXPRESS_START, 9000);
        sink += jim_voice_take(&vs, i % JIM_VOICES);
    }
    report("jim_voices_note_on_id and its starting pressure, stealing expressed voices", jim_cycles() - start, CALLS);

    /* E352: the channel's bend on its way, at the bend glide's default (1/16, as ever), at 500 ms, and synced; and the
     * setting's change, synced (its share worked out at the tempo) */
    static const q15 glides[3] = { JIM_VOICE_INITIAL_BEND_GLIDE, JIM_VOICE_BEND_FREE(76), JIM_VOICE_BEND_SYNCED(3) };
    static const char *const bending[3] = { "jim_voice_tick, the channel's bend on its way, the bend glide's default",
                                            "jim_voice_tick, the channel's bend on its way, the bend glide at 320 ms",
                                            "jim_voice_tick, the channel's bend on its way, the bend glide at 1/4" };
    for (unsigned g = 0; g < 3u; g++) {
        held(&vs, 0);
        jim_voices_set(&vs, JIM_VOICE_BEND_GLIDE, glides[g]);
        start = jim_cycles();
        for (uint32_t r = 0; r < CALLS / 8u; r++) {
            jim_voices_bend(&vs, (q15)(r & 1u ? 20000 : -20000));
            sink += tick_all(&vs, 8);
        }
        report(bending[g], jim_cycles() - start, CALLS * JIM_VOICES);
    }
    start = jim_cycles();
    for (uint32_t i = 0; i < CALLS; i++) {
        sink += jim_voices_set(&vs, JIM_VOICE_BEND_GLIDE, JIM_VOICE_BEND_SYNCED(i % JIM_VOICE_BEND_DIVISIONS));
        jim_voices_tempo(&vs, 15052800u + i, 4u);
    }
    report("jim_voices_set and jim_voices_tempo, the bend glide synced", jim_cycles() - start, CALLS);
    return 0;
}
