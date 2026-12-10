#include "jim/scenarios.h"

#include "jim/play_style_host.h"

#define MS(ms) ((uint32_t)((ms) * 441u / 10u))
#define ON(ms, n) { .frame = MS(ms), .type = JIM_EVENT_NOTE_ON, .note = (n), .velocity = 100 }
#define OFF(ms, n) { .frame = MS(ms), .type = JIM_EVENT_NOTE_OFF, .note = (n) }
#define PARAM(ms, p, v) { .frame = MS(ms), .type = JIM_EVENT_PARAM, .param = (p), .value = (v) }
#define VOICE(ms, p, v) { .frame = MS(ms), .type = JIM_HOST_EVENT_PLAY_STYLE, .param = (p), .value = (v) }
#define BEND(ms, v) { .frame = MS(ms), .type = JIM_EVENT_BEND, .value = (v) }
#define STOP(ms) { .frame = MS(ms), .type = JIM_EVENT_STOP }

static const jim_event chords[] = {
    ON(0, 48), ON(0, 55), ON(0, 60), ON(0, 64),
    OFF(900, 48), OFF(900, 55), OFF(900, 60), OFF(900, 64),
    ON(1000, 45), ON(1000, 52), ON(1000, 57), ON(1000, 60),
    PARAM(1500, 1, 20000),
    OFF(1900, 45), OFF(1900, 52), OFF(1900, 57), OFF(1900, 60),
    /* Eighteen notes in quick succession: forces voice stealing. */
    ON(2000, 60), ON(2010, 62), ON(2020, 64), ON(2030, 65), ON(2040, 67), ON(2050, 69),
    ON(2060, 71), ON(2070, 72), ON(2080, 74), ON(2090, 76), ON(2100, 77), ON(2110, 79),
    ON(2120, 81), ON(2130, 83), ON(2140, 84), ON(2150, 86), ON(2160, 88), ON(2170, 89),
    PARAM(2500, 2, 12000),
    OFF(3000, 60), OFF(3000, 62), OFF(3000, 64), OFF(3000, 65), OFF(3000, 67), OFF(3000, 69),
    OFF(3000, 71), OFF(3000, 72), OFF(3000, 74), OFF(3000, 76), OFF(3000, 77), OFF(3000, 79),
    OFF(3000, 81), OFF(3000, 83), OFF(3000, 84), OFF(3000, 86), OFF(3000, 88), OFF(3000, 89),
};

static const jim_event stress16[] = {
    ON(0, 40), ON(0, 43), ON(0, 47), ON(0, 50), ON(0, 52), ON(0, 55), ON(0, 59), ON(0, 62),
    ON(0, 64), ON(0, 67), ON(0, 71), ON(0, 74), ON(0, 76), ON(0, 79), ON(0, 83), ON(0, 86),
};

/* Sixteen held notes from C6 to D#7: the oscillators' worst case, since band
 * limiting does its work near each waveform step and high notes have more. */
static const jim_event high16[] = {
    ON(0, 84), ON(0, 85), ON(0, 86), ON(0, 87), ON(0, 88), ON(0, 89), ON(0, 90), ON(0, 91),
    ON(0, 92), ON(0, 93), ON(0, 94), ON(0, 95), ON(0, 96), ON(0, 97), ON(0, 98), ON(0, 99),
};

/* The shared voice's play modes (jim/dsp/voice.h): the play style's settings 4-7 are play mode (0 poly, 10922
 * mono, 21845 legato, 32767 unison), glide, unison detune and bend range. */

/* Mono with glide: a line of overlapping and separate notes, a return to a held note, then glide off. */
static const jim_event mono_glide[] = {
    VOICE(0, 4, 10922), VOICE(0, 5, 16384),
    ON(0, 48), ON(400, 55), OFF(500, 48), ON(800, 60), OFF(900, 55), OFF(1300, 60),
    ON(1500, 43), ON(1700, 67), OFF(1900, 67), OFF(2300, 43),
    VOICE(2400, 5, 0), ON(2500, 48), ON(2700, 60), OFF(2900, 60), OFF(3200, 48),
};

/* Legato: overlapping notes don't retrigger; separate ones do; with a short glide. */
static const jim_event legato[] = {
    VOICE(0, 4, 21845), VOICE(0, 5, 6000), VOICE(0, 0, 9000),
    ON(0, 48), ON(300, 52), ON(600, 55), OFF(650, 48), OFF(700, 52), ON(900, 60), OFF(950, 55), OFF(1300, 60),
    ON(1600, 48), OFF(1900, 48), ON(2100, 55), OFF(2500, 55),
};

/* Unison: four voices, detune and spread swept up, a chord played into it (one note at a time sounds). */
static const jim_event unison[] = {
    VOICE(0, 4, 32767), VOICE(0, 6, 4000),
    ON(0, 45), VOICE(500, 6, 12000), VOICE(1000, 6, 24000), VOICE(1500, 6, 32767), OFF(2000, 45),
    ON(2200, 45), ON(2300, 52), ON(2400, 57), OFF(3000, 57), OFF(3100, 52), OFF(3200, 45),
};

/* Bend: a held chord bent up a whole tone in steps, down past centre, back; a wider range; then stop. */
static const jim_event bend[] = {
    ON(0, 57), ON(0, 60), ON(0, 64),
    BEND(300, 8192), BEND(350, 16384), BEND(400, 24576), BEND(450, 32767),
    BEND(900, 0), BEND(1000, -32767), BEND(1500, 0),
    VOICE(1800, 7, 16384), BEND(1900, 32767), BEND(2500, 0),
    STOP(3000),
};

/* Eight held notes all gliding (the longest glide, each from the note before; the first from a note let go at once)
 * for the whole run: every voice's pitch moves every tick, the cost of glide and bend. */
static const jim_event glide8[] = {
    VOICE(0, 5, 32767), ON(0, 90), OFF(0, 90),
    ON(0, 40), ON(0, 43), ON(0, 47), ON(0, 50), ON(0, 52), ON(0, 55), ON(0, 59), ON(0, 62),
};

/* Eight notes held at full sustain: the envelope steady after its attack, every voice's cheapest path. */
static const jim_event sustain8[] = {
    VOICE(0, 2, 32767),
    ON(0, 40), ON(0, 43), ON(0, 47), ON(0, 50), ON(0, 52), ON(0, 55), ON(0, 59), ON(0, 62),
};

/* Unison on one held note: four voices. */
static const jim_event unison4[] = { VOICE(0, 4, 32767), ON(0, 45) };

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

const jim_scenario jim_scenario_chords = { "chords", chords, COUNT(chords), MS(4000) };
const jim_scenario jim_scenario_stress16 = { "stress16", stress16, COUNT(stress16), MS(1000) };
/* The first N notes of stress16: cost against voice count. */
const jim_scenario jim_scenario_held1 = { "held1", stress16, 1, MS(1000) };
const jim_scenario jim_scenario_held4 = { "held4", stress16, 4, MS(1000) };
const jim_scenario jim_scenario_held8 = { "held8", stress16, 8, MS(1000) };
const jim_scenario jim_scenario_high16 = { "high16", high16, COUNT(high16), MS(1000) };
/* The last 8 notes of high16: the worst case for eight voices. */
const jim_scenario jim_scenario_high8 = { "high8", high16 + 8, 8, MS(1000) };
const jim_scenario jim_scenario_mono_glide = { "mono-glide", mono_glide, COUNT(mono_glide), MS(4000) };
const jim_scenario jim_scenario_legato = { "legato", legato, COUNT(legato), MS(3000) };
const jim_scenario jim_scenario_unison = { "unison", unison, COUNT(unison), MS(4500) };
const jim_scenario jim_scenario_bend = { "bend", bend, COUNT(bend), MS(4000) };
const jim_scenario jim_scenario_glide8 = { "glide8", glide8, COUNT(glide8), MS(1000) };
const jim_scenario jim_scenario_sustain8 = { "sustain8", sustain8, COUNT(sustain8), MS(1000) };
const jim_scenario jim_scenario_unison4 = { "unison4", unison4, COUNT(unison4), MS(1000) };

static int same(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

const jim_scenario *jim_scenario_find(const char *name)
{
    static const jim_scenario *const all[] = { &jim_scenario_chords, &jim_scenario_stress16, &jim_scenario_held1,
                                                &jim_scenario_held4, &jim_scenario_held8,
                                                &jim_scenario_high16, &jim_scenario_high8,
                                                &jim_scenario_mono_glide, &jim_scenario_legato,
                                                &jim_scenario_unison, &jim_scenario_bend, &jim_scenario_glide8,
                                                &jim_scenario_unison4, &jim_scenario_sustain8 };
    for (size_t i = 0; i < COUNT(all); i++) {
        if (same(all[i]->name, name)) {
            return all[i];
        }
    }
    return NULL;
}
