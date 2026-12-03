/* Storage (ADR 0009): the core's jim/store.h over the unit's RAM store (platform/op1/src/store_ram.c), on the host
 * and in the Blackfin simulator: names checked, listing in name order, whole-file writes replacing atomically,
 * removal, and the sample library's WAV in and out (a file with an extra chunk too). */
#include "jim/store.h"
#include "store_ram.h"
#include "support/test.h"

static uint8_t memory[64u * 1024u];

/* jim/hal.h's logging, which nothing here calls but the core's objects may reference */
#include "jim/hal.h"
void jim_hal_log(jim_log_level level, const char *module, const char *text)
{
    (void)level;
    (void)module;
    (void)text;
}

static void test_names(void)
{
    CHECK(jim_store_name_ok("sub 01.jsnd"));
    CHECK(!jim_store_name_ok(""));
    CHECK(!jim_store_name_ok(".hidden"));
    CHECK(!jim_store_name_ok("Upper"));
    CHECK(!jim_store_name_ok("a/b"));
    CHECK(!jim_store_name_ok("0123456789012345678901234")); /* 25 characters */
    CHECK_EQ_I(jim_store_write("sounds/../x", "n", "a", 1), -1);
    CHECK_EQ_I(jim_store_write("sounds", "Bad", "a", 1), -1);
}

static void test_files(void)
{
    jim_op1_store_init(memory, sizeof memory);
    char name[JIM_STORE_NAME_MAX + 1u];
    uint32_t bytes = 0;
    CHECK_EQ_I(jim_store_list("sounds/synth", 0, name, &bytes), -1); /* nothing yet */
    CHECK_EQ_I(jim_store_write("sounds/synth", "b", "bbb", 3), 0);
    CHECK_EQ_I(jim_store_write("sounds/synth", "a", "aaaa", 4), 0);
    CHECK_EQ_I(jim_store_write("sounds/drum", "c", "c", 1), 0);
    CHECK_EQ_I(jim_store_list("sounds/synth", 0, name, &bytes), 0); /* name order, this directory only */
    CHECK(jim_str_equal(name, "a"));
    CHECK_EQ_I(bytes, 4);
    CHECK_EQ_I(jim_store_list("sounds/synth", 1, name, &bytes), 0);
    CHECK(jim_str_equal(name, "b"));
    CHECK_EQ_I(jim_store_list("sounds/synth", 2, name, &bytes), -1);
    char buf[8] = { 0 };
    CHECK_EQ_I(jim_store_write("sounds/synth", "b", "BBBBB", 5), 0); /* replaced */
    CHECK_EQ_I(jim_store_read("sounds/synth", "b", 1, buf, sizeof buf), 4);
    CHECK(buf[0] == 'B' && buf[3] == 'B');
    CHECK_EQ_I(jim_store_read("sounds/synth", "a", 0, buf, sizeof buf), 4); /* the others intact after the slide */
    CHECK(buf[0] == 'a' && buf[3] == 'a');
    CHECK_EQ_I(jim_store_read("sounds/drum", "c", 0, buf, sizeof buf), 1);
    CHECK_EQ_I(jim_store_remove("sounds/synth", "a"), 0);
    CHECK_EQ_I(jim_store_remove("sounds/synth", "a"), -1);
    CHECK_EQ_I(jim_store_read("sounds/synth", "a", 0, buf, sizeof buf), -1);
    CHECK_EQ_I(jim_store_read("sounds/synth", "b", 0, buf, sizeof buf), 5);
    CHECK_EQ_I(jim_store_write("big", "x", memory, sizeof memory), -1); /* no room: refused, nothing changed */
    CHECK_EQ_I(jim_store_read("sounds/drum", "c", 0, buf, sizeof buf), 1);
}

static void test_samples(void)
{
    jim_op1_store_init(memory, sizeof memory);
    CHECK_EQ_I(jim_samples_count(), 0);
    int16_t frames[100];
    for (int i = 0; i < 100; i++) {
        frames[i] = (int16_t)(i * 300 - 15000);
    }
    char name[32];
    CHECK_EQ_I(jim_samples_add(frames, sizeof frames, name, sizeof name), 0);
    CHECK(jim_str_equal(name, "sample 01"));
    CHECK_EQ_I(jim_samples_add(frames, 20, name, sizeof name), 0);
    CHECK(jim_str_equal(name, "sample 02"));
    CHECK_EQ_I(jim_samples_count(), 2);
    CHECK_EQ_I(jim_samples_name(0, name, sizeof name), 0);
    CHECK(jim_str_equal(name, "sample 01"));
    int16_t back[100] = { 0 };
    CHECK_EQ_I(jim_samples_read(0, back, sizeof back), (int32_t)sizeof frames);
    int same = 1;
    for (int i = 0; i < 100; i++) {
        same &= back[i] == frames[i];
    }
    CHECK(same);
    CHECK_EQ_I(jim_samples_read_named("sample 02", back, sizeof back), 20);
    CHECK_EQ_I(jim_samples_read(0, back, 10), 10); /* at most what fits */
    /* A WAV with a LIST chunk before its data, as other programs write them; and one that is stereo: refused. */
    static const uint8_t listed[] = { 'R', 'I', 'F', 'F', 50, 0, 0, 0, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ', 16, 0,
                                      0, 0, 1, 0, 1, 0, 0x44, 0xAC, 0, 0, 0x88, 0x58, 1, 0, 2, 0, 16, 0, 'L', 'I',
                                      'S', 'T', 3, 0, 0, 0, 'a', 'b', 'c', 0, 'd', 'a', 't', 'a', 4, 0, 0, 0, 1, 2, 3,
                                      4 };
    CHECK_EQ_I(jim_store_write(JIM_SAMPLES_DIR, "other.wav", listed, sizeof listed), 0);
    CHECK_EQ_I(jim_samples_read_named("other", back, sizeof back), 4);
    CHECK_EQ_I(back[0], 0x0201);
    uint8_t stereo[sizeof listed];
    for (unsigned i = 0; i < sizeof listed; i++) {
        stereo[i] = listed[i];
    }
    stereo[22] = 2;
    CHECK_EQ_I(jim_store_write(JIM_SAMPLES_DIR, "stereo.wav", stereo, sizeof stereo), 0);
    CHECK_EQ_I(jim_samples_read_named("stereo", back, sizeof back), -1);
    CHECK_EQ_I(jim_store_write(JIM_SAMPLES_DIR, "notes.txt", "x", 1), 0); /* not a .wav: not a sample */
    CHECK_EQ_I(jim_samples_count(), 4);
}

int main(void)
{
    RUN(test_names);
    RUN(test_files);
    RUN(test_samples);
    return test_summary();
}
