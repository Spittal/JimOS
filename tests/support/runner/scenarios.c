#include "jim/scenarios.h"

#include "jim/expression_host.h"

#define MS(ms) ((uint32_t)((ms) * 441u / 10u))
#define ON(ms, n) { .frame = MS(ms), .type = JIM_EVENT_NOTE_ON, .note = (n), .velocity = 100 }
#define OFF(ms, n) { .frame = MS(ms), .type = JIM_EVENT_NOTE_OFF, .note = (n) }
#define PARAM(ms, p, v) { .frame = MS(ms), .type = JIM_EVENT_PARAM, .param = (p), .value = (v) }
#define VOICE(ms, p, v) { .frame = MS(ms), .type = JIM_HOST_EVENT_EXPRESSION, .param = (p), .value = (v) }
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

/* The shared voice's play modes (jim/dsp/voice.h): the expression's settings 4-7 are play mode (0 poly, 10922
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

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

const jim_scenario jim_scenario_chords = { "chords", chords, COUNT(chords), MS(4000) };
const jim_scenario jim_scenario_mono_glide = { "mono-glide", mono_glide, COUNT(mono_glide), MS(4000) };
const jim_scenario jim_scenario_legato = { "legato", legato, COUNT(legato), MS(3000) };
const jim_scenario jim_scenario_unison = { "unison", unison, COUNT(unison), MS(4500) };
const jim_scenario jim_scenario_bend = { "bend", bend, COUNT(bend), MS(4000) };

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
    static const jim_scenario *const all[] = { &jim_scenario_chords, &jim_scenario_mono_glide, &jim_scenario_legato,
                                                &jim_scenario_unison, &jim_scenario_bend };
    for (size_t i = 0; i < COUNT(all); i++) {
        if (same(all[i]->name, name)) {
            return all[i];
        }
    }
    return NULL;
}
