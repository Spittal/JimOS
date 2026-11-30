#include "jim/input.h"

static const char *const key_names[JIM_KEY_NOTE_0] = {
    "",          "help",     "metronome",  "synth",       "drum",        "tape",        "mixer",
    "t1",        "t2",       "t3",         "t4",          "lift",        "drop",        "split",
    "left",      "right",    "record",     "play",        "stop",        "sequencer",   "mic",
    "com",       "shift",    "octave-",    "octave+",     "blue-press",  "green-press", "white-press",
    "orange-press",
};

static const char *const note_names[24] = {
    "note0",  "note1",  "note2",  "note3",  "note4",  "note5",  "note6",  "note7",
    "note8",  "note9",  "note10", "note11", "note12", "note13", "note14", "note15",
    "note16", "note17", "note18", "note19", "note20", "note21", "note22", "note23",
};

static const char *const encoder_names[JIM_ENCODER_COUNT] = { "blue", "green", "white", "orange" };

static int same(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

const char *jim_key_name(jim_key key)
{
    if (key > JIM_KEY_NONE && key < JIM_KEY_NOTE_0) {
        return key_names[key];
    }
    if (key >= JIM_KEY_NOTE_0 && key <= JIM_KEY_NOTE_LAST) {
        return note_names[key - JIM_KEY_NOTE_0];
    }
    return "";
}

const char *jim_encoder_name(jim_encoder encoder)
{
    return (unsigned)encoder < JIM_ENCODER_COUNT ? encoder_names[encoder] : "";
}

jim_key jim_key_from_name(const char *name)
{
    for (int k = JIM_KEY_NONE + 1; k < JIM_KEY_COUNT; k++) {
        if (same(name, jim_key_name((jim_key)k))) {
            return (jim_key)k;
        }
    }
    return JIM_KEY_NONE;
}

jim_encoder jim_encoder_from_name(const char *name)
{
    for (int e = 0; e < JIM_ENCODER_COUNT; e++) {
        if (same(name, encoder_names[e])) {
            return (jim_encoder)e;
        }
    }
    return JIM_ENCODER_COUNT;
}
