/* A module's own folder (core/os/src/modstore.c; the storage service, ADR 0020 section 2, E270), over a storage kept
 * in memory here: every path it reaches is data/<id>/<name>, whatever the name asked (no path escapes), sizes and the
 * store's own refusal are all that bound it, failures come back as codes, and the storage not being ready (mounting, disk mode) is one of them.
 * Who may ask, and an isolated module's requests, are the services': tests/test_services.c. */
#include "../core/os/src/modstore.c"

#include "support/test.h"

/* ---- the platform's storage, in memory: files by path, the first bytes of each kept ---- */

#define FILES 48u
#define KEPT 64u
static struct {
    char path[JIM_STORE_PATH_MAX + 1u];
    uint32_t bytes;
    uint8_t data[KEPT];
    int is_dir;
} files[FILES];
static int hal_ready = 1, hal_disk = JIM_DISK_MODE_OFF, hal_none, hal_full;
static unsigned writes, removes;
static char last_path[JIM_STORE_PATH_MAX + 1u];

static int find_file(const char *p)
{
    for (unsigned i = 0; i < FILES; i++) {
        if (files[i].path[0] && jim_str_equal(files[i].path, p)) {
            return (int)i;
        }
    }
    return -1;
}

static void put(const char *p, const void *data, uint32_t bytes, int is_dir)
{
    int i = find_file(p);
    for (unsigned k = 0; i < 0 && k < FILES; k++) {
        i = files[k].path[0] ? -1 : (int)k;
    }
    if (i < 0) {
        return;
    }
    jim_str_copy(files[i].path, sizeof files[i].path, p);
    files[i].bytes = bytes;
    files[i].is_dir = is_dir;
    for (uint32_t b = 0; b < KEPT; b++) {
        files[i].data[b] = data && b < bytes ? ((const uint8_t *)data)[b] : 0;
    }
}

/* The name of `p` inside `dir`, or null: not directly in it. */
static const char *inside(const char *p, const char *dir)
{
    unsigned n = 0;
    while (dir[n] && p[n] == dir[n]) {
        n++;
    }
    if (dir[n] || p[n] != '/') {
        return 0;
    }
    for (const char *c = p + n + 1u; *c; c++) {
        if (*c == '/') {
            return 0;
        }
    }
    return p + n + 1u;
}

static int before(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return (unsigned char)*a < (unsigned char)*b;
}

int jim_hal_store_list(const char *dir, uint32_t index, char *name, uint32_t name_max, uint32_t *bytes, int *is_dir)
{
    int at = -1; /* the index-th in name order */
    for (uint32_t n = 0; n <= index; n++) {
        int next = -1;
        for (unsigned i = 0; i < FILES; i++) {
            const char *in = files[i].path[0] ? inside(files[i].path, dir) : 0;
            if (in && (at < 0 || before(inside(files[at].path, dir), in)) &&
                (next < 0 || before(in, inside(files[next].path, dir)))) {
                next = (int)i;
            }
        }
        if (next < 0) {
            return -1;
        }
        at = next;
    }
    jim_str_copy(name, (int)name_max, inside(files[at].path, dir));
    *bytes = files[at].bytes;
    *is_dir = files[at].is_dir;
    return 0;
}

int32_t jim_hal_store_read(const char *p, uint32_t offset, void *buf, uint32_t max)
{
    jim_str_copy(last_path, sizeof last_path, p);
    const int i = find_file(p);
    if (i < 0 || files[i].is_dir) {
        return -1;
    }
    uint32_t n = 0;
    for (; n < max && offset + n < files[i].bytes; n++) {
        ((uint8_t *)buf)[n] = offset + n < KEPT ? files[i].data[offset + n] : 0;
    }
    return (int32_t)n;
}

int jim_hal_store_write(const char *p, const void *head, uint32_t head_bytes, const void *body, uint32_t body_bytes)
{
    (void)body, (void)body_bytes;
    jim_str_copy(last_path, sizeof last_path, p);
    writes++;
    if (hal_full) {
        return -1;
    }
    put(p, head, head_bytes, 0);
    return 0;
}

int jim_hal_store_remove(const char *p)
{
    jim_str_copy(last_path, sizeof last_path, p);
    removes++;
    const int i = find_file(p);
    if (i < 0) {
        return -1;
    }
    files[i].path[0] = 0;
    return 0;
}

int jim_hal_storage_info(jim_storage_info *out)
{
    out->ready = hal_ready;
    out->free_bytes = 123456u;
    return hal_none ? -1 : 0;
}

void jim_hal_disk_info(jim_disk_info *out)
{
    out->state = hal_disk;
}

/* Issue #78: the platform's stream, one at a time: a part of 1000 bytes a call at most, done at its second end */
static struct {
    int open, ends, aborts;
    char path[JIM_STORE_PATH_MAX + 1u];
    uint32_t head, bytes;
    uint8_t body[KEPT];
} stream;

int jim_hal_store_stream_begin(const char *p, uint32_t head_bytes)
{
    if (stream.open) {
        return -1;
    }
    stream.open = 1;
    stream.ends = 0;
    jim_str_copy(stream.path, sizeof stream.path, p);
    stream.head = head_bytes;
    stream.bytes = 0;
    return 0;
}

int32_t jim_hal_store_stream(int handle, const void *data, uint32_t bytes)
{
    if (handle != 0 || !stream.open) {
        return -1;
    }
    const uint32_t n = bytes < 1000u ? bytes : 1000u;
    for (uint32_t i = 0; i < n; i++) {
        if (stream.bytes + i < KEPT) {
            stream.body[stream.bytes + i] = ((const uint8_t *)data)[i];
        }
    }
    stream.bytes += n;
    return (int32_t)n;
}

int jim_hal_store_stream_end(int handle, const void *head)
{
    if (handle != 0 || !stream.open) {
        return -1;
    }
    if (stream.ends++ == 0) {
        return 1;
    }
    (void)head;
    put(stream.path, stream.body, stream.head + stream.bytes, 0);
    stream.open = 0;
    return 0;
}

void jim_hal_store_stream_abort(int handle)
{
    if (handle == 0 && stream.open) {
        stream.open = 0;
        stream.aborts++;
    }
}

static void fresh(void)
{
    stream = (__typeof__(stream)){ 0 };
    for (unsigned i = 0; i < FILES; i++) {
        files[i].path[0] = 0;
    }
    hal_ready = 1;
    hal_disk = JIM_DISK_MODE_OFF;
    hal_none = hal_full = 0;
    writes = removes = 0;
    last_path[0] = 0;
}

static const char ID[] = "com.example.notes";
static jim_storage_status status;
#define BIG (300u * 1024u) /* more than the 256 KB a folder could hold until E276 */
static uint8_t block[BIG];

static void status_fresh(void)
{
    status = (jim_storage_status){ 0 };
}

/* ---- the tests ---- */

static void a_file_written_read_listed_and_removed(void)
{
    fresh();
    status_fresh();
    char back[16] = "";
    CHECK_EQ_I(jim_modstore_read(ID, "tune", 0, back, sizeof back), JIM_STORAGE_NO_FILE);
    CHECK_EQ_I(jim_modstore_write(ID, "tune", "a440", 4, &status), 0);
    CHECK(jim_str_equal(last_path, "data/com.example.notes/tune")); /* its own folder, by the core */
    CHECK_EQ_I(status.used, 4);
    CHECK_EQ_I(status.files, 1);
    CHECK_EQ_I(jim_modstore_read(ID, "tune", 0, back, sizeof back), 4);
    CHECK(back[0] == 'a' && back[3] == '0');
    CHECK_EQ_I(jim_modstore_read(ID, "tune", 2, back, 1), 1); /* a piece */
    CHECK(back[0] == '4');
    CHECK_EQ_I(jim_modstore_read(ID, "tune", 4, back, 8), 0); /* at its end */
    CHECK_EQ_I(jim_modstore_write(ID, "a second.txt", "hello", 5, &status), 0);
    CHECK_EQ_I(jim_modstore_write(ID, "tune", "a44", 3, &status), 0); /* replaced: not counted twice */
    CHECK_EQ_I(status.used, 8);
    CHECK_EQ_I(status.files, 2);
    jim_storage_entry e;
    CHECK_EQ_I(jim_modstore_list(ID, 0, &e, &status), 0);
    CHECK(jim_str_equal(e.name, "a second.txt"));
    CHECK_EQ_I(e.bytes, 5);
    CHECK_EQ_I(jim_modstore_list(ID, 1, &e, &status), 0);
    CHECK(jim_str_equal(e.name, "tune"));
    CHECK_EQ_I(jim_modstore_list(ID, 2, &e, &status), JIM_STORAGE_NO_FILE);
    CHECK_EQ_I(jim_modstore_remove(ID, "tune", &status), 0);
    CHECK_EQ_I(status.files, 1);
    CHECK_EQ_I(status.used, 5);
    CHECK_EQ_I(jim_modstore_remove(ID, "tune", &status), JIM_STORAGE_NO_FILE);
    CHECK_EQ_I(jim_modstore_write(ID, "empty", 0, 0, &status), 0); /* an empty file is a file */
    CHECK_EQ_I(status.files, 2);
    /* another module's folder is another folder */
    CHECK_EQ_I(jim_modstore_read("com.example.other", "a second.txt", 0, back, 8), JIM_STORAGE_NO_FILE);
    CHECK_EQ_I(jim_modstore_list("com.example.other", 0, &e, 0), JIM_STORAGE_NO_FILE);
}

/* Nothing a module passes as a name reaches a file outside its folder. */
static void names_that_would_escape_are_refused(void)
{
    fresh();
    status_fresh();
    put("system/privileged", "deadbeef test.gain\n", 19, 0);
    put("data/com.example.other/secret", "s", 1, 0);
    put("modules/test.gain.jmod", "JMOD", 4, 0);
    static const char *const bad[] = {
        "", ".", "..", "...", ".hidden", "../system/privileged", "../../system/privileged", "a/b", "/tune",
        "tune/", "a\\b", "..\\x", "../com.example.other/secret", "a/../../x", "TUNE", "t\xC3\xBCne", "tune\n", "a:b", "a*",
        "a?b", "tab\there", "0123456789012345678901234", /* 25 characters: one too many */
        "com.example.other/secret",
    };
    char back[32];
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        last_path[0] = 0;
        CHECK_EQ_I(jim_modstore_read(ID, bad[i], 0, back, sizeof back), JIM_STORAGE_BAD_NAME);
        CHECK_EQ_I(jim_modstore_write(ID, bad[i], "x", 1, &status), JIM_STORAGE_BAD_NAME);
        CHECK_EQ_I(jim_modstore_remove(ID, bad[i], &status), JIM_STORAGE_BAD_NAME);
        CHECK(last_path[0] == 0); /* the storage was never asked */
    }
    CHECK_EQ_I(jim_modstore_read(ID, 0, 0, back, sizeof back), JIM_STORAGE_BAD_NAME);
    CHECK_EQ_I(writes, 0);
    CHECK_EQ_I(removes, 0);
    CHECK(find_file("system/privileged") >= 0 && find_file("data/com.example.other/secret") >= 0);
    /* the longest name there is, in the folder of the longest id there is: still a path the store takes */
    static const char long_id[] = "com.example.aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
    CHECK_EQ_I(sizeof long_id - 1u, 64);
    CHECK_EQ_I(jim_modstore_write(long_id, "012345678901234567890123", "x", 1, 0), 0);
    CHECK(find_file("data/com.example.aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa/012345678901234567890123") >= 0);
    /* an id that could not be one folder's name: nothing at all (the loader's files never have one: mkjmod) */
    static const char *const bad_ids[] = { "", ".", "..", "../system", "a/b", ".hidden", "Com.Example", "a b",
                                           "com.example.aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa" };
    jim_storage_entry e;
    for (unsigned i = 0; i < sizeof bad_ids / sizeof bad_ids[0]; i++) {
        CHECK(!jim_modstore_id_ok(bad_ids[i]));
        CHECK_EQ_I(jim_modstore_write(bad_ids[i], "tune", "x", 1, &status), JIM_STORAGE_REFUSED);
        CHECK_EQ_I(jim_modstore_read(bad_ids[i], "privileged", 0, back, 8), JIM_STORAGE_REFUSED);
        CHECK_EQ_I(jim_modstore_list(bad_ids[i], 0, &e, &status), JIM_STORAGE_REFUSED);
        CHECK_EQ_I(jim_modstore_remove(bad_ids[i], "privileged", &status), JIM_STORAGE_REFUSED);
    }
    CHECK(!jim_modstore_id_ok(0));
    CHECK(jim_modstore_id_ok("test.gain") && jim_modstore_id_ok("a_b-c.9"));
    CHECK_EQ_I(writes, 1);
}

/* E276 (the owner, 2026-12-09): JimOS sets no limit on a file's size, the folder's or its count of files. What is
 * left is one request's bound on a read, and the store's own refusal. */
static void no_limit_but_the_store(void)
{
    fresh();
    status_fresh();
    CHECK_EQ_I(jim_modstore_write(ID, "big", block, BIG, &status), 0); /* larger than a file, or a folder, could be */
    CHECK_EQ_I(writes, 1);
    CHECK_EQ_I(status.used, BIG);
    CHECK_EQ_I(status.files, 1);
    CHECK_EQ_I(status.free_bytes, 123456u); /* the drive's, as the platform says */
    CHECK_EQ_I(jim_modstore_write(ID, "more", block, BIG, &status), 0);
    CHECK_EQ_I(status.used, 2u * BIG);
    /* a read is a piece at most: one request stays bounded */
    CHECK_EQ_I(jim_modstore_read(ID, "big", 0, block, BIG), (int32_t)JIM_STORAGE_READ_MAX);
    CHECK_EQ_I(jim_modstore_read(ID, "big", BIG - 10u, block, BIG), 10);
    /* files the owner put there are counted too, whatever their names; folders aren't, nor listed or removed */
    put("data/com.example.notes/Owner's Notes.TXT", 0, 100, 0);
    put("data/com.example.notes/sub", 0, 0, 1);
    CHECK_EQ_I(jim_modstore_write(ID, "other", block, 1, &status), 0);
    CHECK_EQ_I(status.used, 2u * BIG + 101u);
    CHECK_EQ_I(jim_modstore_remove(ID, "sub", &status), JIM_STORAGE_NO_FILE);
    jim_storage_entry e;
    CHECK_EQ_I(jim_modstore_list(ID, 0, &e, &status), 0);
    CHECK(jim_str_equal(e.name, "big"));
    CHECK_EQ_I(jim_modstore_list(ID, 1, &e, &status), 0);
    CHECK(jim_str_equal(e.name, "more"));
    CHECK_EQ_I(jim_modstore_list(ID, 2, &e, &status), 0);
    CHECK(jim_str_equal(e.name, "other"));
    CHECK_EQ_I(jim_modstore_list(ID, 3, &e, &status), JIM_STORAGE_NO_FILE);
    CHECK_EQ_I(status.files, 4);
    /* as many files as the store keeps (the test's own keeps a few dozen): more than the 32 a folder could hold */
    fresh();
    status_fresh();
    char name[8] = "f00";
    for (unsigned i = 0; i < 40u; i++) {
        name[1] = (char)('0' + i / 10u);
        name[2] = (char)('0' + i % 10u);
        CHECK_EQ_I(jim_modstore_write(ID, name, "x", 1, &status), 0);
    }
    CHECK_EQ_I(status.files, 40);
    /* the store's refusal (no room) is the one answer left for a write that doesn't fit */
    hal_full = 1;
    CHECK_EQ_I(jim_modstore_write(ID, "one-more", block, BIG, &status), JIM_STORAGE_FAILED);
    hal_full = 0;
}

static void failures_are_codes(void)
{
    fresh();
    status_fresh();
    char back[8];
    jim_storage_entry e;
    hal_ready = 0; /* mounting */
    CHECK_EQ_I(jim_modstore_write(ID, "tune", "x", 1, &status), JIM_STORAGE_NOT_READY);
    CHECK_EQ_I(jim_modstore_read(ID, "tune", 0, back, 8), JIM_STORAGE_NOT_READY);
    CHECK_EQ_I(jim_modstore_list(ID, 0, &e, &status), JIM_STORAGE_NOT_READY);
    CHECK_EQ_I(jim_modstore_remove(ID, "tune", &status), JIM_STORAGE_NOT_READY);
    hal_ready = 1;
    hal_disk = JIM_DISK_MODE_ON; /* a computer has the files */
    CHECK_EQ_I(jim_modstore_write(ID, "tune", "x", 1, &status), JIM_STORAGE_NOT_READY);
    CHECK_EQ_I(jim_modstore_read(ID, "tune", 0, back, 8), JIM_STORAGE_NOT_READY);
    hal_disk = JIM_DISK_MODE_OFF;
    hal_none = 1; /* no storage on this platform */
    CHECK_EQ_I(jim_modstore_write(ID, "tune", "x", 1, &status), JIM_STORAGE_FAILED);
    hal_none = 0;
    CHECK_EQ_I(writes, 0);
    hal_full = 1; /* the drive has no room */
    CHECK_EQ_I(jim_modstore_write(ID, "tune", "x", 1, &status), JIM_STORAGE_FAILED);
    hal_full = 0;
    CHECK_EQ_I(jim_modstore_write(ID, "tune", 0, 4, &status), JIM_STORAGE_REFUSED); /* bytes from nowhere */
    CHECK_EQ_I(jim_modstore_read(ID, "tune", 0, 0, 4), JIM_STORAGE_REFUSED);
    CHECK_EQ_I(jim_modstore_list(ID, 0, 0, &status), JIM_STORAGE_REFUSED);
}

/* Issue #78: a file written as it grows, in the folder's own place; one at a time; dropped, nothing written */
static void a_file_grows(void)
{
    fresh();
    status_fresh();
    CHECK_EQ_I(jim_modstore_append(block, 10), JIM_STORAGE_REFUSED); /* none open */
    CHECK_EQ_I(jim_modstore_open(ID, "../x", 44), JIM_STORAGE_BAD_NAME);
    CHECK_EQ_I(jim_modstore_open(ID, "track1.wav", JIM_STORAGE_HEAD_MAX + 1u), JIM_STORAGE_REFUSED);
    CHECK_EQ_I(jim_modstore_open(ID, "track1.wav", 44), 0);
    CHECK(jim_str_equal(stream.path, "data/com.example.notes/track1.wav"));
    CHECK_EQ_I(jim_modstore_head_bytes(), 44);
    CHECK_EQ_I(jim_modstore_open(ID, "track2.wav", 44), JIM_STORAGE_BUSY);
    for (uint32_t i = 0; i < 9000u; i++) {
        block[i] = (uint8_t)i;
    }
    CHECK_EQ_I(jim_modstore_append(block, 9000), JIM_STORAGE_READ_MAX); /* bounded; the platform's parts taken */
    CHECK_EQ_I(stream.bytes, JIM_STORAGE_READ_MAX);
    CHECK_EQ_I(jim_modstore_close(ID, block, &status), 1); /* not done yet */
    CHECK_EQ_I(find_file("data/com.example.notes/track1.wav"), -1);
    CHECK_EQ_I(jim_modstore_close(ID, block, &status), 0);
    CHECK(find_file("data/com.example.notes/track1.wav") >= 0);
    CHECK_EQ_I(jim_modstore_head_bytes(), 0);
    CHECK_EQ_I(jim_modstore_close(ID, block, &status), JIM_STORAGE_REFUSED); /* none open */
    /* dropped: nothing written */
    CHECK_EQ_I(jim_modstore_open(ID, "track2.wav", 44), 0);
    CHECK_EQ_I(jim_modstore_close(ID, 0, &status), 0);
    CHECK_EQ_I(stream.aborts, 1);
    CHECK_EQ_I(find_file("data/com.example.notes/track2.wav"), -1);
    /* another file streaming (the album's, a push): busy; and not with a computer holding the files */
    stream.open = 1;
    CHECK_EQ_I(jim_modstore_open(ID, "track2.wav", 44), JIM_STORAGE_BUSY);
    stream.open = 0;
    hal_disk = JIM_DISK_MODE_ON;
    CHECK_EQ_I(jim_modstore_open(ID, "track2.wav", 44), JIM_STORAGE_NOT_READY);
    hal_disk = JIM_DISK_MODE_OFF;
    CHECK_EQ_I(jim_modstore_open(ID, "track2.wav", 44), 0);
    jim_modstore_drop();
    CHECK_EQ_I(stream.aborts, 2);
    CHECK_EQ_I(jim_modstore_append(block, 10), JIM_STORAGE_REFUSED);
}

int main(void)
{
    RUN(a_file_written_read_listed_and_removed);
    RUN_HOST(names_that_would_escape_are_refused);
    RUN_HOST(no_limit_but_the_store);
    RUN_HOST(failures_are_codes);
    RUN_HOST(a_file_grows);
    return test_summary();
}
