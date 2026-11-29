#include "jim/scenarios.h"

#define MS(ms) ((uint32_t)((ms) * 441u / 10u))
#define ON(ms, n) { .frame = MS(ms), .type = JIM_EVENT_NOTE_ON, .note = (n), .velocity = 100 }
#define OFF(ms, n) { .frame = MS(ms), .type = JIM_EVENT_NOTE_OFF, .note = (n) }
#define PARAM(ms, p, v) { .frame = MS(ms), .type = JIM_EVENT_PARAM, .param = (p), .value = (v) }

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

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

const jim_scenario jim_scenario_chords = { "chords", chords, COUNT(chords), MS(4000) };
const jim_scenario jim_scenario_stress16 = { "stress16", stress16, COUNT(stress16), MS(1000) };
/* The first N notes of stress16: cost against voice count. */
const jim_scenario jim_scenario_held1 = { "held1", stress16, 1, MS(1000) };
const jim_scenario jim_scenario_held4 = { "held4", stress16, 4, MS(1000) };
const jim_scenario jim_scenario_held8 = { "held8", stress16, 8, MS(1000) };
const jim_scenario jim_scenario_high16 = { "high16", high16, COUNT(high16), MS(1000) };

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
                                                &jim_scenario_high16 };
    for (size_t i = 0; i < COUNT(all); i++) {
        if (same(all[i]->name, name)) {
            return all[i];
        }
    }
    return NULL;
}
