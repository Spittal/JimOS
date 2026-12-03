/* Storage (ADR 0009): the core's jim/store.h over the unit's RAM store (platform/op1/src/store_ram.c), on the host
 * and in the Blackfin simulator: names checked, listing in name order, whole-file writes replacing atomically,
 * removal, and the sample library's WAV in and out (a file with an extra chunk too); the backup and restore over USB
 * (store_usb.c). */
#include "jim/store.h"
#include "store_ram.h"
#include "store_usb.h"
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

/* ---- the backup and restore over USB (store_usb.c) ---- */

static uint8_t stream_buf[8u * 1024u];
static uint8_t other[64u * 1024u];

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

/* One file sent as tools/jimos.py restore does: begin, 56-byte chunks of the file then its path, commit. */
static int send_file(const char *path, const uint8_t *bytes, uint32_t size)
{
    uint8_t whole[1024];
    uint32_t plen = 0;
    while (path[plen]) {
        plen++;
    }
    for (uint32_t i = 0; i < size; i++) {
        whole[i] = bytes[i];
    }
    for (uint32_t i = 0; i < plen; i++) {
        whole[size + i] = (uint8_t)path[i];
    }
    const uint8_t begin[5] = { (uint8_t)size, (uint8_t)(size >> 8), (uint8_t)(size >> 16), (uint8_t)(size >> 24),
                               (uint8_t)plen };
    if (jim_op1_store_usb_out(JIM_STORE_USB_BEGIN, 0, begin, 5)) {
        return -1;
    }
    for (uint32_t at = 0; at < size + plen; at += 56u) {
        const uint32_t n = size + plen - at < 56u ? size + plen - at : 56u;
        if (jim_op1_store_usb_out(JIM_STORE_USB_CHUNK, at, whole + at, n)) {
            return -1;
        }
    }
    const uint32_t c = crc32(whole, size + plen);
    const uint8_t crc[4] = { (uint8_t)c, (uint8_t)(c >> 8), (uint8_t)(c >> 16), (uint8_t)(c >> 24) };
    return jim_op1_store_usb_out(JIM_STORE_USB_COMMIT, 0, crc, 4);
}

static void test_backup(void)
{
    uint8_t wav[300];
    for (unsigned i = 0; i < sizeof wav; i++) {
        wav[i] = (uint8_t)(i * 7u + 3u);
    }
    jim_op1_store_init(memory, sizeof memory);
    CHECK_EQ_I(jim_store_write("sounds/synth", "a.jsnd", "aaaa", 4), 0);
    CHECK_EQ_I(jim_store_write("samples", "s.wav", wav, sizeof wav), 0);
    CHECK_EQ_I(jim_store_write("settings", "x", "x", 1), 0);

    uint8_t status[24];
    CHECK_EQ_I(jim_op1_store_usb_in(JIM_STORE_USB_STATUS, status, 23), -1); /* too small for it */
    CHECK_EQ_I(jim_op1_store_usb_in(JIM_STORE_USB_STATUS, status, sizeof status), 24);
    const uint32_t length = le32(status);
    CHECK_EQ_I(length, 8u + (1u + 19u + 4u + 4u) + (1u + 13u + 4u + 300u) + (1u + 10u + 4u + 1u));
    CHECK_EQ_I(le32(status + 4), jim_op1_store_generation());
    CHECK_EQ_I(le32(status + 12), 0u); /* no NAND store in this test */
    CHECK_EQ_I(le32(status + 16) + le32(status + 20), sizeof memory);

    uint32_t got = 0; /* read as the tool does: 64 bytes a request until a short reply */
    for (;;) {
        const int n = jim_op1_store_usb_in(got, stream_buf + got, 64);
        CHECK(n >= 0);
        got += (uint32_t)n;
        if (n < 64) {
            break;
        }
    }
    CHECK_EQ_I(got, length);
    CHECK_EQ_I(jim_op1_store_usb_in(length, stream_buf, 64), 0);
    CHECK_EQ_I(jim_op1_store_usb_in(0xFFFFFFF0u, stream_buf + 4000, 64), 0);
    CHECK(stream_buf[0] == 'J' && stream_buf[1] == 'B' && stream_buf[2] == 'K' && stream_buf[3] == '1');
    CHECK_EQ_I(le32(stream_buf + 4), 3u);

    /* restored into an empty store: every file back, byte for byte */
    jim_op1_store_init(other, sizeof other);
    uint32_t at = 8;
    for (unsigned f = 0; f < 3u; f++) {
        char path[JIM_STORE_PATH_MAX + 1u];
        const uint8_t plen = stream_buf[at];
        for (unsigned i = 0; i < plen; i++) {
            path[i] = (char)stream_buf[at + 1u + i];
        }
        path[plen] = 0;
        const uint32_t size = le32(stream_buf + at + 1u + plen);
        CHECK_EQ_I(send_file(path, stream_buf + at + 5u + plen, size), 0);
        at += 5u + plen + size;
    }
    CHECK_EQ_I(at, length);
    uint8_t back[512];
    CHECK_EQ_I(jim_store_read("sounds/synth", "a.jsnd", 0, back, sizeof back), 4);
    CHECK(back[0] == 'a' && back[3] == 'a');
    CHECK_EQ_I(jim_store_read("samples", "s.wav", 0, back, sizeof back), (int)sizeof wav);
    int same = 1;
    for (unsigned i = 0; i < sizeof wav; i++) {
        same &= back[i] == wav[i];
    }
    CHECK(same);
    CHECK_EQ_I(jim_store_read("settings", "x", 0, back, sizeof back), 1);

    /* a file of the same path replaces it */
    CHECK_EQ_I(send_file("settings/x", (const uint8_t *)"yy", 2), 0);
    CHECK_EQ_I(jim_store_read("settings", "x", 0, back, sizeof back), 2);
    CHECK(back[0] == 'y');

    /* refused: a name the core refuses, no directory, a wrong CRC, chunks out of order, too big, the store changed */
    CHECK_EQ_I(send_file("sounds/Bad", (const uint8_t *)"b", 1), -1);
    CHECK_EQ_I(send_file("nodir", (const uint8_t *)"b", 1), -1);
    CHECK_EQ_I(jim_store_read("sounds", "Bad", 0, back, sizeof back), -1);
    const uint8_t begin[5] = { 2, 0, 0, 0, 3 };
    CHECK_EQ_I(jim_op1_store_usb_out(JIM_STORE_USB_BEGIN, 0, begin, 5), 0);
    CHECK_EQ_I(jim_op1_store_usb_out(JIM_STORE_USB_CHUNK, 1, (const uint8_t *)"z", 1), -1); /* not at 0 */
    CHECK_EQ_I(jim_op1_store_usb_out(JIM_STORE_USB_CHUNK, 0, (const uint8_t *)"zzs/q", 5), 0);
    CHECK_EQ_I(jim_op1_store_usb_out(JIM_STORE_USB_CHUNK, 5, (const uint8_t *)"z", 1), -1); /* past its end */
    const uint8_t wrong[4] = { 1, 2, 3, 4 };
    CHECK_EQ_I(jim_op1_store_usb_out(JIM_STORE_USB_COMMIT, 0, wrong, 4), -1);
    CHECK_EQ_I(jim_store_read("s", "q", 0, back, sizeof back), -1);
    CHECK_EQ_I(jim_op1_store_usb_out(JIM_STORE_USB_COMMIT, 0, wrong, 4), -1); /* nothing open any more */
    const uint8_t huge[5] = { 0, 0, 0x10, 0, 3 }; /* 1 MB: more than the free memory */
    CHECK_EQ_I(jim_op1_store_usb_out(JIM_STORE_USB_BEGIN, 0, huge, 5), -1);
    CHECK_EQ_I(jim_op1_store_usb_out(JIM_STORE_USB_BEGIN, 0, begin, 5), 0);
    CHECK_EQ_I(jim_op1_store_usb_out(JIM_STORE_USB_CHUNK, 0, (const uint8_t *)"zzs/q", 5), 0);
    CHECK_EQ_I(jim_store_write("settings", "w", "w", 1), 0); /* the store changes under it */
    const uint32_t c = crc32((const uint8_t *)"zzs/q", 5);
    const uint8_t right[4] = { (uint8_t)c, (uint8_t)(c >> 8), (uint8_t)(c >> 16), (uint8_t)(c >> 24) };
    CHECK_EQ_I(jim_op1_store_usb_out(JIM_STORE_USB_COMMIT, 0, right, 4), -1);
    CHECK_EQ_I(jim_store_read("s", "q", 0, back, sizeof back), -1);
    CHECK_EQ_I(send_file("s/q", (const uint8_t *)"zz", 2), 0); /* and the same file, sent again, goes */
    CHECK_EQ_I(jim_store_read("s", "q", 0, back, sizeof back), 2);
    CHECK_EQ_I(jim_op1_store_usb_out(3, 0, right, 4), -2); /* not one of its requests */
}

int main(void)
{
    RUN(test_names);
    RUN(test_files);
    RUN(test_samples);
    RUN(test_backup);
    return test_summary();
}
