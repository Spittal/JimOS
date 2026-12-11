/*
 * The follower's tests (docs/modules.md, "Testing"): the module alone, its levels service the test's own state. Silence
 * is no offset; a steady level is followed to its value in the attack's time and let go in the release's; the amount
 * scales and inverts; the gain; the source picks the live sound or a track (one past what is measured reads nothing);
 * the result is the same however the frames are cut into calls; and a golden hash over a run of changing levels.
 */
#include "jim/engines/follower.h"
#include "support/test.h"

static uint64_t memory[64];
static jim_levels_status levels;
static const jim_levels_service service = { &levels };

static void *fresh(void)
{
    CHECK(jim_engine_follower.state_size <= sizeof memory);
    for (uint32_t i = 0; i < sizeof memory / sizeof memory[0]; i++) {
        memory[i] = 0;
    }
    levels = (jim_levels_status){ 0 };
    const jim_module_config config = { .max_frames = 64u, .levels = &service };
    jim_engine_follower.init(memory, &config);
    return memory;
}

static void param(uint8_t p, q15 v)
{
    const jim_event e = { .type = JIM_EVENT_PARAM, .param = p, .value = v };
    jim_engine_follower.handle_event(memory, &e);
}

static void turn(int16_t detents)
{
    const jim_event e = { .type = JIM_EVENT_TURN, .param = FOLLOWER_PARAM_SOURCE, .value = detents };
    jim_engine_follower.handle_event(memory, &e);
}

/* `frames` frames in calls of `call` frames; the last offset. */
static q15 run(uint32_t frames, uint32_t call)
{
    q15 v = 0;
    for (uint32_t done = 0; done < frames; done += call) {
        v = jim_engine_follower.modulate(memory, call);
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

static int32_t absolute(int32_t x)
{
    return x < 0 ? -x : x;
}

static void test_descriptor(void)
{
    const jim_module *m = &jim_engine_follower;
    CHECK_EQ_I(m->abi_version, JIM_MODULE_ABI_VERSION);
    CHECK_EQ_I(m->kind, JIM_MODULE_MODULATOR);
    CHECK(m->modulate != 0 && m->process == 0);
    CHECK(m->params[2].name == 0 && m->params[3].name == 0); /* the host's: the target */
    CHECK(m->endless == 1u << FOLLOWER_PARAM_SOURCE);
}

static void test_silence_is_nothing(void)
{
    fresh();
    param(FOLLOWER_PARAM_AMOUNT, Q15_MAX);
    CHECK_EQ_I(run(44100u, 64u), 0);
}

/* A full-scale level at +100%: the attack's time constant to 63 %, then all of it; the release's back down. */
static void test_attack_and_release(void)
{
    fresh();
    param(FOLLOWER_PARAM_AMOUNT, Q15_MAX);
    param(FOLLOWER_PARAM_ATTACK, 16384);  /* 1 ms x 1000^0.5: 31.6 ms, 1394 frames */
    param(FOLLOWER_PARAM_RELEASE, 16384); /* 10 ms x 500^0.5: 224 ms, 9861 frames */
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
    param(FOLLOWER_PARAM_AMOUNT, 16384); /* the middle: none */
    CHECK_EQ_I(run(44100u, 64u), 0);
    param(FOLLOWER_PARAM_AMOUNT, 0); /* -100% */
    const q15 inverted = run(44100u, 64u);
    CHECK(absolute(inverted + 16384) < 40);
    param(FOLLOWER_PARAM_AMOUNT, Q15_MAX);
    CHECK(absolute(run(44100u, 64u) - 16383) < 40);
    param(FOLLOWER_PARAM_GAIN, (q15)(Q15_MAX / 4)); /* +6 dB: twice as loud */
    CHECK(absolute(run(44100u, 64u) - 32700) < 120);
    param(FOLLOWER_PARAM_GAIN, Q15_MAX); /* +24 dB: at most full scale */
    CHECK(run(44100u, 64u) >= 32700);
}

static void test_sources(void)
{
    fresh();
    param(FOLLOWER_PARAM_AMOUNT, Q15_MAX);
    levels.live = 0;
    levels.tracks = 4;
    levels.track[2] = 32767;
    turn(3); /* live, track 1, 2, 3 */
    CHECK(run(44100u, 64u) >= 32700);
    turn(5); /* past the last: track 4 */
    CHECK_EQ_I(run(441000u, 64u), 0);
    turn(-10); /* live */
    CHECK_EQ_I(run(64u, 64u), 0);
    param(FOLLOWER_PARAM_SOURCE, (q15)(3 * Q15_MAX / JIM_TRACKS_MAX)); /* a PARAM event: track 3 */
    CHECK(run(44100u, 64u) >= 32700);
    uint8_t saved[16];
    const uint32_t bytes = jim_engine_follower.save(memory, saved, sizeof saved);
    CHECK(bytes > 0);
    levels.tracks = 0; /* the mixer gone: nothing measured, the source kept */
    CHECK_EQ_I(run(441000u, 64u), 0);
    fresh();
    CHECK_EQ_I(jim_engine_follower.load(memory, saved, bytes, jim_engine_follower.state_version), 0);
    param(FOLLOWER_PARAM_AMOUNT, Q15_MAX);
    levels.tracks = 4;
    levels.track[2] = 32767;
    CHECK(run(44100u, 64u) >= 32700); /* track 3 again */
    CHECK_EQ_I(jim_engine_follower.load(memory, saved, bytes, 99), -1);
}

/* A level that changes every 256 frames, followed in calls of 64, 32 and 16: within a few steps of each other. */
static uint32_t pattern(uint32_t frame)
{
    return (frame / 256u * 7919u) % 32768u;
}

static void test_the_same_however_it_is_called(void)
{
    q15 seen[3][200];
    const uint32_t calls[3] = { 64u, 32u, 16u };
    for (uint32_t k = 0; k < 3u; k++) {
        fresh();
        param(FOLLOWER_PARAM_AMOUNT, Q15_MAX);
        param(FOLLOWER_PARAM_ATTACK, 0);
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

/* Golden: every offset over two seconds of changing levels on a track, in the core's chunks. Changes only on purpose. */
static void test_golden(void)
{
    fresh();
    param(FOLLOWER_PARAM_AMOUNT, 4096); /* -75% */
    param(FOLLOWER_PARAM_GAIN, 8000);
    levels.tracks = 8;
    turn(2);
    uint32_t hash = 2166136261u;
    for (uint32_t c = 0; c < 1378u; c++) { /* 64-frame chunks: 2 s */
        levels.track[1] = (uint16_t)pattern(c * 64u);
        const uint16_t v = (uint16_t)jim_engine_follower.modulate(memory, 64u);
        hash = (hash ^ (v & 0xFFu)) * 16777619u;
        hash = (hash ^ (v >> 8)) * 16777619u;
    }
    CHECK_EQ_I(hash, 3963661471u);
}

static void test_show(void)
{
    fresh();
    char text[24];
    CHECK(jim_engine_follower.show(memory, FOLLOWER_PARAM_SOURCE, text, sizeof text) >= 0);
    CHECK(same(text, "live"));
    levels.tracks = 8;
    turn(8);
    jim_engine_follower.show(memory, FOLLOWER_PARAM_SOURCE, text, sizeof text);
    CHECK(same(text, "track 8"));
    jim_engine_follower.show(memory, FOLLOWER_PARAM_AMOUNT, text, sizeof text);
    CHECK(same(text, "+50%"));
    param(FOLLOWER_PARAM_ATTACK, 0);
    jim_engine_follower.show(memory, FOLLOWER_PARAM_ATTACK, text, sizeof text);
    CHECK(same(text, "1.0ms"));
    param(FOLLOWER_PARAM_ATTACK, Q15_MAX);
    jim_engine_follower.show(memory, FOLLOWER_PARAM_ATTACK, text, sizeof text);
    CHECK(same(text, "1.0s"));
    param(FOLLOWER_PARAM_RELEASE, Q15_MAX);
    jim_engine_follower.show(memory, FOLLOWER_PARAM_RELEASE, text, sizeof text);
    CHECK(same(text, "5.0s"));
    param(FOLLOWER_PARAM_RELEASE, 0);
    jim_engine_follower.show(memory, FOLLOWER_PARAM_RELEASE, text, sizeof text);
    CHECK(same(text, "10ms"));
    param(FOLLOWER_PARAM_GAIN, Q15_MAX);
    jim_engine_follower.show(memory, FOLLOWER_PARAM_GAIN, text, sizeof text);
    CHECK(same(text, "+24db"));
}

static void test_without_the_service(void)
{
    for (uint32_t i = 0; i < sizeof memory / sizeof memory[0]; i++) {
        memory[i] = 0;
    }
    const jim_module_config config = { .max_frames = 64u };
    jim_engine_follower.init(memory, &config);
    param(FOLLOWER_PARAM_AMOUNT, Q15_MAX);
    CHECK_EQ_I(run(4410u, 64u), 0);
    turn(3);
    char text[24];
    jim_engine_follower.show(memory, FOLLOWER_PARAM_SOURCE, text, sizeof text);
    CHECK(same(text, "live")); /* no tracks to choose */
}

int main(void)
{
    RUN(test_descriptor);
    RUN(test_silence_is_nothing);
    RUN(test_attack_and_release);
    RUN(test_amount_and_gain);
    RUN(test_sources);
    RUN(test_the_same_however_it_is_called);
    RUN(test_golden);
    RUN(test_show);
    RUN(test_without_the_service);
    return test_summary();
}
