/*
 * The test signal (tests/support/signal.h), the effects' input: its own golden hash, so a change to it is seen as
 * that and not as ten effects changing at once; any block size and any starting place giving the same bits; and what
 * the effects' tests lean on: each section's level, nothing clipped, no DC, the two sides different, silence after.
 *
 * The hash is the same on the Mac and in the Blackfin simulator. Changing it changes every effect's golden: render
 * each one again and listen before any constant is accepted.
 */
#include "support/signal.h"
#include "support/test.h"

#define GOLDEN 0x614a2fe0u

#define BLOCK_MAX 512u
#define TAIL 4410u /* a tenth of a second past the end: silence */

static q31 left[BLOCK_MAX], right[BLOCK_MAX];

/* The whole signal and a little after it, in blocks of `block` frames. */
static uint32_t signal_hash(uint32_t block)
{
    uint32_t hash = TEST_HASH_START;
    const uint32_t total = JIM_TEST_SIGNAL_FRAMES + TAIL;
    for (uint32_t done = 0; done < total;) {
        uint32_t frames = total - done < block ? total - done : block;
        jim_test_signal(done, left, right, frames);
        hash = test_hash_stereo(hash, left, right, frames);
        done += frames;
    }
    return hash;
}

static void test_golden(void)
{
    uint32_t hash = signal_hash(32);
    if (hash != GOLDEN) {
        test_print("     the test signal: hash ");
        test_print_hex(hash);
        test_print("\n");
    }
    CHECK(hash == GOLDEN);
}

/* A frame is a function of its index: any block size gives the golden's bits. */
static void test_block_size_invariance(void)
{
    CHECK(signal_hash(7) == GOLDEN);
    if (TEST_ON_HOST) {
        CHECK(signal_hash(1) == GOLDEN);
        CHECK(signal_hash(BLOCK_MAX) == GOLDEN);
    }
}

static int32_t absolute(q31 x)
{
    return x < 0 ? (x == Q31_MIN ? Q31_MAX : -x) : x;
}

/* One section measured: the largest sample of either side (Q31), each side's mean (Q15 units) and how many frames have
 * the two sides equal. */
typedef struct {
    int32_t peak;
    int32_t mean_l, mean_r;
    uint32_t same;
} measure;

static measure measured(uint32_t start)
{
    measure m = { 0, 0, 0, 0 };
    int32_t sum_l = 0, sum_r = 0;
    for (uint32_t n = 0; n < JIM_TEST_SIGNAL_SECTION; n++) {
        q31 l, r;
        jim_test_signal_frame(start + n, &l, &r);
        m.peak = absolute(l) > m.peak ? absolute(l) : m.peak;
        m.peak = absolute(r) > m.peak ? absolute(r) : m.peak;
        sum_l += l >> 16; /* 22050 frames of at most 2^15: no overflow */
        sum_r += r >> 16;
        m.same += l == r;
    }
    m.mean_l = sum_l / (int32_t)JIM_TEST_SIGNAL_SECTION;
    m.mean_r = sum_r / (int32_t)JIM_TEST_SIGNAL_SECTION;
    return m;
}

/* `peak` between two levels given in thousandths of full scale. */
static void check_peak(int32_t peak, int32_t least, int32_t most)
{
    const int32_t thousandth = Q31_MAX / 1000;
    if (peak < least * thousandth || peak > most * thousandth) {
        test_print("     peak, thousandths of full scale: ");
        test_print_int(peak / thousandth);
        test_print("\n");
    }
    CHECK(peak >= least * thousandth && peak <= most * thousandth);
}

/* Each section as loud as signal.h's table says (the effects' timelines count on it), under full scale, with next to
 * no DC (a section's mean under half a percent of full scale: the most is the bursts', 0.43%, from the lowest one's
 * cycle and a half), and stereo: the sides differ on nearly every frame (the bursts: one side at a time, or both the
 * same, with silence between, so they are not asked). */
static void test_sections(void)
{
    static const struct {
        uint32_t start;
        int32_t least, most; /* the peak, thousandths of full scale */
        int sides_differ;
    } sections[] = {
        { JIM_TEST_SIGNAL_CHORD, 300, 380, 1 },      /* -9.7 and -9.2 dBFS */
        { JIM_TEST_SIGNAL_BURSTS, 470, 501, 0 },     /* -6 dBFS */
        { JIM_TEST_SIGNAL_QUIET, 6, 8, 1 },          /* -43 dBFS */
        { JIM_TEST_SIGNAL_LOUD, 900, 970, 1 },       /* -0.6 dBFS: loud, and never clipped */
        { JIM_TEST_SIGNAL_SWEEP, 290, 301, 1 },      /* -10.5 dBFS */
        { JIM_TEST_SIGNAL_NOISE, 320, 337, 1 },      /* -9.5 dBFS */
        { JIM_TEST_SIGNAL_CHORD_HIGH, 300, 380, 1 },
    };
    for (uint32_t i = 0; i < sizeof sections / sizeof sections[0]; i++) {
        measure m = measured(sections[i].start);
        check_peak(m.peak, sections[i].least, sections[i].most);
        CHECK(m.mean_l > -164 && m.mean_l < 164);
        CHECK(m.mean_r > -164 && m.mean_r < 164);
        CHECK(!sections[i].sides_differ || m.same < JIM_TEST_SIGNAL_SECTION / 100u);
    }
}

/* The last section is silence, and so is every frame after the signal, however far. */
static void test_silence_after(void)
{
    static const uint32_t places[] = { JIM_TEST_SIGNAL_SILENCE, JIM_TEST_SIGNAL_FRAMES - 1u, JIM_TEST_SIGNAL_FRAMES,
                                       JIM_TEST_SIGNAL_FRAMES + 44100u, 0x7FFFFFFFu, 0xFFFFFFFFu };
    for (uint32_t i = 0; i < sizeof places / sizeof places[0]; i++) {
        q31 l = 1, r = 1;
        jim_test_signal_frame(places[i], &l, &r);
        CHECK_EQ_I(l, 0);
        CHECK_EQ_I(r, 0);
    }
    measure m = measured(JIM_TEST_SIGNAL_SILENCE);
    CHECK_EQ_I(m.peak, 0);
}

/* Sustained sections start and end at nothing (no click of the signal's own at a section's edge), and the bursts
 * leave silence between them for an echo or a tail to show in. */
static void test_edges_and_gaps(void)
{
    static const uint32_t sustained[] = { JIM_TEST_SIGNAL_CHORD, JIM_TEST_SIGNAL_QUIET, JIM_TEST_SIGNAL_LOUD,
                                          JIM_TEST_SIGNAL_SWEEP, JIM_TEST_SIGNAL_NOISE, JIM_TEST_SIGNAL_CHORD_HIGH };
    for (uint32_t i = 0; i < sizeof sustained / sizeof sustained[0]; i++) {
        q31 l, r;
        jim_test_signal_frame(sustained[i], &l, &r);
        CHECK_EQ_I(l, 0);
        CHECK_EQ_I(r, 0);
        jim_test_signal_frame(sustained[i] + JIM_TEST_SIGNAL_SECTION - 1u, &l, &r);
        CHECK(absolute(l) < Q31_MAX / 1000 && absolute(r) < Q31_MAX / 1000);
    }
    for (uint32_t burst = 0; burst < JIM_TEST_SIGNAL_BURST_COUNT; burst++) {
        uint32_t start = JIM_TEST_SIGNAL_BURSTS + burst * JIM_TEST_SIGNAL_BURST_SPACING;
        int32_t loudest = 0;
        for (uint32_t n = 0; n < JIM_TEST_SIGNAL_BURST_SPACING; n++) {
            q31 l, r;
            jim_test_signal_frame(start + n, &l, &r);
            int32_t a = absolute(l) > absolute(r) ? absolute(l) : absolute(r);
            if (n < JIM_TEST_SIGNAL_BURST_FRAMES) {
                loudest = a > loudest ? a : loudest;
            } else {
                CHECK_EQ_I(a, 0);
            }
        }
        CHECK(loudest > Q31_MAX / 8); /* every burst is heard: the lowest note's is the quietest, about a quarter */
    }
}

int main(void)
{
    test_print("test_test_signal\n");
    RUN_HOST(test_sections);
    RUN_HOST(test_silence_after);
    RUN_HOST(test_edges_and_gaps);
    RUN(test_golden);
    RUN(test_block_size_invariance);
    return test_summary();
}
