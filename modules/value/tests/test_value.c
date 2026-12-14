/*
 * Value's tests (docs/modules.md, "Testing"): the module alone, its services the test's own state. Silence is no
 * offset; a steady level is followed to its value in the attack's time and let go in the release's; the amount scales
 * and inverts; the gain; blue's list (the fixed sources, then the tracks) and save and load; the envelope's stages; the
 * notes, the tilt, the output's and MIDI's sources; the shift page's names with the source; the result the same
 * however the frames are cut into calls; and a golden hash over a run of changing levels.
 */
#include "jim/engines/value.h"
#include "support/module_checks.h"
#include "support/test.h"

static uint64_t memory[128];
static jim_levels_status levels;
static const jim_levels_service levels_service = { &levels };
static jim_output_status output;
static const jim_output_service output_service = { &output };
static jim_motion motion;
static jim_midi_status midi;
static const jim_midi_service midi_service = { &midi, 0 };

static void *fresh(void)
{
    CHECK(jim_engine_value.state_size <= sizeof memory);
    for (uint32_t i = 0; i < sizeof memory / sizeof memory[0]; i++) {
        memory[i] = 0;
    }
    levels = (jim_levels_status){ 0 };
    output = (jim_output_status){ .volume = -1 };
    motion = (jim_motion){ 0 };
    midi = (jim_midi_status){ 0 };
    const jim_module_config config = { .max_frames = 64u, .levels = &levels_service, .output = &output_service,
                                       .motion = &motion, .midi = &midi_service };
    jim_engine_value.init(memory, &config);
    return memory;
}

static void send(const jim_event *e)
{
    jim_engine_value.handle_event(memory, e);
}

static void param(uint8_t p, q15 v)
{
    send(&(jim_event){ .type = JIM_EVENT_PARAM, .param = p, .value = v });
}

static void turn(uint8_t p, int16_t detents)
{
    send(&(jim_event){ .type = JIM_EVENT_TURN, .param = p, .value = detents });
}

static void source(uint32_t id)
{
    param(VALUE_PARAM_SOURCE, (q15)(id * Q15_MAX / (VALUE_SOURCES - 1u)));
}

static void note(int on, uint8_t n, uint8_t velocity)
{
    send(&(jim_event){ .type = on ? JIM_EVENT_NOTE_ON : JIM_EVENT_NOTE_OFF, .note = n, .velocity = velocity });
}

static void midi_in(uint8_t kind, uint8_t number, uint8_t value, int16_t bend)
{
    midi.queue[midi.received % JIM_MIDI_QUEUE] = (jim_midi_message){ .kind = kind, .number = number, .value = value,
                                                                      .bend = bend };
    midi.received++;
}

/* `frames` frames in calls of `call` frames; the last offset. */
static q15 run(uint32_t frames, uint32_t call)
{
    q15 v = 0;
    for (uint32_t done = 0; done < frames; done += call) {
        v = jim_engine_value.modulate(memory, call);
    }
    return v;
}

static int same(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++, b++;
    }
    if (*a != *b) {
        test_print("    shown: ");
        test_print(a);
        test_print("\n");
    }
    return *a == *b;
}

static int shown(uint32_t p, const char *want)
{
    char text[24];
    jim_engine_value.show(memory, p, text, sizeof text);
    return same(text, want);
}

static int32_t absolute(int32_t x)
{
    return x < 0 ? -x : x;
}

static void test_descriptor(void)
{
    const jim_module *m = &jim_engine_value;
    jim_test_descriptor(m, JIM_MODULE_MODULATOR, 0);
    CHECK(m->modulate != 0 && m->process == 0 && m->controls != 0);
    CHECK(m->params[2].name == 0 && m->params[3].name == 0); /* the host's: the target */
    CHECK(m->endless == (0xFFu & ~(1u << VALUE_PARAM_AMOUNT) & ~0xCu)); /* all the module's but the amount */
}

static void test_silence_is_nothing(void)
{
    fresh();
    param(VALUE_PARAM_AMOUNT, Q15_MAX);
    CHECK_EQ_I(run(44100u, 64u), 0);
}

/* A full-scale level at +100%: the attack's time constant to 63 %, then all of it; the release's back down. */
static void test_attack_and_release(void)
{
    fresh();
    param(VALUE_PARAM_AMOUNT, Q15_MAX);
    param(VALUE_PARAM_SHIFT_1, 16384); /* 1 ms x 1000^0.5: 31.6 ms, 1394 frames */
    param(VALUE_PARAM_SHIFT_2, 16384); /* 10 ms x 500^0.5: 224 ms, 9861 frames */
    levels.live = 32767;
    const q15 at = run(1408u, 64u); /* 22 calls: 1408 frames, a time constant and a little */
    CHECK(at > 20400 && at < 21000); /* 1 - e^-1.01: 63.6 % of 32767 is 20840 */
    CHECK(run(44100u, 64u) >= 32700);
    levels.live = 0;
    const q15 down = run(9856u, 64u); /* 154 calls, a release's time constant */
    CHECK(down > 11800 && down < 12300); /* e^-1: 36.8 % is 12054 */
    CHECK(run(441000u, 64u) == 0);
}

static void test_amount_and_gain(void)
{
    fresh();
    levels.live = 16384;
    param(VALUE_PARAM_AMOUNT, 16384); /* the middle: none */
    CHECK_EQ_I(run(44100u, 64u), 0);
    param(VALUE_PARAM_AMOUNT, 0); /* -100% */
    CHECK(absolute(run(44100u, 64u) + 16384) < 40);
    param(VALUE_PARAM_AMOUNT, Q15_MAX);
    CHECK(absolute(run(44100u, 64u) - 16383) < 40);
    param(VALUE_PARAM_SHIFT_3, (q15)(Q15_MAX / 4)); /* +6 dB: twice as loud */
    CHECK(absolute(run(44100u, 64u) - 32700) < 120);
    param(VALUE_PARAM_SHIFT_3, Q15_MAX); /* +24 dB: at most full scale */
    CHECK(run(44100u, 64u) >= 32700);
    turn(VALUE_PARAM_SHIFT_3, -100); /* endless: a hundredth a detent, back to +0 dB */
    CHECK(shown(VALUE_PARAM_SHIFT_3, "+0db"));
    CHECK(absolute(run(44100u, 64u) - 16383) < 40);
}

/* Blue's list: the live sound, the master and the rest, then the tracks; a PARAM picks by id; save and load. */
static void test_list(void)
{
    fresh();
    param(VALUE_PARAM_AMOUNT, Q15_MAX);
    levels.tracks = 4;
    levels.track[2] = 32767;
    turn(VALUE_PARAM_SOURCE, 1);
    CHECK(shown(VALUE_PARAM_SOURCE, "master"));
    turn(VALUE_PARAM_SOURCE, 1);
    CHECK(shown(VALUE_PARAM_SOURCE, "envelope"));
    turn(VALUE_PARAM_SOURCE, 9);
    CHECK(shown(VALUE_PARAM_SOURCE, "bend"));
    turn(VALUE_PARAM_SOURCE, 3); /* tracks 1, 2, 3 */
    CHECK(shown(VALUE_PARAM_SOURCE, "track 3"));
    CHECK(run(44100u, 64u) >= 32700);
    turn(VALUE_PARAM_SOURCE, 5); /* past the last: track 4 */
    CHECK(shown(VALUE_PARAM_SOURCE, "track 4"));
    CHECK_EQ_I(run(441000u, 64u), 0);
    turn(VALUE_PARAM_SOURCE, -100);
    CHECK(shown(VALUE_PARAM_SOURCE, "live"));
    source(VALUE_TRACK_1 + 2u); /* a PARAM event: track 3 */
    CHECK(shown(VALUE_PARAM_SOURCE, "track 3"));
    turn(VALUE_PARAM_SHIFT_2, 20);
    uint8_t saved[32];
    const uint32_t bytes = jim_engine_value.save(memory, saved, sizeof saved);
    CHECK(bytes > 0);
    levels.tracks = 0; /* the mixer gone: nothing measured, the source kept */
    CHECK_EQ_I(run(441000u, 64u), 0);
    CHECK(shown(VALUE_PARAM_SOURCE, "track 3"));
    fresh();
    CHECK_EQ_I(jim_engine_value.load(memory, saved, bytes, jim_engine_value.state_version), 0);
    CHECK(shown(VALUE_PARAM_SOURCE, "track 3"));
    CHECK(shown(VALUE_PARAM_SHIFT_2, "417ms")); /* the release kept */
    CHECK_EQ_I(jim_engine_value.load(memory, saved, bytes, 99), -1);
}

/* The envelope: attack to full, decay to the sustain while held, release to none when the last key is let go. */
static void test_envelope(void)
{
    fresh();
    param(VALUE_PARAM_AMOUNT, Q15_MAX);
    source(VALUE_ENVELOPE);
    param(VALUE_PARAM_SHIFT_1, 0);        /* attack: 1 ms */
    param(VALUE_PARAM_SHIFT_2, 0);        /* decay: 10 ms */
    param(VALUE_PARAM_SHIFT_3, 16384);    /* sustain: 50 % */
    param(VALUE_PARAM_SHIFT_4, 0);        /* release: 10 ms */
    CHECK_EQ_I(run(4410u, 64u), 0);       /* no note: nothing */
    note(1, 60, 100);
    q15 top = 0;
    for (uint32_t c = 0; c < 4u; c++) {   /* 256 frames: it reaches full on the way */
        const q15 v = run(64u, 64u);
        top = v > top ? v : top;
    }
    CHECK(top >= 32000);
    CHECK(absolute(run(44100u, 64u) - 16384) < 40); /* held: the sustain */
    note(1, 64, 100);
    note(0, 60, 0);                                 /* one key still held */
    CHECK(absolute(run(4410u, 64u) - 16384) < 400); /* restarted, back at the sustain */
    note(0, 64, 0);
    CHECK_EQ_I(run(44100u, 64u), 0);                /* released */
}

static void test_notes(void)
{
    fresh();
    param(VALUE_PARAM_AMOUNT, Q15_MAX);
    param(VALUE_PARAM_SHIFT_1, 0);
    param(VALUE_PARAM_SHIFT_2, 0);
    source(VALUE_VELOCITY);
    note(1, 72, 127);
    CHECK(run(44100u, 64u) >= 32700);
    note(0, 72, 0); /* velocity is held after the note */
    note(1, 36, 64);
    CHECK(absolute(run(44100u, 64u) - 16512) < 40);
    source(VALUE_NOTE); /* the last note, 36: two octaves under C4, half way down */
    CHECK(absolute(run(44100u, 64u) + 16383) < 40);
    note(1, 60, 1);
    CHECK(absolute(run(44100u, 64u)) < 40);
}

static void test_tilt_and_output(void)
{
    fresh();
    param(VALUE_PARAM_AMOUNT, Q15_MAX);
    param(VALUE_PARAM_SHIFT_1, 0);
    param(VALUE_PARAM_SHIFT_2, 0);
    motion = (jim_motion){ .x_mg = -500, .y_mg = 250, .z_mg = 2000, .readings = 1 };
    source(VALUE_TILT_X);
    CHECK(absolute(run(44100u, 64u) + 16383) < 40);
    source(VALUE_TILT_Y);
    CHECK(absolute(run(44100u, 64u) - 8191) < 40);
    source(VALUE_TILT_Z); /* past 1 g: full */
    CHECK(run(44100u, 64u) >= 32700);
    source(VALUE_VOLUME); /* the platform reads none */
    CHECK_EQ_I(run(44100u, 64u), 0);
    output.volume = 500;
    CHECK(absolute(run(44100u, 64u) - 16383) < 40);
    source(VALUE_MASTER);
    output.peak = 8192;
    CHECK(absolute(run(44100u, 64u) - 8192) < 40);
}

static void test_midi(void)
{
    fresh();
    param(VALUE_PARAM_AMOUNT, Q15_MAX);
    param(VALUE_PARAM_SHIFT_1, 0);
    param(VALUE_PARAM_SHIFT_2, 0);
    source(VALUE_MOD_WHEEL);
    midi_in(JIM_MIDI_CONTROL, 7, 127, 0); /* another controller: nothing */
    CHECK_EQ_I(run(44100u, 64u), 0);
    midi_in(JIM_MIDI_CONTROL, 1, 127, 0);
    CHECK(run(44100u, 64u) >= 32700);
    source(VALUE_PRESSURE);
    midi_in(JIM_MIDI_PRESSURE, 0, 64, 0);
    CHECK(absolute(run(44100u, 64u) - 16512) < 40);
    source(VALUE_BEND);
    midi_in(JIM_MIDI_BEND, 0, 0, -8192);
    CHECK(run(44100u, 64u) <= -32700);
}

/* The shift page: attack, release, gain for a source followed; attack, decay, sustain, release for the envelope. */
static void test_controls(void)
{
    fresh();
    const jim_controls *c = jim_engine_value.controls(memory);
    CHECK(same(c->params[VALUE_PARAM_SHIFT_2].name, "release"));
    CHECK(same(c->params[VALUE_PARAM_SHIFT_3].name, "gain"));
    CHECK(c->params[VALUE_PARAM_SHIFT_4].name == 0);
    source(VALUE_ENVELOPE);
    c = jim_engine_value.controls(memory);
    CHECK(same(c->params[VALUE_PARAM_SHIFT_1].name, "attack"));
    CHECK(same(c->params[VALUE_PARAM_SHIFT_2].name, "decay"));
    CHECK(same(c->params[VALUE_PARAM_SHIFT_3].name, "sustain"));
    CHECK(same(c->params[VALUE_PARAM_SHIFT_4].name, "release"));
    CHECK(shown(VALUE_PARAM_SHIFT_3, "50%"));
    CHECK(shown(VALUE_PARAM_SHIFT_4, "120ms"));
    CHECK(c->endless == jim_engine_value.endless);
}

/* A level that changes every 256 frames, followed in calls of 64, 32 and 16: within a few steps of each other. */
static uint32_t pattern(uint32_t frame)
{
    return (frame / 256u * 7919u) % 32768u;
}

static void test_the_same_however_it_is_called(void)
{
    static q15 seen[3][200];
    const uint32_t calls[3] = { 64u, 32u, 16u };
    for (uint32_t k = 0; k < 3u; k++) {
        fresh();
        param(VALUE_PARAM_AMOUNT, Q15_MAX);
        param(VALUE_PARAM_SHIFT_1, 0);
        for (uint32_t b = 0; b < 200u; b++) {
            levels.live = (uint16_t)pattern(b * 256u);
            seen[k][b] = run(256u, calls[k]);
        }
    }
    for (uint32_t b = 0; b < 200u; b++) {
        CHECK(absolute(seen[0][b] - seen[1][b]) <= 4);
        CHECK(absolute(seen[0][b] - seen[2][b]) <= 4);
    }
}

/* Golden: every offset over two seconds of changing levels on a track, then of an envelope played, in the core's
 * chunks. Changes only on purpose. */
static void test_golden(void)
{
    fresh();
    param(VALUE_PARAM_AMOUNT, 4096); /* -75% */
    param(VALUE_PARAM_SHIFT_3, 8000);
    levels.tracks = 8;
    source(VALUE_TRACK_1 + 1u);
    uint32_t hash = 2166136261u;
    for (uint32_t c = 0; c < 1378u; c++) { /* 64-frame chunks: 2 s */
        levels.track[1] = (uint16_t)pattern(c * 64u);
        const uint16_t v = (uint16_t)jim_engine_value.modulate(memory, 64u);
        hash = (hash ^ (v & 0xFFu)) * 16777619u;
        hash = (hash ^ (v >> 8)) * 16777619u;
    }
    source(VALUE_ENVELOPE);
    for (uint32_t c = 0; c < 1378u; c++) {
        if (c % 300u == 0u) {
            note(1, 60, 100);
        } else if (c % 300u == 150u) {
            note(0, 60, 0);
        }
        const uint16_t v = (uint16_t)jim_engine_value.modulate(memory, 64u);
        hash = (hash ^ (v & 0xFFu)) * 16777619u;
        hash = (hash ^ (v >> 8)) * 16777619u;
    }
    CHECK_EQ_I(hash, 4291972133u);
}

static void test_show(void)
{
    fresh();
    CHECK(jim_engine_value.show(memory, VALUE_PARAM_SOURCE, (char[24]){ 0 }, 24) >= 0);
    CHECK(shown(VALUE_PARAM_SOURCE, "live"));
    CHECK(shown(VALUE_PARAM_AMOUNT, "+50%"));
    param(VALUE_PARAM_SHIFT_1, 0);
    CHECK(shown(VALUE_PARAM_SHIFT_1, "1.0ms"));
    param(VALUE_PARAM_SHIFT_1, Q15_MAX);
    CHECK(shown(VALUE_PARAM_SHIFT_1, "1.0s"));
    param(VALUE_PARAM_SHIFT_2, Q15_MAX);
    CHECK(shown(VALUE_PARAM_SHIFT_2, "5.0s"));
    param(VALUE_PARAM_SHIFT_2, 0);
    CHECK(shown(VALUE_PARAM_SHIFT_2, "10ms"));
    param(VALUE_PARAM_SHIFT_3, Q15_MAX);
    CHECK(shown(VALUE_PARAM_SHIFT_3, "+24db"));
    CHECK_EQ_I(jim_engine_value.show(memory, VALUE_PARAM_SHIFT_4, (char[24]){ 0 }, 24), -2); /* none here */
}

static void test_without_the_services(void)
{
    for (uint32_t i = 0; i < sizeof memory / sizeof memory[0]; i++) {
        memory[i] = 0;
    }
    const jim_module_config config = { .max_frames = 64u };
    jim_engine_value.init(memory, &config);
    param(VALUE_PARAM_AMOUNT, Q15_MAX);
    for (uint32_t id = 0; id < VALUE_SOURCES; id++) {
        if (id != VALUE_ENVELOPE && id != VALUE_VELOCITY && id != VALUE_NOTE) {
            source(id);
            CHECK_EQ_I(run(4410u, 64u), 0);
        }
    }
    turn(VALUE_PARAM_SOURCE, -100);
    turn(VALUE_PARAM_SOURCE, 1);
    CHECK(shown(VALUE_PARAM_SOURCE, "master")); /* no tracks in the list */
}

int main(void)
{
    RUN(test_descriptor);
    RUN(test_silence_is_nothing);
    RUN(test_attack_and_release);
    RUN(test_amount_and_gain);
    RUN(test_list);
    RUN(test_envelope);
    RUN(test_notes);
    RUN(test_tilt_and_output);
    RUN(test_midi);
    RUN(test_controls);
    RUN(test_the_same_however_it_is_called);
    RUN(test_golden);
    RUN(test_show);
    RUN(test_without_the_services);
    return test_summary();
}
