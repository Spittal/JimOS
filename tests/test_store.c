/* Storage (ADR 0011): the core's jim/store.h over the unit's storage (platform/op1/src/store_nand.c, yaffs_fs.c) on a
 * NAND in memory (support/nand_ram.c): names checked, listing in name order (directories left out), whole-file writes
 * replacing atomically, removal, the sample library's WAV in and out (a file with an extra chunk too); the files over
 * USB (store_usb.c): list, read, write (streamed, CRC-checked, the queue full taken in part), remove, refusals. Host
 * only. */
#include <string.h>

#include "jim/hal.h"
#include "jim/store.h"
#include "store_nand.h"
#include "store_usb.h"
#include "support/nand_ram.h"
#include "support/test.h"

#define HELD 48u

static uint8_t nand_mem[HELD * 64u * NAND_RAM_PAGE];
static uint8_t index_mem[1536u << 10];
static uint8_t queue_mem[256u << 10];
static uint8_t big[400000];
static nand_ram nand;

/* jim/hal.h's logging, which nothing here calls but the core's objects may reference */
void jim_hal_log(jim_log_level level, const char *module, const char *text)
{
    (void)level;
    (void)module;
    (void)text;
}

static void ticks(uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        jim_op1_store_tick();
        jim_op1_store_usb_tick();
    }
}

/* A NAND (new, or as it is) mounted. */
static void start(int fresh)
{
    if (fresh) {
        nand_ram_init(&nand, nand_mem, HELD);
    }
    CHECK_EQ_I(jim_op1_store_begin(nand_ram_flash(&nand), index_mem, sizeof index_mem, queue_mem, sizeof queue_mem), 0);
    char probe[4];
    CHECK_EQ_I(jim_hal_store_read("x", 0, probe, 1), -2); /* mounting */
    for (int i = 0; i < 100000 && jim_op1_store_fs()->state == JIM_FS_MOUNTING; i++) {
        jim_op1_store_tick();
    }
    CHECK_EQ_I(jim_op1_store_fs()->state, JIM_FS_READY);
}

static void flush(void)
{
    for (int i = 0; i < 1000000 && !jim_fs_idle(jim_op1_store_fs()); i++) {
        ticks(1);
    }
}

static void test_names(void)
{
    start(1);
    CHECK(jim_store_name_ok("sub 01.jsnd"));
    CHECK(!jim_store_name_ok(""));
    CHECK(!jim_store_name_ok(".hidden"));
    CHECK(!jim_store_name_ok("Upper"));
    CHECK(!jim_store_name_ok("a/b"));
    CHECK(!jim_store_name_ok("0123456789012345678901234")); /* 25 characters */
    CHECK_EQ_I(jim_store_write("sounds/../x", "n", "a", 1), -1);
    CHECK_EQ_I(jim_store_write("sounds", "Bad", "a", 1), -1);
    CHECK_EQ_I(jim_hal_store_protected("OP1_vdk.ldr"), 1);
    CHECK_EQ_I(jim_hal_store_write("samsung.dat", "x", 1, 0, 0), -1);
}

static void test_files(void)
{
    start(1);
    char name[JIM_STORE_NAME_MAX + 1u];
    uint32_t bytes = 0;
    CHECK_EQ_I(jim_store_list("sounds/synth", 0, name, &bytes), -1); /* nothing yet */
    CHECK_EQ_I(jim_store_write("sounds/synth", "b", "bbb", 3), 0);
    CHECK_EQ_I(jim_store_write("sounds/synth", "a", "aaaa", 4), 0);
    CHECK_EQ_I(jim_store_write("sounds/synth/sub", "c", "c", 1), 0); /* a directory among them: not listed */
    CHECK_EQ_I(jim_store_list("sounds/synth", 0, name, &bytes), 0); /* name order, this directory's files only */
    CHECK(jim_str_equal(name, "a"));
    CHECK_EQ_I(bytes, 4);
    CHECK_EQ_I(jim_store_list("sounds/synth", 1, name, &bytes), 0);
    CHECK(jim_str_equal(name, "b"));
    CHECK_EQ_I(jim_store_list("sounds/synth", 2, name, &bytes), -1);
    int is_dir = 0;
    CHECK_EQ_I(jim_hal_store_list("sounds/synth", 2, name, sizeof name, &bytes, &is_dir), 0); /* the HAL lists it */
    CHECK(jim_str_equal(name, "sub") && is_dir);
    char buf[8] = { 0 };
    CHECK_EQ_I(jim_store_write("sounds/synth", "b", "BBBBB", 5), 0); /* replaced */
    CHECK_EQ_I(jim_store_read("sounds/synth", "b", 1, buf, sizeof buf), 4);
    CHECK(buf[0] == 'B' && buf[3] == 'B');
    ticks(3); /* part written: still read whole */
    CHECK_EQ_I(jim_store_read("sounds/synth", "a", 0, buf, sizeof buf), 4);
    CHECK(buf[0] == 'a' && buf[3] == 'a');
    CHECK_EQ_I(jim_store_remove("sounds/synth", "a"), 0);
    CHECK_EQ_I(jim_store_remove("sounds/synth", "a"), -1);
    CHECK_EQ_I(jim_store_read("sounds/synth", "a", 0, buf, sizeof buf), -1);
    CHECK_EQ_I(jim_store_read("sounds/synth", "b", 0, buf, sizeof buf), 5);
    CHECK_EQ_I(jim_store_write("big", "x", big, sizeof big), -1); /* more than the queue: refused, nothing changed */
    flush();
    start(0); /* after a restart, the same */
    CHECK_EQ_I(jim_store_read("sounds/synth", "b", 0, buf, sizeof buf), 5);
    CHECK(buf[0] == 'B');
    CHECK_EQ_I(jim_store_read("sounds/synth", "a", 0, buf, sizeof buf), -1);
    CHECK_EQ_I(jim_store_read("sounds/synth/sub", "c", 0, buf, sizeof buf), 1);
    jim_storage_info info;
    CHECK_EQ_I(jim_hal_storage_info(&info), 0);
    CHECK(info.ready && !info.simulated);
    CHECK_EQ_I(info.total_bytes, HELD * 64u * 2048u);
    CHECK(info.free_bytes > info.reserve_bytes && info.free_bytes < info.total_bytes);
    CHECK_EQ_I(nand.violations, 0);
}

static void test_samples(void)
{
    start(1);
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
    CHECK(memcmp(back, frames, sizeof frames) == 0);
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
    memcpy(stereo, listed, sizeof listed);
    stereo[22] = 2;
    CHECK_EQ_I(jim_store_write(JIM_SAMPLES_DIR, "stereo.wav", stereo, sizeof stereo), 0);
    CHECK_EQ_I(jim_samples_read_named("stereo", back, sizeof back), -1);
    CHECK_EQ_I(jim_store_write(JIM_SAMPLES_DIR, "notes.txt", "x", 1), 0); /* not a .wav: not a sample */
    CHECK_EQ_I(jim_samples_count(), 4);
    flush();
    start(0);
    CHECK_EQ_I(jim_samples_count(), 4);
    CHECK_EQ_I(jim_samples_read_named("sample 01", back, sizeof back), (int32_t)sizeof frames);
    CHECK(memcmp(back, frames, sizeof frames) == 0);
}

/* ---- the files over USB (store_usb.c), as tools/jimos.py sends them ---- */

static uint32_t crc32(const uint8_t *p, uint32_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++) {
            c = c & 1u ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        }
    }
    return ~c;
}

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static int path(const char *p)
{
    const uint32_t n = (uint32_t)strlen(p);
    for (uint32_t at = 0; at == 0 || at < n; at += 56u) {
        if (jim_op1_store_usb_out(JIM_STORE_USB_PATH, at, (const uint8_t *)p + at, n - at < 56u ? n - at : 56u)) {
            return -1;
        }
    }
    return 0;
}

static int cmd(uint32_t what, const uint8_t *data, unsigned n)
{
    return jim_op1_store_usb_out(JIM_STORE_USB_COMMAND, what, data, n);
}

static uint32_t status_word(unsigned k)
{
    uint8_t s[32];
    CHECK_EQ_I(jim_op1_store_usb_in(JIM_STORE_USB_STATUS, s, sizeof s), 32);
    return le32(s + 4u * k);
}

/* The view, 64 bytes a request. */
static uint32_t view(uint8_t *out)
{
    uint32_t got = 0;
    for (;;) {
        const int n = jim_op1_store_usb_in(got, out + got, 64);
        if (n <= 0) {
            return got;
        }
        got += (uint32_t)n;
    }
}

/* A file pushed as the tool does: path, begin, 56-byte pieces (resending from what was taken when the queue is full),
 * end, then the status polled until it lands. */
static int push(const char *p, const uint8_t *bytes, uint32_t size, uint32_t crc_fudge)
{
    uint8_t begin[8];
    const uint32_t c = crc32(bytes, size) ^ crc_fudge;
    for (int i = 0; i < 4; i++) {
        begin[i] = (uint8_t)(size >> (8 * i));
        begin[4 + i] = (uint8_t)(c >> (8 * i));
    }
    if (path(p) || cmd(JIM_STORE_USB_WRITE, begin, 8)) {
        return -1;
    }
    uint32_t at = 0, stalls = 0;
    while (at < size) {
        const uint32_t n = size - at < 56u ? size - at : 56u;
        if (jim_op1_store_usb_out(JIM_STORE_USB_DATA, at, bytes + at, n)) {
            stalls++;
            at = status_word(2); /* what it took */
            ticks(4);
            if (stalls > 100000u) {
                return -1;
            }
            continue;
        }
        at += n;
    }
    if (cmd(JIM_STORE_USB_END, 0, 0)) {
        return -1;
    }
    for (int i = 0; i < 100000 && (status_word(3) & 2u); i++) {
        ticks(1);
    }
    return (int32_t)status_word(0) == 0 ? 0 : -1;
}

static void test_usb(void)
{
    static uint8_t out[400000];
    start(1);
    for (uint32_t i = 0; i < sizeof big; i++) {
        big[i] = (uint8_t)(i * 7u + (i >> 9));
    }
    CHECK_EQ_I(push("samples/long.wav", big, 300000, 0), 0); /* more than the queue holds at once */
    CHECK_EQ_I(push("presets/a b.jsnd", (const uint8_t *)"preset", 6, 0), 0);
    CHECK_EQ_I(path("samples/long.wav") | cmd(JIM_STORE_USB_READ, 0, 0), 0);
    CHECK_EQ_I(status_word(1), 300000);
    CHECK_EQ_I(view(out), 300000);
    CHECK(memcmp(out, big, 300000) == 0);
    /* the root's listing: is_dir, size, the name's length, the name */
    CHECK_EQ_I(path("") | cmd(JIM_STORE_USB_LIST, 0, 0), 0);
    const uint32_t n = view(out);
    CHECK_EQ_I(n, status_word(1));
    CHECK_EQ_I(n, 2u * 6u + 7u + 7u);
    CHECK(out[0] == 1 && out[5] == 7 && memcmp(out + 6, "presets", 7) == 0);
    /* refused: a wrong CRC (the old file stays), a protected file, a piece out of order, an unknown request */
    CHECK_EQ_I(push("presets/a b.jsnd", (const uint8_t *)"XXXXXX", 6, 1), -1);
    flush();
    CHECK_EQ_I(path("presets/a b.jsnd") | cmd(JIM_STORE_USB_READ, 0, 0), 0);
    CHECK_EQ_I(view(out), 6);
    CHECK(memcmp(out, "preset", 6) == 0);
    CHECK_EQ_I(push("OP1_vdk.ldr", (const uint8_t *)"x", 1, 0), -1);
    const uint8_t begin[8] = { 2, 0, 0, 0, 0, 0, 0, 0 };
    CHECK_EQ_I(path("x/y") | cmd(JIM_STORE_USB_WRITE, begin, 8), 0);
    CHECK_EQ_I(jim_op1_store_usb_out(JIM_STORE_USB_DATA, 1, (const uint8_t *)"z", 1), -1); /* not at 0 */
    CHECK_EQ_I(cmd(JIM_STORE_USB_ABORT, 0, 0), 0);
    CHECK_EQ_I(jim_op1_store_usb_out(3, 0, begin, 4), -2); /* not one of its requests */
    CHECK_EQ_I(path("nothing") | cmd(JIM_STORE_USB_READ, 0, 0), -1);
    /* removal, then a restart: what was pushed is there */
    CHECK_EQ_I(path("presets/a b.jsnd") | cmd(JIM_STORE_USB_REMOVE, 0, 0), 0);
    CHECK_EQ_I(path("presets") | cmd(JIM_STORE_USB_REMOVE, 0, 0), 0);
    flush();
    start(0);
    CHECK_EQ_I(path("samples/long.wav") | cmd(JIM_STORE_USB_READ, 0, 0), 0);
    CHECK_EQ_I(view(out), 300000);
    CHECK(memcmp(out, big, 300000) == 0);
    CHECK_EQ_I(path("presets") | cmd(JIM_STORE_USB_LIST, 0, 0), 0);
    CHECK_EQ_I(status_word(1), 0);
    CHECK_EQ_I(path("x") | cmd(JIM_STORE_USB_LIST, 0, 0), 0);
    CHECK_EQ_I(status_word(1), 0); /* the aborted write left nothing */
    CHECK_EQ_I(nand.violations, 0);
}

int main(void)
{
    RUN(test_names);
    RUN(test_files);
    RUN(test_samples);
    RUN(test_usb);
    return test_summary();
}
