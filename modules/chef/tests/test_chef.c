/*
 * Chef, the four-band saturator: golden output, block-size invariance, and what its controls do (clean when every
 * band is off, the level matched when driven, lopsided with warmth, no DC, the mix, silence).
 *
 * The golden's input is the gears engine playing the chords scenario. The hash is the same on the Mac and in the
 * Blackfin simulator. If you change the sound on purpose, render it and listen first, then update GOLDEN_GEARS_CHORDS
 * and say why in the commit message.
 */
#include "jim/engines/chef.h"
#include "jim/engines/gears.h"
#include "jim/dsp/osc_sine.h"
#include "jim/runtime/runner.h"
#include "jim/scenarios.h"
#include "support/test.h"

#define GOLDEN_GEARS_CHORDS 0xa1ceae79u

#define MAX_BLOCK 64u

static uint64_t synth_memory[2048];
static uint64_t chef_memory[128];

/* Its own timeline over the chords: each control moved at least once, at frames no block size aligns to. */
static const jim_event chef_events[] = {
    { .frame = 15001, .type = JIM_EVENT_PARAM, .param = JIM_CHEF_PARAM_LOW, .value = 30000 },
    { .frame = 30011, .type = JIM_EVENT_PARAM, .param = JIM_CHEF_PARAM_MID, .value = 26000 },
    { .frame = 45001, .type = JIM_EVENT_PARAM, .param = JIM_CHEF_PARAM_HI_MID, .value = Q15_MAX },
    { .frame = 52003, .type = JIM_EVENT_PARAM, .param = JIM_CHEF_PARAM_HIGH, .value = 0 },
    { .frame = 60013, .type = JIM_EVENT_PARAM, .param = JIM_CHEF_PARAM_WARMTH, .value = Q15_MAX },
    { .frame = 70003, .type = JIM_EVENT_PARAM, .param = JIM_CHEF_PARAM_TONE, .value = 8000 },
    { .frame = 80009, .type = JIM_EVENT_PARAM, .param = JIM_CHEF_PARAM_MIX, .value = 20000 },
    { .frame = 90007, .type = JIM_EVENT_PARAM, .param = JIM_CHEF_PARAM_LOW, .value = 0 },
    { .frame = 90007, .type = JIM_EVENT_PARAM, .param = JIM_CHEF_PARAM_LEVEL, .value = 24000 },
    { .frame = 100019, .type = JIM_EVENT_PARAM, .param = JIM_CHEF_PARAM_HIGH, .value = 31000 },
};
#define CHEF_EVENTS (sizeof chef_events / sizeof chef_events[0])

static void chef_init(void)
{
    for (uint32_t i = 0; i < sizeof chef_memory / sizeof chef_memory[0]; i++) {
        chef_memory[i] = 0;
    }
    jim_module_config config = { .max_frames = MAX_BLOCK };
    jim_engine_chef.init(chef_memory, &config);
}

static void chef_param(uint8_t param, q15 value)
{
    jim_event e = { .type = JIM_EVENT_PARAM, .param = param, .value = value };
    jim_engine_chef.handle_event(chef_memory, &e);
}

/* Gears' chords through Chef, in place, in host blocks of `block` frames, its events on their exact frames. */
static uint32_t render_hash(uint32_t block)
{
    const jim_scenario *scenario = &jim_scenario_chords;
    jim_runner runner;
    CHECK_EQ_I(jim_runner_init(&runner, &jim_engine_gears, synth_memory, sizeof synth_memory, block,
                               scenario->events, scenario->event_count),
               JIM_RUNNER_OK);
    chef_init();
    q31 left[MAX_BLOCK], right[MAX_BLOCK];
    uint32_t hash = TEST_HASH_START;
    uint32_t next = 0;
    for (uint32_t done = 0; done < scenario->frames;) {
        uint32_t frames = scenario->frames - done < block ? scenario->frames - done : block;
        jim_runner_render(&runner, left, right, frames);
        for (uint32_t at = 0; at < frames;) {
            while (next < CHEF_EVENTS && chef_events[next].frame <= done + at) {
                jim_engine_chef.handle_event(chef_memory, &chef_events[next++]);
            }
            uint32_t run = frames - at;
            if (next < CHEF_EVENTS && chef_events[next].frame < done + frames) {
                run = chef_events[next].frame - (done + at);
            }
            jim_engine_chef.process(chef_memory, left + at, right + at, left + at, right + at, run);
            at += run;
        }
        hash = test_hash_stereo(hash, left, right, frames);
        done += frames;
    }
    return hash;
}

/* A sine at `note`, peak `amplitude`, the same on both channels. */
static void sine(q31 *left, q31 *right, uint32_t frames, uint8_t note, q15 amplitude)
{
    jim_phase phase = 0;
    uint32_t increment = jim_note_to_increment(note);
    for (uint32_t n = 0; n < frames; n++) {
        left[n] = right[n] = q15_mul_q31(jim_sine_q15_at(phase), amplitude);
        phase += increment;
    }
}

/* The DC blocker's time constant is 1024 frames: measurements start after six of them, on the last 2048 frames. */
#define LONG 8192u
#define SETTLED (LONG - 2048u)
static q31 in_l[LONG], in_r[LONG], out_l[LONG], out_r[LONG];

/* A fresh Chef at the given drives (the rest as given), settled on silence, then the input in blocks of 64. */
static void run_chef(q15 low, q15 mid, q15 hi_mid, q15 high, q15 warmth, q15 mix)
{
    chef_init();
    chef_param(JIM_CHEF_PARAM_LOW, low);
    chef_param(JIM_CHEF_PARAM_MID, mid);
    chef_param(JIM_CHEF_PARAM_HI_MID, hi_mid);
    chef_param(JIM_CHEF_PARAM_HIGH, high);
    chef_param(JIM_CHEF_PARAM_WARMTH, warmth);
    chef_param(JIM_CHEF_PARAM_MIX, mix);
    q31 scratch_l[MAX_BLOCK], scratch_r[MAX_BLOCK];
    for (int i = 0; i < 64; i++) { /* the glides settle */
        jim_engine_chef.process(chef_memory, 0, 0, scratch_l, scratch_r, MAX_BLOCK);
    }
    for (uint32_t done = 0; done < LONG; done += MAX_BLOCK) {
        jim_engine_chef.process(chef_memory, in_l + done, in_r + done, out_l + done, out_r + done, MAX_BLOCK);
    }
}

static int32_t absolute(q31 x)
{
    return x < 0 ? (x == Q31_MIN ? Q31_MAX : -x) : x;
}

/* Sum of |x| over the settled frames, in units of 2^-16. */
static uint32_t magnitude(const q31 *x)
{
    uint32_t sum = 0;
    for (uint32_t n = SETTLED; n < LONG; n++) {
        sum += (uint32_t)(absolute(x[n]) >> 16);
    }
    return sum;
}

static void test_descriptor(void)
{
    const jim_module *m = &jim_engine_chef;
    CHECK_EQ_I(m->abi_version, JIM_MODULE_ABI_VERSION);
    CHECK_EQ_I(m->kind, JIM_MODULE_EFFECT);
    CHECK(m->state_size <= sizeof chef_memory);
    for (uint32_t i = 0; i < JIM_PARAM_COUNT; i++) {
        CHECK(m->params[i].name != 0);
        for (const char *name = m->params[i].name; name && *name; name++) {
            CHECK(name - m->params[i].name < (long)JIM_NAME_MAX);
        }
    }
    CHECK(m->visual != 0 && m->show != 0);
}

static void test_golden(void)
{
    uint32_t reference = render_hash(32);
    if (reference != GOLDEN_GEARS_CHORDS) {
        test_print("     gears chords through chef: hash ");
        test_print_hex(reference);
        test_print("\n");
    }
    CHECK(reference == GOLDEN_GEARS_CHORDS);
}

/* Events and blocks: any block size gives the golden's bits (the control ticks are counted from the start). */
static void test_block_size_invariance(void)
{
    CHECK(render_hash(7) == GOLDEN_GEARS_CHORDS);
#ifdef JIM_TEST_HOST
    CHECK(render_hash(64) == GOLDEN_GEARS_CHORDS);
    CHECK(render_hash(1) == GOLDEN_GEARS_CHORDS);
    CHECK(render_hash(16) == GOLDEN_GEARS_CHORDS);
#endif
}

/* No input is silence in: silence out, exactly. */
static void test_no_input_is_silence(void)
{
    chef_init();
    for (unsigned b = 0; b < JIM_CHEF_BANDS; b++) {
        chef_param((uint8_t)b, Q15_MAX);
    }
    chef_param(JIM_CHEF_PARAM_WARMTH, 0); /* a bias would be DC: the blocker takes it out, but not at once */
    for (uint32_t n = 0; n < MAX_BLOCK; n++) {
        out_l[n] = out_r[n] = 12345; /* process overwrites its outputs */
    }
    jim_engine_chef.process(chef_memory, 0, 0, out_l, out_r, MAX_BLOCK);
    for (uint32_t n = 0; n < MAX_BLOCK; n++) {
        CHECK_EQ_I(out_l[n], 0);
        CHECK_EQ_I(out_r[n], 0);
    }
}

/* Every band off: the bands sum back to the input exactly, and only the DC blocker remains (at 440 Hz it shifts the
 * phase by atan(6.9 / 440) = 0.9 degrees: a difference of 1.6% of the peak; within 2.5%). */
static void test_clean_when_off(void)
{
    sine(in_l, in_r, LONG, 69, 20000);
    run_chef(0, 0, 0, 0, Q15_MAX, Q15_MAX);
    int32_t worst = 0;
    for (uint32_t n = SETTLED; n < LONG; n++) {
        int32_t error = absolute(out_l[n] - in_l[n]);
        worst = error > worst ? error : worst;
    }
    CHECK(worst < q15_to_q31(20000) / 40);
}

/* The level is matched at a playing level: every band at full drive (+30 dB of gain), a sine at -18 and at -12 dBFS
 * comes out within 6 dB of how it went in, and a sine at -12 dBFS no more than 12 dB quieter (louder, it is squashed more:
 * the clippers' ceiling). */
static void test_level_matched(void)
{
    static const uint8_t notes[] = { 40, 64, 88, 100 };
    for (unsigned k = 0; k < sizeof notes; k++) {
        for (int loud = 0; loud < 2; loud++) {
            const q15 amplitude = loud ? 8200 : 4100;
            sine(in_l, in_r, LONG, notes[k], amplitude);
            run_chef(Q15_MAX, Q15_MAX, Q15_MAX, Q15_MAX, 16384, Q15_MAX);
            uint32_t in = magnitude(in_l), out = magnitude(out_l);
            CHECK(out < in * 2u);
            CHECK(out > (loud ? in / 4u : in / 2u)); /* -12 dBFS: squashed, at most 12 dB */
        }
    }
}

/* Warmth makes the clipper lopsided: even harmonics, so a wave no longer mirrors itself half a period on (x(t) and
 * -x(t + T/2) differ); without it the clipper is odd and they match. A 172 Hz sine (256 frames a period), the low
 * band at +6 dB, clipping softly. */
static void test_warmth_is_lopsided(void)
{
    for (int warm = 0; warm < 2; warm++) {
        jim_phase phase = 0;
        for (uint32_t n = 0; n < LONG; n++) {
            in_l[n] = in_r[n] = q15_mul_q31(jim_sine_q15_at(phase), 16000);
            phase += 1u << 24;
        }
        run_chef(14000, 0, 0, 0, warm ? Q15_MAX : 0, Q15_MAX);
        uint32_t odd = 0, all = 0;
        for (uint32_t n = SETTLED; n < LONG - 128u; n++) {
            odd += (uint32_t)(absolute((out_l[n] >> 1) + (out_l[n + 128u] >> 1)) >> 15);
            all += (uint32_t)(absolute(out_l[n]) >> 16);
        }
        if (warm) {
            CHECK(odd > all / 8u);
        } else {
            CHECK(odd < all / 50u);
        }
    }
}

/* Lopsided, but no DC: the blocker takes out what the bias makes. */
static void test_no_dc(void)
{
    sine(in_l, in_r, LONG, 69, 24000); /* 440 Hz: about 100 samples a cycle */
    run_chef(Q15_MAX, Q15_MAX, Q15_MAX, Q15_MAX, Q15_MAX, Q15_MAX);
    int32_t sum = 0;
    for (uint32_t n = SETTLED; n < SETTLED + 2005u; n++) { /* 20.00 cycles */
        sum += out_l[n] >> 16;
    }
    int32_t mean = sum / 2005;
    CHECK(mean < 66 && mean > -66); /* under 0.2% of full scale */
}

/* Mix at 0 is the dry signal, whatever the drives (at the level's unity: x 1, within rounding). */
static void test_mix_dry(void)
{
    sine(in_l, in_r, LONG, 57, 20000);
    run_chef(Q15_MAX, Q15_MAX, Q15_MAX, Q15_MAX, Q15_MAX, 0);
    for (uint32_t n = SETTLED; n < LONG; n++) {
        CHECK(absolute(out_l[n] - in_l[n]) < (1 << 17));
    }
}

/* The picture: a band sizzles with drive and sound in it (its screen animates), and stops in silence. */
static void test_sizzles_with_sound(void)
{
    sine(in_l, in_r, LONG, 40, 20000); /* 82 Hz: the low band */
    run_chef(Q15_MAX, 0, 0, 0, 16384, Q15_MAX);
    CHECK(jim_engine_chef.animating(chef_memory) != 0);
    for (uint32_t n = 0; n < LONG; n++) {
        in_l[n] = in_r[n] = 0;
    }
    for (int i = 0; i < 16; i++) { /* three seconds of silence */
        for (uint32_t done = 0; done < LONG; done += MAX_BLOCK) {
            jim_engine_chef.process(chef_memory, in_l + done, in_r + done, out_l + done, out_r + done, MAX_BLOCK);
        }
    }
    CHECK(jim_engine_chef.animating(chef_memory) == 0);
}

int main(void)
{
    test_print("test_chef\n");
    RUN(test_descriptor);
    RUN(test_no_input_is_silence);
    RUN(test_clean_when_off);
    RUN(test_level_matched);
    RUN(test_warmth_is_lopsided);
    RUN(test_no_dc);
    RUN(test_mix_dry);
    RUN(test_sizzles_with_sound);
    RUN(test_golden);
    RUN(test_block_size_invariance);
    return test_summary();
}
