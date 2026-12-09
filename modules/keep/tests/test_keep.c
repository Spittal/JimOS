/*
 * keep's tests (docs/modules.md, "Testing"): its sound (golden, the same whatever the host's block size), and its
 * trim kept through the storage service (E270), with a storage in memory here that answers at once (as the core
 * answers a module with privileges) or after the callback (JIM_ASKED: as it answers one that runs isolated).
 */
#include "jim/engines/keep.h"
#include "jim/dsp/osc_sine.h"
#include "jim/gfx.h"
#include "support/test.h"

#define GOLDEN 0xfcae5cd5u /* a 1 kHz sine at -6 dBFS through level 0.75 and trim 60: 3136 frames */

static uint64_t memory[64];

/* ---- a storage: one file, answered at once or after the call ---- */

typedef struct {
    int later;         /* answer JIM_ASKED, and carry it out when the test says the callback returned */
    int ready;
    char data[16];
    int32_t bytes;     /* -1: no file */
    unsigned reads, writes;
    /* what was asked, to carry out later */
    int pending;       /* 1 read, 2 write */
    void *into;
    const void *from;
    uint32_t n;
} disk_t;
static disk_t disk;
static jim_storage_status status;

static int32_t carry(int what, void *into, const void *from, uint32_t n)
{
    if (!disk.ready) {
        return JIM_STORAGE_NOT_READY;
    }
    if (what == 1) {
        disk.reads++;
        if (disk.bytes < 0) {
            return JIM_STORAGE_NO_FILE;
        }
        const uint32_t got = n < (uint32_t)disk.bytes ? n : (uint32_t)disk.bytes;
        for (uint32_t i = 0; i < got; i++) {
            ((char *)into)[i] = disk.data[i];
        }
        return (int32_t)got;
    }
    disk.writes++;
    for (uint32_t i = 0; i < n && i < sizeof disk.data; i++) {
        disk.data[i] = ((const char *)from)[i];
    }
    disk.bytes = (int32_t)n;
    return 0;
}

static int32_t answer(int what, void *into, const void *from, uint32_t n)
{
    if (disk.later) {
        disk.pending = what;
        disk.into = into;
        disk.from = from;
        disk.n = n;
        return JIM_ASKED;
    }
    status.result = carry(what, into, from, n);
    status.done++;
    return status.result;
}

/* The callback that asked has returned: the core carries the request out. */
static void returned(void)
{
    if (disk.pending) {
        status.result = carry(disk.pending, disk.into, disk.from, disk.n);
        status.done++;
        disk.pending = 0;
    }
}

static int32_t disk_read(const jim_storage_service *s, const char *name, uint32_t offset, void *into, uint32_t max)
{
    (void)s;
    CHECK(jim_str_equal(name, "trim"));
    CHECK_EQ_I(offset, 0);
    return answer(1, into, 0, max);
}

static int32_t disk_write(const jim_storage_service *s, const char *name, const void *data, uint32_t bytes)
{
    (void)s;
    CHECK(jim_str_equal(name, "trim"));
    return answer(2, 0, data, bytes);
}

static const jim_storage_service files = { &status, 0, disk_read, disk_write, 0 };
static jim_time_status now;
static const jim_time_service clock_service = { &now };

static void *fresh(int with_storage)
{
    CHECK(jim_engine_keep.state_size <= sizeof memory);
    for (uint32_t i = 0; i < sizeof memory / sizeof memory[0]; i++) {
        memory[i] = 0;
    }
    const jim_module_config config = { .max_frames = 64u, .storage = with_storage ? &files : 0,
                                       .time = &clock_service };
    jim_engine_keep.init(memory, &config);
    return memory;
}

static void pass(void *s)
{
    jim_engine_keep.background(s);
    returned();
}

static int trim_shown(const void *s)
{
    char text[16] = "";
    const int gauge = jim_engine_keep.show(s, KEEP_PARAM_TRIM, text, sizeof text);
    int v = 0;
    for (const char *c = text; *c; c++) {
        v = v * 10 + (*c - '0');
    }
    CHECK_EQ_I(gauge, v * 10);
    return v;
}

static void turn(void *s, int detents)
{
    const jim_event e = { 0, JIM_EVENT_TURN, 0, 0, KEEP_PARAM_TRIM, (q15)detents };
    jim_engine_keep.handle_event(s, &e);
}

/* ---- the sound ---- */

static void sine(q31 *out, uint32_t at, uint32_t n)
{
    const uint32_t increment = 97391549u; /* 2^32 x 1000 / 44100 */
    for (uint32_t i = 0; i < n; i++) {
        out[i] = jim_sine_at((at + i) * increment) >> 1;
    }
}

static uint32_t render(uint32_t block)
{
    static q31 in[64], left[64], right[64];
    void *s = fresh(0);
    const jim_event level = { 0, JIM_EVENT_PARAM, 0, 0, KEEP_PARAM_LEVEL, 24576 };
    jim_engine_keep.handle_event(s, &level);
    turn(s, -40);
    uint32_t hash = TEST_HASH_START;
    for (uint32_t at = 0; at + block <= 64u * 49u; at += block) {
        sine(in, at, block);
        jim_engine_keep.process(s, in, in, left, right, block);
        hash = test_hash_stereo(hash, left, right, block);
    }
    return hash;
}

static void golden_and_block_size_invariance(void)
{
    CHECK_EQ_I(render(64), GOLDEN);
    CHECK_EQ_I(render(49), GOLDEN); /* 3136 frames either way */
}

static void passes_its_input_and_trims_it(void)
{
    static q31 in[64], left[64], right[64];
    void *s = fresh(0);
    sine(in, 0, 64);
    jim_engine_keep.process(s, in, in, left, right, 64);
    for (uint32_t i = 0; i < 64; i++) {
        CHECK_EQ_I(left[i], in[i]); /* level full, trim 100: as it came */
        CHECK_EQ_I(right[i], in[i]);
    }
    turn(s, -50);
    jim_engine_keep.process(s, in, 0, left, right, 64); /* no right input */
    for (uint32_t i = 0; i < 64; i++) {
        const q31 d = left[i] - in[i] / 2;
        CHECK((d < 0 ? -d : d) <= (1 << 16));
        CHECK_EQ_I(right[i], 0);
    }
    turn(s, -500); /* kept within 0-100 */
    CHECK_EQ_I(trim_shown(s), 0);
    turn(s, 700);
    CHECK_EQ_I(trim_shown(s), 100);
}

/* ---- the trim, kept ---- */

static void kept(int later)
{
    disk = (disk_t){ .later = later, .ready = 1, .bytes = -1 };
    status = (jim_storage_status){ 0 };
    now.uptime_s = 10;
    void *s = fresh(1);
    CHECK_EQ_I(trim_shown(s), 100);
    pass(s); /* its file asked for, once: none yet */
    pass(s);
    pass(s);
    CHECK_EQ_I(disk.reads, 1);
    CHECK_EQ_I(disk.writes, 0);
    turn(s, -25);
    pass(s);
    now.uptime_s = 11;
    turn(s, -5); /* still turning: not saved yet */
    pass(s);
    CHECK_EQ_I(disk.writes, 0);
    now.uptime_s = 13; /* settled */
    pass(s);
    pass(s);
    CHECK_EQ_I(disk.writes, 1);
    CHECK_EQ_I(disk.bytes, 3);
    CHECK(disk.data[0] == '7' && disk.data[1] == '0' && disk.data[2] == '\n'); /* a line of text: read in disk mode */
    now.uptime_s = 60;
    pass(s);
    CHECK_EQ_I(disk.writes, 1); /* nothing turned: nothing written */

    /* a restart: a fresh state reads it back */
    s = fresh(1);
    CHECK_EQ_I(trim_shown(s), 100);
    pass(s);
    pass(s);
    CHECK_EQ_I(trim_shown(s), 70);
    CHECK_EQ_I(disk.reads, 2);
    CHECK_EQ_I(disk.writes, 1);

    /* the storage still mounting at start: asked again until it answers */
    disk.ready = 0;
    s = fresh(1);
    pass(s);
    pass(s);
    CHECK_EQ_I(trim_shown(s), 100);
    disk.ready = 1;
    pass(s);
    pass(s);
    CHECK_EQ_I(trim_shown(s), 70);

    /* a file that isn't a trim (the owner edited it): left alone, the trim as it starts */
    disk.data[0] = 'x';
    s = fresh(1);
    pass(s);
    pass(s);
    CHECK_EQ_I(trim_shown(s), 100);
    disk.data[0] = '9';
    disk.data[1] = '9';
    disk.data[2] = '9'; /* out of range */
    s = fresh(1);
    pass(s);
    pass(s);
    CHECK_EQ_I(trim_shown(s), 100);
}

static void the_trim_is_kept_answered_at_once(void)
{
    kept(0);
}

static void the_trim_is_kept_answered_after_the_call(void)
{
    kept(1);
}

static void without_the_grant_it_works_and_forgets(void)
{
    disk = (disk_t){ .ready = 1, .bytes = -1 };
    now.uptime_s = 0;
    void *s = fresh(0); /* the service is null */
    turn(s, -30);
    now.uptime_s = 30;
    pass(s);
    CHECK_EQ_I(trim_shown(s), 70);
    CHECK_EQ_I(disk.reads + disk.writes, 0);
}

int main(void)
{
    RUN(golden_and_block_size_invariance);
    RUN(passes_its_input_and_trims_it);
    RUN(the_trim_is_kept_answered_at_once);
    RUN(the_trim_is_kept_answered_after_the_call);
    RUN(without_the_grant_it_works_and_forgets);
    return test_summary();
}
