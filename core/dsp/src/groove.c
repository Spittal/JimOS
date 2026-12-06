/*
 * The grooves (jim/dsp/groove.h; ADR 0014). Each is two beats of sixteenths at amount 100: ticks late (24 a
 * sixteenth) and a velocity scale (/ 128), plus the human jitter's most. JimOS's own: not any other instrument's.
 */
#include "jim/dsp/groove.h"

typedef struct groove_type {
    uint8_t delay[JIM_GROOVE_SLOTS];
    uint8_t scale[JIM_GROOVE_SLOTS];
    uint8_t human_ticks, human_velocity;
} groove_type;

static const groove_type types[JIM_GROOVE_TYPES] = {
    /* swing 16: the "e" and "a" a third of a sixteenth late (8 of 24 ticks: 2:1), a touch softer */
    { { 0, 8, 0, 8, 0, 8, 0, 8 }, { 128, 112, 124, 112, 128, 112, 124, 112 }, 0, 0 },
    /* swing 8: the off eighth (and its sixteenth) 16 ticks late (2:1 eighths) */
    { { 0, 0, 16, 16, 0, 0, 16, 16 }, { 128, 108, 118, 104, 128, 108, 118, 104 }, 0, 0 },
    /* laid back: behind the beat, the backbeat (the 2nd beat) most */
    { { 0, 2, 4, 2, 6, 3, 5, 3 }, { 124, 108, 116, 108, 128, 108, 116, 108 }, 0, 0 },
    /* accent: velocity only, the beat strong, the "e" and "a" weak */
    { { 0, 0, 0, 0, 0, 0, 0, 0 }, { 128, 64, 96, 64, 120, 64, 96, 64 }, 0, 0 },
    /* human: a wobble, up to 6 ticks late and 24 softer */
    { { 0, 0, 0, 0, 0, 0, 0, 0 }, { 128, 128, 128, 128, 128, 128, 128, 128 }, 6, 24 },
};

const char *const jim_groove_names[JIM_GROOVE_TYPES + 1] = { "swing 16", "swing 8", "laid back", "accent", "human",
                                                             0 };

const uint32_t jim_groove_over[17] = { 0,           0,           0x80000000u, 0x55555556u, 0x40000000u, 0x33333334u,
                                       0x2AAAAAABu, 0x24924925u, 0x20000000u, 0x1C71C71Du, 0x1999999Au, 0x1745D175u,
                                       0x15555556u, 0x13B13B14u, 0x12492493u, 0x11111112u, 0x10000000u };

void jim_groove_resolve(jim_groove *g, uint8_t type, int32_t amount)
{
    const int32_t a = amount < -100 ? -100 : amount > 100 ? 100 : amount;
    const uint32_t m = (uint32_t)(a < 0 ? -a : a);
    g->type = type < JIM_GROOVE_TYPES ? type : 0u;
    g->amount = (int8_t)(type < JIM_GROOVE_TYPES ? a : 0);
    const groove_type *t = &types[g->type];
    uint8_t most = 0, least = JIM_GROOVE_UNITY;
    for (uint32_t i = 0; i < JIM_GROOVE_SLOTS; i++) {
        most = t->delay[i] > most ? t->delay[i] : most;
        least = t->scale[i] < least ? t->scale[i] : least;
    }
    for (uint32_t i = 0; i < JIM_GROOVE_SLOTS; i++) {
        const uint32_t d = a < 0 ? (uint32_t)(most - t->delay[i]) : t->delay[i];
        const uint32_t s = a < 0 ? JIM_GROOVE_UNITY + least - t->scale[i] : t->scale[i];
        g->delay[i] = g->amount ? (uint8_t)jim_groove_percent(d * m) : 0u;
        g->scale[i] = g->amount ? (uint8_t)(JIM_GROOVE_UNITY - jim_groove_percent((JIM_GROOVE_UNITY - s) * m))
                                : (uint8_t)JIM_GROOVE_UNITY;
    }
    g->human_ticks = g->amount ? (uint8_t)jim_groove_percent(t->human_ticks * m) : 0u;
    g->human_velocity = g->amount ? (uint8_t)jim_groove_percent(t->human_velocity * m) : 0u;
}
