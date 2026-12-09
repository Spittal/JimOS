/*
 * The core's signals (signal.h, ADR 0017).
 */
#include "signal.h"

#include "jim/module.h" /* JIM_COLD: main loop only, so in SDRAM on the unit (E95) */

static struct {
    int32_t value[JIM_SIGNALS];
    uint32_t revision;
    unsigned effects;
    uint8_t effect_of[JIM_SIGNAL_EFFECTS];
    jim_signal_effect_fn effect[JIM_SIGNAL_EFFECTS];
} sig;

JIM_COLD void jim_signals_init(void)
{
    for (unsigned s = 0; s < JIM_SIGNALS; s++) {
        sig.value[s] = 0;
    }
    sig.value[JIM_SIGNAL_BATTERY] = -1;
    sig.value[JIM_SIGNAL_CHARGING] = -1;
    sig.value[JIM_SIGNAL_SPEAKER] = 1;
    sig.value[JIM_SIGNAL_VOLUME] = -1;
    sig.revision = 0;
    sig.effects = 0;
}

JIM_COLD int32_t jim_signal_get(jim_signal s)
{
    return (unsigned)s < JIM_SIGNALS ? sig.value[s] : 0;
}

JIM_COLD void jim_signal_set(jim_signal s, int32_t value)
{
    if ((unsigned)s >= JIM_SIGNALS || sig.value[s] == value) {
        return;
    }
    const int32_t was = sig.value[s];
    sig.value[s] = value;
    sig.revision++;
    for (unsigned e = 0; e < sig.effects; e++) {
        if (sig.effect_of[e] == (uint8_t)s) {
            sig.effect[e](value, was);
        }
    }
}

JIM_COLD uint32_t jim_signals_revision(void)
{
    return sig.revision;
}

JIM_COLD int jim_signal_effect(jim_signal s, jim_signal_effect_fn fn)
{
    if ((unsigned)s >= JIM_SIGNALS || !fn || sig.effects >= JIM_SIGNAL_EFFECTS) {
        return -1;
    }
    sig.effect_of[sig.effects] = (uint8_t)s;
    sig.effect[sig.effects] = fn;
    sig.effects++;
    return 0;
}
