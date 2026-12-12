/*
 * The drum sampler (modules/drumsampler) and the drum channel's dynamic envelope (jim/dsp/drum_env.h, E163; the expression service,
 * E283): the initial settings change nothing (bit for bit), a shape does what the page draws, and the output doesn't
 * depend on the block size. The envelope's own arithmetic: tests/test_drum_env.c.
 */
#include "jim/dsp/drum_env.h"
#include "jim/engines/drumsampler.h"
#include "jim/expression_host.h"
#include "support/test.h"

static const jim_module *const m = &jim_engine_drumsampler;
static uint64_t state[1024];
static uint64_t bulk[(JIM_DRUMSAMPLER_CAPACITY * 2u + 8192u) / 8u];
#define LONG 44100u
static q31 out_l[LONG], out_r[LONG];

static jim_expression_host style; /* E283: the drum channel's expression, as the core keeps it */

static void fresh(void)
{
    jim_expression_host_init(&style, 1);
    CHECK(m->state_size <= sizeof state);
    for (uint32_t i = 0; i < sizeof state / sizeof state[0]; i++) {
        state[i] = 0;
    }
    const uint32_t bulk_bytes = m->bulk_size <= sizeof bulk ? m->bulk_size : 0u;
    jim_module_config config = { .max_frames = 64, .bulk = bulk_bytes ? bulk : 0, .bulk_bytes = bulk_bytes,
                                 .expression = &style.service };
    m->init(state, &config);
    int16_t *data = (int16_t *)(void *)bulk; /* a sample: 24 parts of 1000 frames, a steady level with a little ripple */
    for (uint32_t n = 0; n < 24000u; n++) {
        data[n] = (int16_t)(12000 + (int32_t)(n % 7u) * 100);
    }
    CHECK_EQ_I(m->load(state, 0, 24000u * 2u, 0), 0);
}

static void send(uint8_t type, uint8_t note, uint8_t param, q15 value)
{
    jim_event e = { .type = type, .note = note, .velocity = 127, .param = param, .value = value };
    m->handle_event(state, &e);
}

static void set_shape(q15 attack, q15 middle, q15 release, q15 region)
{
    jim_expression_host_set(&style, JIM_DRUM_ENV_ATTACK, attack);
    jim_expression_host_set(&style, JIM_DRUM_ENV_MIDDLE, middle);
    jim_expression_host_set(&style, JIM_DRUM_ENV_RELEASE, release);
    jim_expression_host_set(&style, JIM_DRUM_ENV_REGION, region);
}

/* Hits on a few keys, `frames` long, in blocks of `block`: the audio's hash. */
static uint32_t play(uint32_t block, uint32_t frames)
{
    static const uint8_t keys[] = { 0, 2, 6, 5 };
    uint32_t hash = TEST_HASH_START, done = 0;
    for (unsigned k = 0; k < sizeof keys / sizeof keys[0]; k++) {
        send(JIM_EVENT_NOTE_ON, (uint8_t)(JIM_DRUMSAMPLER_NOTE_BASE + keys[k]), 0, 0);
        const uint32_t end = done + frames;
        while (done < end) {
            const uint32_t n = end - done < block ? end - done : block;
            m->process(state, 0, 0, out_l + done % LONG, out_r + done % LONG, n);
            hash = test_hash_stereo(hash, out_l + done % LONG, out_r + done % LONG, n);
            done += n;
        }
    }
    return hash;
}

static void test_initial_settings_change_nothing(void)
{
    CHECK_EQ_I(m->kind, JIM_MODULE_DRUM);
    fresh();
    const uint32_t without = play(64, 4410);
    fresh();
    set_shape(Q15_MAX, Q15_MAX, Q15_MAX, JIM_DRUM_ENV_INITIAL_REGION); /* what the host sends first */
    CHECK_EQ_I(play(64, 4410), without);
    fresh();
    set_shape(Q15_MAX, Q15_MAX, Q15_MAX, 0); /* full levels: region alone changes nothing */
    CHECK_EQ_I(play(64, 4410), without);
    fresh();
    set_shape(Q15_MAX, Q15_MAX / 2, Q15_MAX, JIM_DRUM_ENV_INITIAL_REGION);
    CHECK(play(64, 4410) != without);
}

static void test_block_size_invariance(void)
{
    uint32_t hashes[4];
    static const uint32_t blocks[] = { 64, 1, 7, 32 };
    for (unsigned b = 0; b < 4; b++) {
        fresh();
        set_shape(0, Q15_MAX, 3000, 9000);
        hashes[b] = play(blocks[b], 3000);
    }
    CHECK_EQ_I(hashes[1], hashes[0]);
    CHECK_EQ_I(hashes[2], hashes[0]);
    CHECK_EQ_I(hashes[3], hashes[0]);
}

static int32_t peak(uint32_t from, uint32_t to)
{
    int32_t most = 0;
    for (uint32_t n = from; n < to; n++) {
        const int32_t a = out_l[n] < 0 ? -out_l[n] : out_l[n];
        most = a > most ? a : most;
    }
    return most;
}

/* One hit of `key` from frame 0, `frames` long, with a shape (or the initial one: attack < 0). */
static void hit(uint8_t key, int32_t attack, q15 middle, q15 release, q15 region, uint32_t frames)
{
    fresh();
    if (attack >= 0) {
        set_shape((q15)attack, middle, release, region);
    }
    send(JIM_EVENT_NOTE_ON, (uint8_t)(JIM_DRUMSAMPLER_NOTE_BASE + key), 0, 0);
    for (uint32_t done = 0; done < frames; done += 64u) {
        const uint32_t n = frames - done < 64u ? frames - done : 64u;
        m->process(state, 0, 0, out_l + done, out_r + done, n);
    }
}

static void test_shapes(void)
{
    /* a part of 1000 frames at its own pitch: the hit is 1000 frames, the plateau from 333 to 667 */
    hit(0, -1, 0, 0, 0, 1000);
    const int32_t flat_start = peak(16, 48), flat_middle = peak(400, 600);
    CHECK(flat_start > 0);
    hit(0, 0, Q15_MAX, Q15_MAX, JIM_DRUM_ENV_INITIAL_REGION, 1000); /* fade in over the first third */
    CHECK(peak(0, 16) < flat_start / 16);
    CHECK(peak(16, 48) < flat_start / 2);
    CHECK(peak(150, 200) > peak(16, 48));
    CHECK(peak(400, 600) >= flat_middle - flat_middle / 1000);
    hit(0, Q15_MAX, Q15_MAX, 0, JIM_DRUM_ENV_INITIAL_REGION, 1000); /* fade out over the last third */
    CHECK(peak(400, 600) >= flat_middle - flat_middle / 1000);
    CHECK(peak(900, 930) < flat_middle / 8);
    hit(0, Q15_MAX, Q15_MAX / 4, Q15_MAX, JIM_DRUM_ENV_INITIAL_REGION, 1000); /* a dip in the middle */
    const int32_t dip = peak(400, 600);
    CHECK(dip < flat_middle / 2 && dip > flat_middle / 8);
    CHECK(peak(16, 32) > dip);
    /* an octave down, the hit is twice as long: the plateau from 667 to 1333 */
    fresh();
    set_shape(0, Q15_MAX, Q15_MAX, JIM_DRUM_ENV_INITIAL_REGION);
    send(JIM_EVENT_TURN, JIM_DRUMSAMPLER_NOTE_BASE, JIM_DRUMSAMPLER_PITCH, -12); /* the key played last: 0 */
    send(JIM_EVENT_NOTE_ON, JIM_DRUMSAMPLER_NOTE_BASE, 0, 0);
    for (uint32_t done = 0; done < 2000u; done += 64u) {
        const uint32_t n = 2000u - done < 64u ? 2000u - done : 64u;
        m->process(state, 0, 0, out_l + done, out_r + done, n);
    }
    CHECK(peak(400, 500) < peak(800, 900));
    CHECK(peak(800, 1200) >= flat_middle - flat_middle / 1000);
}

int main(void)
{
    RUN(test_initial_settings_change_nothing);
    RUN(test_block_size_invariance);
    RUN(test_shapes);
    return test_summary();
}
