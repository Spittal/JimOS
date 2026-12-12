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

/* jim/hal.h's disk mode, which song.c asks of (the library asks it which changes were the tape's): off */
void jim_hal_disk_info(jim_disk_info *out)
{
    memset(out, 0, sizeof *out);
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

/* The library's walk to its end from time `*now` (a step a main-loop pass, the driver's step between): the steps. */
static unsigned walk_all(uint32_t *now)
{
    *now += 1000u; /* past the poll's half second */
    jim_samples_step(*now);
    unsigned steps = 1;
    while (jim_samples_indexing() && steps < 100000u) {
        ticks(1);
        jim_samples_step(*now);
        steps++;
    }
    return steps;
}

static int entry_is(const char *folder, uint32_t i, const char *path, const char *name, uint32_t bytes, uint32_t frames)
{
    jim_sample_entry e;
    if (jim_samples_entry(folder, i, &e) != 0) {
        return 0;
    }
    const int ok = jim_str_equal(e.path, path) && jim_str_equal(e.name, name) && e.bytes == bytes && e.frames == frames;
    if (!ok) {
        test_print("     got ");
        test_print(e.path);
        test_print(" / ");
        test_print(e.name);
        test_print("\n");
    }
    return ok;
}

/* An AIFF (or AIFF-C, `compression` "NONE" or "sowt") of `n` 16-bit frames of `channels` from `pcm` (already in its
 * byte order) into `out`: its length. */
static uint32_t make_aiff(uint8_t *out, int aifc, const char *compression, unsigned channels, const uint8_t *pcm,
                          uint32_t n)
{
    static const uint8_t rate[10] = { 0x40, 0x0E, 0xAC, 0x44, 0, 0, 0, 0, 0, 0 };
    uint32_t at = 0;
    const uint32_t comm = aifc ? 22u + 2u : 18u, data = n * 2u * channels;
    const uint32_t form = 4u + 8u + comm + 8u + 8u + data;
#define B4(v) out[at++] = (uint8_t)((v) >> 24), out[at++] = (uint8_t)((v) >> 16), out[at++] = (uint8_t)((v) >> 8), \
              out[at++] = (uint8_t)(v)
    memcpy(out + at, "FORM", 4), at += 4;
    B4(form);
    memcpy(out + at, aifc ? "AIFC" : "AIFF", 4), at += 4;
    memcpy(out + at, "COMM", 4), at += 4;
    B4(comm);
    out[at++] = 0, out[at++] = (uint8_t)channels;
    B4(n);
    out[at++] = 0, out[at++] = 16;
    memcpy(out + at, rate, 10), at += 10;
    if (aifc) {
        memcpy(out + at, compression, 4), at += 4;
        out[at++] = 0, out[at++] = 0; /* an empty name, padded */
    }
    memcpy(out + at, "SSND", 4), at += 4;
    B4(8u + data);
    B4(0u);
    B4(0u);
    memcpy(out + at, pcm, data), at += data;
#undef B4
    return at;
}

/* The sample library (E139) over the unit's storage: every audio file on the drive where it is, by folder, walked a
 * step a pass once the storage is ready and again when it changes; .wav (mono, stereo mixed down), .raw, .aif in
 * their byte orders; pieces from any frame; placeholders and other rates left out; JimOS's own folder first. */
static void test_samples(void)
{
    nand_ram_init(&nand, nand_mem, HELD);
    CHECK_EQ_I(jim_op1_store_begin(nand_ram_flash(&nand), index_mem, sizeof index_mem, queue_mem, sizeof queue_mem), 0);
    uint32_t now = 0;
    jim_samples_step(now); /* mounting: the storage isn't ready, so no walk yet, nothing listed */
    CHECK_EQ_I(jim_samples_count(""), 0);
    CHECK(jim_samples_indexing()); /* (the library says the drive is being read) */
    int16_t back[200] = { 0 };
    CHECK_EQ_I(jim_samples_read("content/audio/x.raw", 0, back, sizeof back), -2); /* not ready: ask again */
    for (int i = 0; i < 100000 && jim_op1_store_fs()->state == JIM_FS_MOUNTING; i++) {
        jim_op1_store_tick();
    }
    int16_t frames[100];
    for (int i = 0; i < 100; i++) {
        frames[i] = (int16_t)(i * 300 - 15000);
    }
    char path[JIM_SAMPLE_PATH_MAX + 1u];
    CHECK_EQ_I(jim_samples_add(frames, sizeof frames, path, sizeof path), 0);
    CHECK(jim_str_equal(path, "samples/sample 01.wav"));
    CHECK_EQ_I(jim_samples_add(frames, 20, path, sizeof path), 0);
    CHECK(jim_str_equal(path, "samples/sample 02.wav"));
    /* A WAV with a LIST chunk before its data, as other programs write them; the same in stereo; at 48 kHz (left out) */
    static const uint8_t listed[] = { 'R', 'I', 'F', 'F', 50, 0, 0, 0, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ', 16, 0,
                                      0, 0, 1, 0, 1, 0, 0x44, 0xAC, 0, 0, 0x88, 0x58, 1, 0, 2, 0, 16, 0, 'L', 'I',
                                      'S', 'T', 3, 0, 0, 0, 'a', 'b', 'c', 0, 'd', 'a', 't', 'a', 8, 0, 0, 0, 1, 2, 3,
                                      4, 0x10, 0x00, 0x30, 0x00 };
    CHECK_EQ_I(jim_store_write(JIM_SAMPLES_DIR, "other.wav", listed, sizeof listed), 0);
    uint8_t stereo[sizeof listed];
    memcpy(stereo, listed, sizeof listed);
    stereo[22] = 2;
    CHECK_EQ_I(jim_hal_store_write("content/audio/drum/stereo.wav", stereo, sizeof stereo, 0, 0), 0);
    uint8_t other_rate[sizeof listed];
    memcpy(other_rate, listed, sizeof listed);
    other_rate[24] = 0x80, other_rate[25] = 0xBB; /* 48000 */
    CHECK_EQ_I(jim_hal_store_write("user/audio/synth/fast.wav", other_rate, sizeof other_rate, 0, 0), 0);
    /* .raw: headerless 16-bit little-endian mono; one of 1 byte, a placeholder */
    uint8_t raw[4000];
    for (unsigned i = 0; i < 2000u; i++) {
        raw[2u * i] = (uint8_t)(i * 7u), raw[2u * i + 1u] = (uint8_t)(i >> 3);
    }
    CHECK_EQ_I(jim_hal_store_write("content/audio/synth/tone.raw", raw, sizeof raw, 0, 0), 0);
    CHECK_EQ_I(jim_hal_store_write("content/audio/synth/empty.raw", raw, 1, 0, 0), 0);
    CHECK_EQ_I(jim_hal_store_write("content/audio/synth/notes.txt", raw, 100, 0, 0), 0);
    /* AIFF: big-endian mono; AIFF-C "sowt": little-endian stereo */
    static const uint8_t be[12] = { 0x12, 0x34, 0xFF, 0xFE, 0x00, 0x01, 0, 0, 0, 0, 0, 0 };
    uint8_t aiff[128];
    uint32_t n = make_aiff(aiff, 0, 0, 1, be, 6);
    CHECK_EQ_I(jim_hal_store_write("content/audio/drum/kit.aif", aiff, n, 0, 0), 0);
    static const uint8_t sowt[8] = { 0x10, 0x00, 0x30, 0x00, 0xF0, 0xFF, 0xF0, 0xFF };
    n = make_aiff(aiff, 1, "sowt", 2, sowt, 2);
    CHECK_EQ_I(jim_hal_store_write("content/audio/drum/Kit B.AIFF", aiff, n, 0, 0), 0);
    CHECK_EQ_I(jim_hal_store_write("mod/deep/a/b/c/d/e/f/x.raw", raw, 200, 0, 0), 0); /* deeper than the walk goes */
    const unsigned steps = walk_all(&now);
    CHECK(steps > 8u); /* a step a pass: a directory's files, or its directories, a step */
    /* the folders: JimOS's own first, then the drive's in name order; user/audio/synth's only file is 48 kHz */
    CHECK_EQ_I(jim_samples_count(""), 3);
    CHECK(entry_is("", 0, "samples", "samples", 244u + 64u + 64u, 3u));
    CHECK(entry_is("", 1, "content/audio/drum", "content/audio/drum", 68u + 66u + (uint32_t)sizeof stereo, 3u));
    CHECK(entry_is("", 2, "content/audio/synth", "content/audio/synth", 4000u, 1u));
    CHECK_EQ_I(jim_samples_count("user/audio/synth"), -1);
    CHECK_EQ_I(jim_samples_count("content/audio/synth"), 1);
    CHECK(entry_is("content/audio/synth", 0, "content/audio/synth/tone.raw", "tone", 4000u, 2000u));
    CHECK(entry_is("content/audio/drum", 0, "content/audio/drum/Kit B.AIFF", "Kit B", 68u, 2u));
    CHECK(entry_is("content/audio/drum", 1, "content/audio/drum/kit.aif", "kit", 66u, 6u));
    CHECK(entry_is("content/audio/drum", 2, "content/audio/drum/stereo.wav", "stereo", (uint32_t)sizeof stereo, 2u));
    CHECK(entry_is("samples", 0, "samples/other.wav", "other", (uint32_t)sizeof listed, 4u));
    CHECK(entry_is("samples", 1, "samples/sample 01.wav", "sample 01", 244u, 100u));
    jim_sample_entry e;
    CHECK_EQ_I(jim_samples_entry("samples", 3, &e), -1);
    /* ids (the input service's take_sample): a file's names its path; a folder has none */
    CHECK_EQ_I(jim_samples_entry("", 1, &e), 0);
    CHECK_EQ_I(e.id, -1);
    CHECK_EQ_I(jim_samples_entry("content/audio/drum", 2, &e), 0);
    const int32_t stereo_id = e.id;
    CHECK(stereo_id >= 0);
    CHECK_EQ_I(jim_samples_path(stereo_id, path, sizeof path), 0);
    CHECK(jim_str_equal(path, "content/audio/drum/stereo.wav"));
    CHECK_EQ_I(jim_samples_entry("samples", 0, &e), 0);
    CHECK_EQ_I(jim_samples_path(e.id, path, sizeof path), 0);
    CHECK(jim_str_equal(path, "samples/other.wav"));
    CHECK_EQ_I(jim_samples_path(e.id, path, 10), -1); /* too long for the room given */
    CHECK_EQ_I(jim_samples_path(-1, path, sizeof path), -1);
    CHECK_EQ_I(jim_samples_path(stereo_id + 50, path, sizeof path), -1); /* past the files */
    /* reading: whole, in pieces from any frame, at most what fits, 0 past the end */
    CHECK_EQ_I(jim_samples_read("samples/sample 01.wav", 0, back, sizeof back), (int32_t)sizeof frames);
    CHECK(memcmp(back, frames, sizeof frames) == 0);
    CHECK_EQ_I(jim_samples_read("samples/sample 01.wav", 90, back, sizeof back), 20);
    CHECK_EQ_I(back[0], frames[90]);
    CHECK_EQ_I(jim_samples_read("samples/sample 01.wav", 0, back, 10), 10);
    CHECK_EQ_I(jim_samples_read("samples/sample 01.wav", 100, back, sizeof back), 0);
    CHECK_EQ_I(jim_samples_read("samples/other.wav", 0, back, sizeof back), 8);
    CHECK(back[0] == 0x0201 && back[2] == 0x10 && back[3] == 0x30);
    CHECK_EQ_I(jim_samples_read("content/audio/drum/stereo.wav", 0, back, sizeof back), 4); /* (l + r) / 2 */
    CHECK(back[0] == (0x0201 + 0x0403) / 2 && back[1] == (0x10 + 0x30) / 2);
    CHECK_EQ_I(jim_samples_read("content/audio/drum/kit.aif", 0, back, sizeof back), 12);
    CHECK(back[0] == 0x1234 && back[1] == -2 && back[2] == 1);
    CHECK_EQ_I(jim_samples_read("content/audio/drum/Kit B.AIFF", 0, back, sizeof back), 4);
    CHECK(back[0] == (0x10 + 0x30) / 2 && back[1] == -16);
    static int16_t piece[2000];
    int32_t got = 0;
    for (uint32_t at = 0; at < 2000u; at += 300u) { /* a piece at a time, as the loaders read */
        got += jim_samples_read("content/audio/synth/tone.raw", at, piece + at, 600u);
    }
    CHECK_EQ_I(got, 4000);
    CHECK(memcmp(piece, raw, sizeof raw) == 0);
    CHECK_EQ_I(jim_samples_read("user/audio/synth/fast.wav", 0, back, sizeof back), -1); /* 48 kHz */
    CHECK_EQ_I(jim_samples_read("content/audio/synth/notes.txt", 0, back, sizeof back), -1);
    CHECK_EQ_I(jim_samples_read("content/audio/none.raw", 0, back, sizeof back), -1);
    /* kept until the drive changes: then walked again, the old rows shown until the new walk is whole */
    CHECK_EQ_I(walk_all(&now), 1u);
    CHECK_EQ_I(jim_hal_store_write("user/audio/synth/new.raw", raw, 400, 0, 0), 0);
    now += 1000u;
    jim_samples_step(now);
    CHECK(jim_samples_indexing());
    CHECK_EQ_I(jim_samples_count(""), 3);
    walk_all(&now);
    CHECK_EQ_I(jim_samples_count(""), 4);
    CHECK(entry_is("", 3, "user/audio/synth", "user/audio/synth", 400u, 1u));
    /* an id from before the drive changed is refused (its place may be another file's now); the new one works */
    CHECK_EQ_I(jim_samples_path(stereo_id, path, sizeof path), -1);
    CHECK_EQ_I(jim_samples_entry("content/audio/drum", 2, &e), 0);
    CHECK(e.id != stereo_id);
    CHECK_EQ_I(jim_samples_path(e.id, path, sizeof path), 0);
    CHECK(jim_str_equal(path, "content/audio/drum/stereo.wav"));
    flush();
    start(0); /* after a restart, the same */
    walk_all(&now);
    CHECK_EQ_I(jim_samples_count(""), 4);
    CHECK_EQ_I(jim_samples_read("samples/sample 01.wav", 0, back, sizeof back), (int32_t)sizeof frames);
    CHECK(memcmp(back, frames, sizeof frames) == 0);
    CHECK_EQ_I(nand.violations, 0);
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

/* E393: the core's own writes are counted by who needn't look again: the modules folder's scan sees only changes in
 * modules/, the library only an audio file where it walks; anyone else's change both see. */
static uint32_t seen(int library)
{
    jim_storage_info info;
    CHECK_EQ_I(jim_hal_storage_info(&info), 0);
    return info.changes - jim_store_own_changes(library);
}

static void test_own_changes(void)
{
    start(1);
    uint32_t scan = seen(0), walk = seen(1);
    CHECK_EQ_I(jim_store_write("live", "setup", "abc", 3), 0); /* made */
    CHECK_EQ_I(jim_store_write("live", "setup", "abcd", 4), 0); /* replaced */
    CHECK_EQ_I(jim_store_write_path("data/com.x.y/notes", "abc", 3), 0);
    CHECK_EQ_I(jim_store_write_path("tape/take.wav", "abc", 3), 0); /* audio by name, where the library doesn't walk */
    CHECK_EQ_I(jim_store_remove("live", "setup"), 0);
    CHECK_EQ_I(jim_store_remove("live", "setup"), -1); /* none: no change, none counted */
    CHECK_EQ_I(seen(0), scan);
    CHECK_EQ_I(seen(1), walk);
    CHECK_EQ_I(jim_store_write_path("data/com.x.y/hit.wav", "abc", 3), 0); /* audio: the library's, not the scan's */
    CHECK_EQ_I(seen(0), scan);
    CHECK(seen(1) != walk);
    walk = seen(1);
    CHECK_EQ_I(jim_store_write_path("modules/x.jmod", "abc", 3), 0); /* a module file: the scan's, not the library's */
    CHECK(seen(0) != scan);
    CHECK_EQ_I(seen(1), walk);
    scan = seen(0);
    CHECK_EQ_I(jim_store_write_path("modulesx/a", "abc", 3), 0); /* another folder whose name begins the same */
    CHECK_EQ_I(seen(0), scan);
    CHECK_EQ_I(jim_hal_store_write("live/other", "abc", 3, 0, 0), 0); /* not through the core: both look */
    CHECK(seen(0) != scan);
    CHECK(seen(1) != walk);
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
    RUN(test_own_changes);
    RUN(test_usb);
    return test_summary();
}
