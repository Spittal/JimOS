/*
 * The dynamic envelope (jim/dsp/drum_env.h, E163): its exact semantics against a 64-bit reference (every region, a
 * sweep of levels and phases), how close it is to the curve it stands for, the ends, the step over a hit; then both
 * drum engines: the initial settings change nothing (bit for bit), shapes do what the page draws, and the output
 * doesn't depend on the block size.
 */
#include "jim/expression_host.h"
#include "jim/dsp/drum_env.h"
#include "jim/engines/drumsampler.h"
#include "jim/engines/drumsynth.h"
#include "support/test.h"

static uint32_t rng = 0x2468ACE1u;

static uint32_t next(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

static jim_drum_env_shape shape_of(q15 attack, q15 middle, q15 release, q15 region)
{
    jim_drum_env_shape s;
    jim_drum_env_init(&s);
    jim_drum_env_set(&s, JIM_DRUM_ENV_ATTACK, attack);
    jim_drum_env_set(&s, JIM_DRUM_ENV_MIDDLE, middle);
    jim_drum_env_set(&s, JIM_DRUM_ENV_RELEASE, release);
    jim_drum_env_set(&s, JIM_DRUM_ENV_REGION, region);
    return s;
}

/* The definition, in 64-bit arithmetic and from the settings alone. */
static int64_t floor_div(int64_t a, int64_t b)
{
    const int64_t q = a / b;
    return q * b > a ? q - 1 : q;
}

static int32_t reference_level(int64_t a, int64_t m, int64_t r, int64_t region, uint32_t phase)
{
    const int64_t p0 = (region * 43691) >> 15, p1 = p0 + 21845;
    if (phase == 0xFFFFFFFFu) {
        return (int32_t)r;
    }
    const int64_t x = phase >> 16;
    int64_t from, to, u;
    if (x < p0) {
        from = a, to = m, u = (x * floor_div(1LL << 31, p0)) >> 16;
    } else if (x < p1) {
        return (int32_t)m;
    } else {
        from = m, to = r, u = ((x - p1) * floor_div(1LL << 31, 65536 - p1)) >> 16;
    }
    const int64_t c = ((32768 - u) * (32768 - u)) >> 15;
    return (int32_t)(to + floor_div((from - to) * c, 32768));
}

/* The curve it stands for, exactly: to + (from - to) (1 - d / len)^2, in 2^-16 of a Q15 step. */
static int64_t ideal_level_x65536(int64_t a, int64_t m, int64_t r, int64_t region, uint32_t phase)
{
    const int64_t p0 = (region * 43691) >> 15, p1 = p0 + 21845;
    const int64_t x = phase >> 16;
    int64_t from, to, d, len;
    if (x < p0) {
        from = a, to = m, d = x, len = p0;
    } else if (x < p1) {
        return m * 65536;
    } else {
        from = m, to = r, d = x - p1, len = 65536 - p1;
    }
    /* (len - d)^2 / len^2 in Q32, then times (from - to) */
    const int64_t share = floor_div((len - d) * (len - d) << 16, len * len) << 16;
    return to * 65536 + floor_div((from - to) * share, 1LL << 16);
}

static void test_against_reference(void)
{
    uint32_t checked = 0;
    int64_t worst = 0;
    for (int32_t region = 0; region <= Q15_MAX; region += region < 64 || region > Q15_MAX - 64 ? 1 : 97) {
        const q15 a = (q15)(next() & 0x7FFF), m = (q15)(next() & 0x7FFF), r = (q15)(next() & 0x7FFF);
        const jim_drum_env_shape s = shape_of(a, m, r, (q15)region);
        const uint32_t p0 = s.p0, p1 = s.p1;
        const uint32_t edges[] = { 0u, 1u, 0xFFFFu, 0x10000u, (p0 << 16) - 1u, p0 << 16, (p1 << 16) - 1u, p1 << 16,
                                   0xFFFEFFFFu, 0xFFFF0000u, 0xFFFFFFFEu, 0xFFFFFFFFu };
        for (unsigned i = 0; i < sizeof edges / sizeof edges[0] + 64u; i++) {
            const uint32_t phase = i < sizeof edges / sizeof edges[0] ? edges[i] : next();
            const int32_t got = jim_drum_env_level(&s, phase), want = reference_level(a, m, r, region, phase);
            CHECK_EQ_I(got, want);
            if (phase != 0xFFFFFFFFu) {
                const int64_t ideal = ideal_level_x65536(a, m, r, region, phase);
                int64_t err = (int64_t)got * 65536 - ideal;
                err = err < 0 ? -err : err;
                worst = err > worst ? err : worst;
            }
            checked++;
        }
    }
    test_print("     levels checked ");
    test_print_int(checked);
    test_print(", worst against the curve (Q15 steps x 65536) ");
    test_print_int(worst);
    test_print("\n");
    CHECK(worst <= 4 * 65536); /* within 4 Q15 steps (-78 dB) of the exact curve */
}

static void test_ends_and_shape(void)
{
    const jim_drum_env_shape s = shape_of(1000, 30000, 5000, JIM_DRUM_ENV_INITIAL_REGION);
    CHECK_EQ_I(s.p0, 21844);
    CHECK_EQ_I(s.p1, 43689);
    CHECK(!s.flat);
    CHECK_EQ_I(jim_drum_env_level(&s, 0), 1000);                   /* the attack level at the start */
    CHECK_EQ_I(jim_drum_env_level(&s, 21844u << 16), 30000);       /* the plateau */
    CHECK_EQ_I(jim_drum_env_level(&s, (43689u << 16) - 1u), 30000);
    CHECK_EQ_I(jim_drum_env_level(&s, 43689u << 16), 30000);       /* the fall starts at the middle level */
    CHECK_EQ_I(jim_drum_env_level(&s, 0xFFFFFFFFu), 5000);         /* the release level after the hit */
    CHECK(jim_drum_env_level(&s, 0xFFFF0000u) - 5000 < 10);        /* and almost there at its last step */
    int32_t last = 0; /* the rise climbs, faster first; the fall falls, faster first */
    for (uint32_t x = 0; x < 21844u; x++) {
        const int32_t l = jim_drum_env_level(&s, x << 16);
        CHECK(l >= last);
        last = l;
    }
    CHECK(jim_drum_env_level(&s, 5461u << 16) - 1000 > 29000 / 3); /* 1 - (3/4)^2 of the way at a quarter */
    last = 32767;
    for (uint32_t x = 43689u; x < 65536u; x++) {
        const int32_t l = jim_drum_env_level(&s, x << 16);
        CHECK(l <= last);
        last = l;
    }
    /* region at the ends: the plateau first (no rise: the attack isn't heard) or last (no fall) */
    const jim_drum_env_shape early = shape_of(0, 20000, 0, 0), late = shape_of(0, 20000, 0, Q15_MAX);
    CHECK_EQ_I(early.p0, 0);
    CHECK_EQ_I(jim_drum_env_level(&early, 0), 20000);
    CHECK_EQ_I(late.p0, 43689);
    CHECK_EQ_I(late.p1, 65534);
    CHECK_EQ_I(jim_drum_env_level(&late, 0xFFFDFFFFu), 20000);
    CHECK(jim_drum_env_level(&late, 0xFFFE0000u) <= 20000);
    /* flat only with all three levels full; the setting clamps, unknown settings are ignored */
    jim_drum_env_shape f;
    jim_drum_env_init(&f);
    CHECK(f.flat);
    CHECK_EQ_I(jim_drum_env_level(&f, 0x12345678u), Q15_MAX);
    jim_drum_env_set(&f, JIM_DRUM_ENV_REGION, 0);
    CHECK(f.flat);
    jim_drum_env_set(&f, JIM_DRUM_ENV_RELEASE, Q15_MAX - 1);
    CHECK(!f.flat);
    jim_drum_env_set(&f, JIM_DRUM_ENV_RELEASE, -5);
    CHECK_EQ_I(f.settings[JIM_DRUM_ENV_RELEASE], 0);
    jim_drum_env_set(&f, 4, 1);
    CHECK_EQ_I(f.settings[JIM_DRUM_ENV_RELEASE], 0);
}

static void test_step(void)
{
    jim_drum_env e;
    jim_drum_env_start(&e, 0, 16);
    CHECK_EQ_I(e.step, 0xFFFFFFFFu);
    jim_drum_env_start(&e, 1, 16);
    CHECK_EQ_I(e.step, 0xFFFFFFFFu);
    jim_drum_env_start(&e, 16, 16);
    CHECK_EQ_I(e.step, 0xFFFFFFFFu);
    for (unsigned i = 0; i < 2000u; i++) { /* the step against its 64-bit definition */
        const uint32_t length = i < 1000u ? 17u + i : 17u + (next() & 0x3FFFFFFu), tick = 1u + (next() & 31u);
        jim_drum_env_start(&e, length, tick);
        CHECK_EQ_I(e.step, length <= tick ? 0xFFFFFFFFu : (uint32_t)(0xFFFFFFFFull * tick / length));
    }
    /* the tick where the phase reaches the end: within a tick of length / tick, and the step's rounding (a share
     * 1 / step: 3e-5 for 48 s, the drum sampler's longest hit) */
    static const uint32_t lengths[] = { 17u, 100u, 441u, 1000u, 44100u, 88200u, 1058400u, 2116800u, 4000000u, 1u << 26 };
    const jim_drum_env_shape s = shape_of(0, 0, 12345, 0);
    for (unsigned i = 0; i < sizeof lengths / sizeof lengths[0]; i++) {
        jim_drum_env_start(&e, lengths[i], 16);
        const uint32_t slack = 1u + lengths[i] / 16u / e.step; /* the step's rounding: a share 1 / step */
        uint32_t ticks = 0;
        while (e.phase != 0xFFFFFFFFu && ticks < 5000000u) {
            (void)jim_drum_env_tick(&e, &s);
            ticks++;
        }
        const uint32_t expect = (lengths[i] + 15u) / 16u;
        CHECK(ticks + 1u >= expect && ticks <= expect + slack);
        CHECK_EQ_I(jim_drum_env_tick(&e, &s), 12345); /* and stays at the release level */
        CHECK_EQ_I(e.phase, 0xFFFFFFFFu);
    }
    /* a hit's length from a source at a speed */
    CHECK_EQ_I(jim_drum_env_length(1000, 65536), 1000);
    CHECK_EQ_I(jim_drum_env_length(1000, 32768), 2000);
    CHECK_EQ_I(jim_drum_env_length(1000, 131072), 500);
    CHECK_EQ_I(jim_drum_env_length(1058400, 32768), 2116800);
    CHECK_EQ_I(jim_drum_env_length(0xFFFFFFFFu, 65536), 0x3FFFFFu);
    CHECK_EQ_I(jim_drum_env_length(1000, 0), 1000u << 10);
}

/* ---- the engines ---- */

static uint64_t state[1024];
static uint64_t bulk[(JIM_DRUMSAMPLER_CAPACITY * 2u + 8192u) / 8u];
#define LONG 44100u
static q31 out_l[LONG], out_r[LONG];

static const jim_module *engine;

static jim_expression_host style; /* E283: the drum channel's expression, as the core keeps it */

static void fresh(const jim_module *m)
{
    jim_expression_host_init(&style, 1);
    engine = m;
    CHECK(m->state_size <= sizeof state);
    for (uint32_t i = 0; i < sizeof state / sizeof state[0]; i++) {
        state[i] = 0;
    }
    const uint32_t bulk_bytes = m->bulk_size <= sizeof bulk ? m->bulk_size : 0u;
    jim_module_config config = { .max_frames = 64, .bulk = bulk_bytes ? bulk : 0, .bulk_bytes = bulk_bytes,
                                 .expression = &style.service };
    m->init(state, &config);
    if (m == &jim_engine_drumsampler) { /* a sample: 24 parts of 1000 frames, a steady level with a little ripple */
        int16_t *data = (int16_t *)(void *)bulk;
        for (uint32_t n = 0; n < 24000u; n++) {
            data[n] = (int16_t)(12000 + (int32_t)(n % 7u) * 100);
        }
        CHECK_EQ_I(m->load(state, 0, 24000u * 2u, 0), 0);
    }
}

static void send(uint8_t type, uint8_t note, uint8_t param, q15 value)
{
    jim_event e = { .type = type, .note = note, .velocity = 127, .param = param, .value = value };
    engine->handle_event(state, &e);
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
    const uint8_t base = engine == &jim_engine_drumsynth ? JIM_DRUMSYNTH_NOTE_BASE : JIM_DRUMSAMPLER_NOTE_BASE;
    uint32_t hash = TEST_HASH_START, done = 0;
    for (unsigned k = 0; k < sizeof keys / sizeof keys[0]; k++) {
        send(JIM_EVENT_NOTE_ON, (uint8_t)(base + keys[k]), 0, 0);
        const uint32_t end = done + frames;
        while (done < end) {
            const uint32_t n = end - done < block ? end - done : block;
            engine->process(state, 0, 0, out_l + done % LONG, out_r + done % LONG, n);
            hash = test_hash_stereo(hash, out_l + done % LONG, out_r + done % LONG, n);
            done += n;
        }
    }
    return hash;
}

static void test_initial_settings_change_nothing(void)
{
    const jim_module *engines[] = { &jim_engine_drumsynth, &jim_engine_drumsampler };
    for (unsigned i = 0; i < 2; i++) {
        CHECK_EQ_I(engines[i]->kind, JIM_MODULE_DRUM);
        fresh(engines[i]);
        const uint32_t without = play(64, 4410);
        fresh(engines[i]);
        set_shape(Q15_MAX, Q15_MAX, Q15_MAX, JIM_DRUM_ENV_INITIAL_REGION); /* what the host sends first */
        CHECK_EQ_I(play(64, 4410), without);
        fresh(engines[i]);
        set_shape(Q15_MAX, Q15_MAX, Q15_MAX, 0); /* full levels: region alone changes nothing */
        CHECK_EQ_I(play(64, 4410), without);
        fresh(engines[i]);
        set_shape(Q15_MAX, Q15_MAX / 2, Q15_MAX, JIM_DRUM_ENV_INITIAL_REGION);
        CHECK(play(64, 4410) != without);
    }
}

static void test_block_size_invariance(void)
{
    const jim_module *engines[] = { &jim_engine_drumsynth, &jim_engine_drumsampler };
    for (unsigned i = 0; i < 2; i++) {
        uint32_t hashes[4];
        static const uint32_t blocks[] = { 64, 1, 7, 32 };
        for (unsigned b = 0; b < 4; b++) {
            fresh(engines[i]);
            set_shape(0, Q15_MAX, 3000, 9000);
            hashes[b] = play(blocks[b], 3000);
        }
        CHECK_EQ_I(hashes[1], hashes[0]);
        CHECK_EQ_I(hashes[2], hashes[0]);
        CHECK_EQ_I(hashes[3], hashes[0]);
    }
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
static void hit(const jim_module *m, uint8_t key, int32_t attack, q15 middle, q15 release, q15 region, uint32_t frames)
{
    fresh(m);
    if (attack >= 0) {
        set_shape((q15)attack, middle, release, region);
    }
    send(JIM_EVENT_NOTE_ON, (uint8_t)((m == &jim_engine_drumsynth ? JIM_DRUMSYNTH_NOTE_BASE : JIM_DRUMSAMPLER_NOTE_BASE) + key), 0, 0);
    for (uint32_t done = 0; done < frames; done += 64u) {
        const uint32_t n = frames - done < 64u ? frames - done : 64u;
        m->process(state, 0, 0, out_l + done, out_r + done, n);
    }
}

static void test_drum_sampler_shapes(void)
{
    /* a part of 1000 frames at its own pitch: the hit is 1000 frames, the plateau from 333 to 667 */
    const jim_module *m = &jim_engine_drumsampler;
    hit(m, 0, -1, 0, 0, 0, 1000);
    const int32_t flat_start = peak(16, 48), flat_middle = peak(400, 600);
    CHECK(flat_start > 0);
    hit(m, 0, 0, Q15_MAX, Q15_MAX, JIM_DRUM_ENV_INITIAL_REGION, 1000); /* fade in over the first third */
    CHECK(peak(0, 16) < flat_start / 16);
    CHECK(peak(16, 48) < flat_start / 2);
    CHECK(peak(150, 200) > peak(16, 48));
    CHECK(peak(400, 600) >= flat_middle - flat_middle / 1000);
    hit(m, 0, Q15_MAX, Q15_MAX, 0, JIM_DRUM_ENV_INITIAL_REGION, 1000); /* fade out over the last third */
    CHECK(peak(400, 600) >= flat_middle - flat_middle / 1000);
    CHECK(peak(900, 930) < flat_middle / 8);
    hit(m, 0, Q15_MAX, Q15_MAX / 4, Q15_MAX, JIM_DRUM_ENV_INITIAL_REGION, 1000); /* a dip in the middle */
    const int32_t dip = peak(400, 600);
    CHECK(dip < flat_middle / 2 && dip > flat_middle / 8);
    CHECK(peak(16, 32) > dip);
    /* an octave down, the hit is twice as long: the plateau from 667 to 1333 */
    fresh(m);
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

static void test_drumsynth_shapes(void)
{
    /* the kick (key 0): a 450 ms decay, so the hit is 19845 frames and the plateau from 6615 to 13230 */
    const jim_module *m = &jim_engine_drumsynth;
    hit(m, 0, -1, 0, 0, 0, 22050);
    const int32_t start = peak(0, 441), tail = peak(18000, 19800);
    CHECK(tail > 0);
    hit(m, 0, 0, Q15_MAX, Q15_MAX, JIM_DRUM_ENV_INITIAL_REGION, 22050);
    CHECK(peak(0, 64) < start / 8); /* 2 % of the level by then, the kick's drive lifting it */
    CHECK(peak(0, 441) < start / 2);
    hit(m, 0, Q15_MAX, Q15_MAX, 0, JIM_DRUM_ENV_INITIAL_REGION, 22050);
    CHECK(peak(0, 441) >= start - start / 1000);
    CHECK(peak(18000, 19800) < tail / 8);
    CHECK(peak(19900, 22050) < 64); /* past the hit: the release level, 0 (a few LSB left by the ramp's rounding) */
    hit(m, 0, Q15_MAX, 0, Q15_MAX, Q15_MAX, 22050); /* the plateau at the end, silent: a gap from 2/3 on */
    CHECK(peak(14000, 19800) < 64);
}

int main(void)
{
    RUN(test_against_reference);
    RUN(test_ends_and_shape);
    RUN(test_step);
    RUN(test_initial_settings_change_nothing);
    RUN(test_block_size_invariance);
    RUN(test_drum_sampler_shapes);
    RUN(test_drumsynth_shapes);
    return test_summary();
}
