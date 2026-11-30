#include "jim/input.h"

static const char *const key_names[JIM_KEY_NOTE_0] = {
    "",     "help", "tempo", "synth", "drum", "tape", "mixer", "t1",    "t2",    "t3",  "t4",  "lift",
    "drop", "split", "s1",   "s2",    "s3",   "s4",   "s5",    "s6",    "s7",    "s8",  "seq", "rec",
    "play", "stop", "left",  "right", "shift", "mic", "usb",   "enc1",  "enc2",  "enc3", "enc4",
};

static const char *const note_names[24] = {
    "f3", "f3#", "g3", "g3#", "a3", "a3#", "b3", "c4", "c4#", "d4", "d4#", "e4",
    "f4", "f4#", "g4", "g4#", "a4", "a4#", "b4", "c5", "c5#", "d5", "d5#", "e5",
};

static const char *const encoder_names[JIM_ENCODER_COUNT] = { "enc1", "enc2", "enc3", "enc4" };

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
