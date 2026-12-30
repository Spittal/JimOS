/* Where a module's kind goes, and a module put there (place.h). */
#include "place.h"

jim_place jim_place_of(const jim_module *m)
{
    switch (m->kind) {
    case JIM_MODULE_SYNTH: return (jim_place){ JIM_UNIT_SYNTH, 0, "synth", 1 };
    case JIM_MODULE_DRUM: return (jim_place){ JIM_UNIT_DRUM, 0, "drum", 1 };
    case JIM_MODULE_INPUT: return (jim_place){ JIM_UNIT_INPUT, 0, 0, 0 };
    case JIM_MODULE_EFFECT: return (jim_place){ JIM_UNIT_SYNTH, 1, 0, 1 };
    case JIM_MODULE_MASTER: return (jim_place){ JIM_UNIT_MASTER, 0, 0, 1 };
    case JIM_MODULE_NOTE: return (jim_place){ JIM_UNIT_SYNTH, JIM_NOTE_PLACE, 0, 1 };
    case JIM_MODULE_SYNTH_EXPRESSION: return (jim_place){ JIM_UNIT_SYNTH, JIM_STYLE_PLACE, 0, 1 };
    case JIM_MODULE_DRUM_EXPRESSION: return (jim_place){ JIM_UNIT_DRUM, JIM_STYLE_PLACE, 0, 1 };
    case JIM_MODULE_MODULATOR: return (jim_place){ JIM_UNIT_SYNTH, JIM_MOD_PLACE, 0, 1 };
    case JIM_MODULE_MULTITRACK: return (jim_place){ JIM_UNIT_TAPE, 0, "tape", 1 };
    case JIM_MODULE_MIXER: return (jim_place){ JIM_UNIT_MIXER, 0, "mixer", 1 };
    case JIM_MODULE_RECORDER: return (jim_place){ JIM_UNIT_RECORDER, 0, 0, 1 };
    case JIM_MODULE_CLOCK: return (jim_place){ JIM_UNIT_CLOCK, 0, 0, 1 };
    default: return (jim_place){ JIM_UNITS, 0, 0, 0 }; /* a utility: a page, no place in the audio path */
    }
}

int jim_place_put(const jim_module *m, const int16_t *values, void (*settle)(void))
{
    const jim_place at = jim_place_of(m);
    int r;
    switch (m->kind) {
    case JIM_MODULE_SYNTH:
    case JIM_MODULE_DRUM:
    case JIM_MODULE_INPUT:
        r = jim_os_set_source(at.unit, m, values, 0, 0, 0, 0);
        break;
    case JIM_MODULE_EFFECT:
        if (jim_os_chain_length(at.unit)) {
            (void)jim_os_remove(at.unit, 1);
            if (settle) {
                settle();
            }
        }
        r = jim_os_insert_loaded(at.unit, 1, m, values, 0, 0, 0, 0);
        break;
    default:
        if (at.unit == JIM_UNITS) {
            return -1;
        }
        r = jim_os_put_loaded(at.unit, at.place, m, values, 0, 0, 0);
        if (!r && m->kind == JIM_MODULE_MODULATOR) {
            r = jim_os_route(at.unit, 0, JIM_UNIT_SYNTH, 0, 0); /* it moves the source's first parameter */
        }
        break;
    }
    if (settle) {
        settle(); /* the old one let go, the new one's events in */
    }
    return r;
}
