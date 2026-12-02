/* The device log's ring (platform/op1/src/log_ring.c, E37): reads, overwriting, restarts. */
#include "../platform/op1/src/log_ring.h"
#include "support/test.h"

static jim_log_ring ring;

static uint32_t start_of(const uint8_t *reply)
{
    return (uint32_t)reply[0] | (uint32_t)reply[1] << 8 | (uint32_t)reply[2] << 16 | (uint32_t)reply[3] << 24;
}

static void test_boot_and_read(void)
{
    ring.magic = 0x12345678u; /* garbage, as after power-on */
    ring.total = 0xFFFFFFF0u;
    CHECK_EQ_I(jim_log_ring_boot(&ring), 1);
    CHECK_EQ_I(ring.total, 0);
    jim_log_ring_put(&ring, "hello\n");
    uint8_t out[64];
    CHECK_EQ_I(jim_log_ring_reply(&ring, 0, out, sizeof out), 4 + 6);
    CHECK_EQ_I(start_of(out), 0);
    CHECK(out[4] == 'h' && out[9] == '\n');
    CHECK_EQ_I(jim_log_ring_reply(&ring, 6, out, sizeof out), 4); /* nothing new */
    CHECK_EQ_I(start_of(out), 6);
    CHECK_EQ_I(jim_log_ring_reply(&ring, 2, out, 7), 7); /* at most max - 4 bytes */
    CHECK(out[4] == 'l' && out[6] == 'o');
    CHECK_EQ_I(jim_log_ring_reply(&ring, 0, out, 4), -1);
}

static void test_restart_keeps_the_log(void)
{
    CHECK_EQ_I(jim_log_ring_boot(&ring), 2);
    CHECK_EQ_I(ring.total, 6);
    uint8_t out[64];
    CHECK_EQ_I(jim_log_ring_reply(&ring, 100, out, sizeof out), 4 + 6); /* host ahead: from the oldest */
    CHECK_EQ_I(start_of(out), 0);
}

static void test_overwrite(void)
{
    jim_log_ring_boot(&ring);
    static char block[1025];
    for (int i = 0; i < 1024; i++) {
        block[i] = (char)('a' + i % 26);
    }
    for (int i = 0; i < (int)(JIM_LOG_RING_SIZE / 1024u) + 4; i++) { /* 4 KB more than the ring holds */
        jim_log_ring_put(&ring, block);
    }
    const uint32_t total = ring.total, oldest = total - JIM_LOG_RING_SIZE;
    uint8_t out[64];
    CHECK_EQ_I(jim_log_ring_reply(&ring, 0, out, sizeof out), 64);
    CHECK_EQ_I(start_of(out), oldest);
    const uint32_t first = oldest - 6; /* the block bytes start after "hello\n" */
    CHECK_EQ_I(out[4], 'a' + first % 1024 % 26);
    CHECK_EQ_I(jim_log_ring_reply(&ring, total - 3, out, sizeof out), 4 + 3);
}

int main(void)
{
    RUN(test_boot_and_read);
    RUN(test_restart_keeps_the_log);
    RUN(test_overwrite);
    return test_summary();
}
