/*
 * The drive effect (M4.3): golden output, block-size invariance and what each control does.
 *
 * Its input is the sub engine playing the chords scenario, so the golden hash is a synth through its effect slot.
 * Nothing in the effect knows which slot it is in, so the same render stands for the master rack. The golden hash
 * is the same on the Mac and in the Blackfin simulator. If you change the sound on purpose, render it and listen
 * first, then update GOLDEN_SUB_CHORDS and say why in the commit message.
 */
#include "jim/engines/drive.h"
#include "jim/engines/sub.h"
#include "jim/dsp/osc_sine.h"
#include "jim/runtime/runner.h"
#include "jim/scenarios.h"
#include "support/test.h"

#define GOLDEN_SUB_CHORDS 0x181090f2u

#define MAX_BLOCK 64u
#define STATE_WORDS 2048u

static uint64_t synth_memory[STATE_WORDS];
static uint64_t drive_memory[64];

/* The drive's own timeline over the chords: each control moved at least once, at frames no block size aligns to. */
static const jim_event drive_events[] = {
    { .frame = 20000, .type = JIM_EVENT_PARAM, .param = JIM_DRIVE_PARAM_DRIVE, .value = 30000 },
    { .frame = 45001, .type = JIM_EVENT_PARAM, .param = JIM_DRIVE_PARAM_TONE, .value = 2000 },
    { .frame = 70003, .type = JIM_EVENT_PARAM, .param = JIM_DRIVE_PARAM_MIX, .value = 12000 },
    { .frame = 90007, .type = JIM_EVENT_PARAM, .param = JIM_DRIVE_PARAM_DRIVE, .value = 0 },
    { .frame = 90007, .type = JIM_EVENT_PARAM, .param = JIM_DRIVE_PARAM_LEVEL, .value = Q15_MAX },
};
#define DRIVE_EVENTS (sizeof drive_events / sizeof drive_events[0])

/* FNV-1a over every output sample, little-endian, left then right. */
static uint32_t hash_block(uint32_t hash, const q31 *left, const q31 *right, uint32_t frames)
{
    for (uint32_t n = 0; n < frames; n++) {
        uint32_t samples[2] = { (uint32_t)left[n], (uint32_t)right[n] };
        for (int c = 0; c < 2; c++) {
            for (int byte = 0; byte < 4; byte++) {
                hash ^= (samples[c] >> (8 * byte)) & 0xFFu;
                hash *= 16777619u;
            }
        }
    }
    return hash;
}

static void drive_init(void)
{
    for (uint32_t i = 0; i < sizeof drive_memory / sizeof drive_memory[0]; i++) {
        drive_memory[i] = 0;
    }
    jim_module_config config = { .max_frames = MAX_BLOCK };
    jim_engine_drive.init(drive_memory, &config);
}

static void drive_param(uint8_t param, q15 value)
{
    jim_event e = { .type = JIM_EVENT_PARAM, .param = param, .value = value };
    jim_engine_drive.handle_event(drive_memory, &e);
}

/*
 * The sub engine's chords through the drive, in place (the synth's buffers are the effect's input and output), in
 * host blocks of `block` frames. The drive's events land on their exact frames: a block is split at each, as the
 * runner does for a synth.
 */
static uint32_t render_hash(uint32_t block)
{
    const jim_scenario *scenario = &jim_scenario_chords;
    jim_runner runner;
    CHECK_EQ_I(jim_runner_init(&runner, &jim_engine_sub, synth_memory, sizeof synth_memory, block,
                               scenario->events, scenario->event_count),
               JIM_RUNNER_OK);
    drive_init();
    q31 left[MAX_BLOCK], right[MAX_BLOCK];
    uint32_t hash = 2166136261u;
    uint32_t next = 0;
    for (uint32_t done = 0; done < scenario->frames;) {
        uint32_t frames = scenario->frames - done < block ? scenario->frames - done : block;
        jim_runner_render(&runner, left, right, frames);
        for (uint32_t at = 0; at < frames;) {
            while (next < DRIVE_EVENTS && drive_events[next].frame <= done + at) {
                jim_engine_drive.handle_event(drive_memory, &drive_events[next++]);
            }
            uint32_t run = frames - at;
            if (next < DRIVE_EVENTS && drive_events[next].frame < done + frames) {
                run = drive_events[next].frame - (done + at);
            }
            jim_engine_drive.process(drive_memory, left + at, right + at, left + at, right + at, run);
            at += run;
        }
        hash = hash_block(hash, left, right, frames);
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

/* Settle a fresh drive at the given controls, then process the input in blocks of 64 frames. */
static void run_drive(q15 drive, q15 tone, q15 mix, q15 level)
{
    drive_init();
    drive_param(JIM_DRIVE_PARAM_DRIVE, drive);
    drive_param(JIM_DRIVE_PARAM_TONE, tone);
    drive_param(JIM_DRIVE_PARAM_MIX, mix);
    drive_param(JIM_DRIVE_PARAM_LEVEL, level);
    q31 scratch_l[MAX_BLOCK], scratch_r[MAX_BLOCK];
    for (int i = 0; i < 64; i++) { /* 4096 frames of silence: the glides settle (time constant 128) */
        jim_engine_drive.process(drive_memory, 0, 0, scratch_l, scratch_r, MAX_BLOCK);
    }
    for (uint32_t done = 0; done < LONG; done += MAX_BLOCK) {
        jim_engine_drive.process(drive_memory, in_l + done, in_r + done, out_l + done, out_r + done, MAX_BLOCK);
    }
}

/* Sum of |x| over the settled frames, in units of 2^-16 so it can't overflow. */
static uint32_t magnitude(const q31 *x)
{
    uint32_t sum = 0;
    for (uint32_t n = SETTLED; n < LONG; n++) {
        sum += (uint32_t)((x[n] < 0 ? -(x[n] >> 1) : x[n] >> 1) >> 15);
    }
    return sum;
}

/* The largest |x[n] - x[n-1]| (half scale): how fast the edges are. A lowpass slows a clipped wave's edges (it
 * doesn't shrink their total swing, so a sum of differences wouldn't show it). */
static int32_t slew(const q31 *x)
{
    int32_t most = 0;
    for (uint32_t n = SETTLED; n < LONG; n++) {
        q31 d = (x[n] >> 1) - (x[n - 1] >> 1);
        d = d < 0 ? -d : d;
        most = d > most ? d : most;
    }
    return most;
}

static int32_t absolute(q31 x)
{
    return x < 0 ? (x == Q31_MIN ? Q31_MAX : -x) : x;
}

static void test_descriptor(void)
{
    const jim_module *m = &jim_engine_drive;
    CHECK_EQ_I(m->abi_version, JIM_MODULE_ABI_VERSION);
    CHECK_EQ_I(m->kind, JIM_MODULE_EFFECT);
    CHECK(m->state_size <= sizeof drive_memory);
    for (uint32_t i = 0; i < JIM_ENCODERS; i++) {
        CHECK(m->params[i].name != 0);
        uint32_t length = 0;
        while (m->params[i].name[length]) {
            length++;
        }
        CHECK(length <= JIM_NAME_MAX); /* help lines are notes only now: the host shows the controls (ui-kit.md) */
    }
}

static void test_golden_and_block_size_invariance(void)
{
    uint32_t reference = render_hash(32);
    if (reference != GOLDEN_SUB_CHORDS) {
        test_print("     sub chords through the drive: hash ");
        test_print_hex(reference);
        test_print("\n");
    }
    CHECK(reference == GOLDEN_SUB_CHORDS);
    CHECK(render_hash(7) == reference);
#ifdef JIM_TEST_HOST
    CHECK(render_hash(64) == reference);
    CHECK(render_hash(1) == reference);
#endif
}

/* No input (the slot has none) is silence in: silence out, exactly. */
static void test_no_input_is_silence(void)
{
    drive_init();
    drive_param(JIM_DRIVE_PARAM_DRIVE, Q15_MAX);
    drive_param(JIM_DRIVE_PARAM_LEVEL, Q15_MAX);
    for (uint32_t n = 0; n < MAX_BLOCK; n++) {
        out_l[n] = out_r[n] = 12345; /* process overwrites its outputs */
    }
    jim_engine_drive.process(drive_memory, 0, 0, out_l, out_r, MAX_BLOCK);
    for (uint32_t n = 0; n < MAX_BLOCK; n++) {
        CHECK_EQ_I(out_l[n], 0);
        CHECK_EQ_I(out_r[n], 0);
    }
}

/* In place (input and output the same buffers) gives the same bits as separate buffers. */
static void test_in_place(void)
{
    sine(in_l, in_r, LONG, 57, 20000);
    for (uint32_t n = 0; n < LONG; n++) {
        in_r[n] = -in_r[n] >> 1; /* the channels differ */
    }
    run_drive(20000, 10000, 25000, 30000);
    for (uint32_t n = 0; n < LONG; n++) {
        q31 l = out_l[n], r = out_r[n];
        out_l[n] = in_l[n];
        out_r[n] = in_r[n];
        in_l[n] = l;
        in_r[n] = r;
    }
    /* out_* now hold the input, in_* the expected output. */
    drive_init();
    drive_param(JIM_DRIVE_PARAM_DRIVE, 20000);
    drive_param(JIM_DRIVE_PARAM_TONE, 10000);
    drive_param(JIM_DRIVE_PARAM_MIX, 25000);
    drive_param(JIM_DRIVE_PARAM_LEVEL, 30000);
    q31 scratch_l[MAX_BLOCK], scratch_r[MAX_BLOCK];
    for (int i = 0; i < 64; i++) {
        jim_engine_drive.process(drive_memory, 0, 0, scratch_l, scratch_r, MAX_BLOCK);
    }
    for (uint32_t done = 0; done < LONG; done += MAX_BLOCK) {
        jim_engine_drive.process(drive_memory, out_l + done, out_r + done, out_l + done, out_r + done, MAX_BLOCK);
    }
    for (uint32_t n = 0; n < LONG; n++) {
        CHECK_EQ_I(out_l[n], in_l[n]);
        CHECK_EQ_I(out_r[n], in_r[n]);
    }
}

/* Never louder than the level, however hard it is driven: a full-scale input at 64x. */
static void test_bounded_by_level(void)
{
    sine(in_l, in_r, LONG, 45, Q15_MAX);
    const q15 level = 16000;
    run_drive(Q15_MAX, Q15_MAX, Q15_MAX, level);
    int32_t peak = 0;
    for (uint32_t n = 0; n < LONG; n++) {
        int32_t a = absolute(out_l[n]);
        peak = a > peak ? a : peak;
    }
    CHECK(peak <= q15_to_q31(level) + 2);
    CHECK(peak > q15_to_q31(level) - q15_to_q31(level) / 50); /* and it does reach it (within 2%) */
}

/* More drive, louder, on a quiet input (level fixed); and it squashes: 64x the gain is far less than 64x louder. */
static void test_drive_adds_gain(void)
{
    sine(in_l, in_r, LONG, 57, 1000); /* about -30 dBFS */
    run_drive(0, Q15_MAX, Q15_MAX, Q15_MAX);
    uint32_t clean = magnitude(out_l);
    run_drive(16384, Q15_MAX, Q15_MAX, Q15_MAX);
    uint32_t half = magnitude(out_l);
    run_drive(Q15_MAX, Q15_MAX, Q15_MAX, Q15_MAX);
    uint32_t full = magnitude(out_l);
    CHECK(half > clean * 3);  /* drive 0.5: about 8x */
    CHECK(full > half * 3);
    CHECK(full < clean * 48); /* the clipper flattens the top */
}

/* At drive 0, a quiet input passes nearly unchanged: the clipper is linear near zero. The DC blocker shifts 220 Hz
 * by atan(6.9 / 220) = 1.8 degrees, a difference of 3.1% of the peak: within 4%, once settled. */
static void test_clean_at_zero_drive(void)
{
    sine(in_l, in_r, LONG, 57, 1000);
    run_drive(0, Q15_MAX, Q15_MAX, Q15_MAX);
    int32_t worst = 0;
    for (uint32_t n = SETTLED; n < LONG; n++) {
        int32_t error = absolute(out_l[n] - in_l[n]);
        worst = error > worst ? error : worst;
    }
    CHECK(worst < q15_to_q31(1000) / 25);
}

/* Mix at 0 is the dry signal (times the level), whatever the drive. */
static void test_mix_dry(void)
{
    sine(in_l, in_r, LONG, 57, 20000);
    run_drive(Q15_MAX, 0, 0, Q15_MAX);
    for (uint32_t n = SETTLED; n < LONG; n++) {
        CHECK(absolute(out_l[n] - in_l[n]) < (1 << 17)); /* within 2^-14: the glide's last few LSBs and rounding */
    }
}

/* A darker tone has slower edges: at a = 0.13, under a quarter of the open tone's. */
static void test_tone_darkens(void)
{
    sine(in_l, in_r, LONG, 57, 20000);
    run_drive(Q15_MAX, Q15_MAX, Q15_MAX, Q15_MAX);
    int32_t open = slew(out_l);
    run_drive(Q15_MAX, 0, Q15_MAX, Q15_MAX);
    int32_t dark = slew(out_l);
    CHECK(dark < open / 4); /* measured: 4.9x slower */
}

/* Odd symmetry: no DC from a symmetric input. */
static void test_no_dc(void)
{
    sine(in_l, in_r, LONG, 69, 30000); /* 440 Hz: about 100 samples a cycle */
    run_drive(Q15_MAX, 16000, Q15_MAX, Q15_MAX);
    int32_t sum = 0;
    for (uint32_t n = SETTLED; n < SETTLED + 2005u; n++) { /* 20.00 cycles */
        sum += out_l[n] >> 16;
    }
    int32_t mean = sum / 2005;
    CHECK(mean < 33 && mean > -33); /* under 0.1% of full scale */
}

int main(void)
{
    test_print("test_drive\n");
    RUN(test_descriptor);
    RUN(test_no_input_is_silence);
    RUN(test_in_place);
    RUN(test_bounded_by_level);
    RUN(test_drive_adds_gain);
    RUN(test_clean_at_zero_drive);
    RUN(test_mix_dry);
    RUN(test_tone_darkens);
    RUN(test_no_dc);
    RUN(test_golden_and_block_size_invariance);
    return test_summary();
}
