/* The song on the storage (core/os/src/song.c; E302; docs/further-reading/plans/tape.md, "The six-minute tape: the design") over the
 * unit's storage (platform/op1/src/store_nand.c, yaffs_fs.c) on a NAND in memory (support/nand_ram.c): chunks and the
 * table kept, read back after a restart, in steps of a few KB; what the storage hasn't reads as silence; the chunks a
 * table drops are removed after it; a power cut at every flash operation of a new table leaves the old song or the
 * new, whole; a full storage, a slow one (its queue full) and a failing one (a chunk unreadable, a queue that never
 * drains) are answered, never waited for; whose requests are refused; and the other files' listings aren't disturbed.
 * Host only. */
#include <string.h>

#include "../core/os/src/song.h"

#include "jim/hal.h"
#include "store_nand.h"
#include "support/nand_ram.h"
#include "support/test.h"

#define HELD 96u
#define CB 40000u /* a chunk here */
#define TABLE_AT (512u << 10)
#define USED_AT (600u << 10)
#define USED_BYTES (JIM_SONG_CHUNKS / 8u)

static uint8_t nand_mem[HELD * 64u * NAND_RAM_PAGE];
static uint8_t index_mem[1536u << 10];
static uint8_t queue_mem[256u << 10];
static uint8_t memory[1u << 20], want[1u << 20];
static nand_ram nand;
static uint32_t now;

void jim_hal_log(jim_log_level level, const char *module, const char *text)
{
    (void)level;
    (void)module;
    (void)text;
}

static int disk_state = JIM_DISK_MODE_OFF;
void jim_hal_disk_info(jim_disk_info *out)
{
    memset(out, 0, sizeof *out);
    out->state = disk_state;
}

static void pattern(uint8_t *to, uint32_t bytes, uint32_t seed)
{
    uint32_t x = seed * 2654435761u + 1u;
    for (uint32_t i = 0; i < bytes; i++) {
        x = x * 1664525u + 1013904223u;
        to[i] = (uint8_t)(x >> 24);
    }
}

/* The unit's storage (new, or as the NAND is) mounted, and the song read from it: as after a power-on. */
static void boot(int fresh)
{
    if (fresh) {
        nand_ram_init(&nand, nand_mem, HELD);
    }
    CHECK_EQ_I(jim_op1_store_begin(nand_ram_flash(&nand), index_mem, sizeof index_mem, queue_mem, sizeof queue_mem), 0);
    jim_song_step(now);
    CHECK(!jim_service_song.ready); /* mounting */
    CHECK_EQ_I(jim_song_ask(JIM_SONG_TABLE, 0, 0, 100, 0), -1); /* and nothing is taken */
    for (int i = 0; i < 100000 && jim_op1_store_fs()->state == JIM_FS_MOUNTING; i++) {
        jim_op1_store_tick();
    }
    CHECK_EQ_I(jim_op1_store_fs()->state, JIM_FS_READY);
    jim_song_memory(memory, sizeof memory);
    for (int i = 0; i < 100000 && !jim_service_song.ready; i++) {
        jim_song_step(now += 8u);
    }
    CHECK(jim_service_song.ready);
}

/* Main-loop passes (the song's step, then the storage's) until everything asked is done and written, or the power is
 * cut: the passes. */
static uint32_t settle(void)
{
    uint32_t n = 0;
    for (; n < 2000000u && !nand.cut &&
           (jim_service_song.done != jim_service_song.asked || jim_song_busy() || !jim_fs_idle(jim_op1_store_fs()));
         n++) {
        jim_song_step(now += 8u);
        jim_op1_store_tick();
    }
    return n;
}

static int32_t result_of(uint32_t n)
{
    CHECK(jim_service_song.done > n && jim_service_song.done - n <= JIM_SONG_RESULTS);
    return jim_service_song.result[n % JIM_SONG_RESULTS];
}

static void used_set(const uint32_t *chunks, unsigned count)
{
    memset(memory + USED_AT, 0, USED_BYTES);
    for (unsigned i = 0; i < count; i++) {
        memory[USED_AT + (chunks[i] >> 3)] |= (uint8_t)(1u << (chunks[i] & 7u));
    }
}

/* Chunk `chunk` kept from a pattern: the request's number. */
static uint32_t keep(uint32_t chunk, uint32_t at, uint32_t bytes, uint32_t seed)
{
    const uint32_t n = jim_service_song.asked;
    pattern(memory + at, bytes, seed);
    CHECK_EQ_I(jim_song_ask(JIM_SONG_KEEP, chunk, at, bytes, 0), 0);
    CHECK_EQ_I(jim_service_song.asked, n + 1u);
    return n;
}

/* Chunk `chunk` fetched: 1 if its first `bytes` are the pattern, and the rest of `room` zeros. */
static int fetched(uint32_t chunk, uint32_t room, uint32_t bytes, uint32_t seed)
{
    const uint32_t n = jim_service_song.asked;
    memset(memory, 0xA5, room + 16u);
    CHECK_EQ_I(jim_song_ask(JIM_SONG_FETCH, chunk, 0, room, 0), 0);
    settle();
    pattern(want, bytes, seed);
    memset(want + bytes, 0, room - bytes);
    memset(want + room, 0xA5, 16);
    return result_of(n) == (int32_t)bytes && memcmp(memory, want, room + 16u) == 0;
}

static int32_t table_read(uint32_t max)
{
    const uint32_t n = jim_service_song.asked;
    memset(memory + TABLE_AT, 0xA5, max);
    CHECK_EQ_I(jim_song_ask(JIM_SONG_TABLE, 0, TABLE_AT, max, 0), 0);
    settle();
    return result_of(n);
}

static int table_is(uint32_t bytes, uint32_t seed)
{
    const int32_t n = table_read(4096);
    pattern(want, bytes, seed);
    return n == (int32_t)bytes && memcmp(memory + TABLE_AT, want, bytes) == 0;
}

static uint32_t commit(uint32_t bytes, uint32_t seed, const uint32_t *chunks, unsigned count)
{
    const uint32_t n = jim_service_song.asked;
    pattern(memory + TABLE_AT, bytes, seed);
    used_set(chunks, count);
    CHECK_EQ_I(jim_song_ask(JIM_SONG_COMMIT, 0, TABLE_AT, bytes, USED_AT), 0);
    return n;
}

static int file_there(const char *path)
{
    uint8_t b;
    return jim_hal_store_read(path, 0, &b, 1) >= 0;
}

/* Chunks and a table kept, there after a restart; what isn't there is silence. */
static void test_kept(void)
{
    boot(1);
    CHECK_EQ_I(jim_service_song.table_bytes, 0);
    CHECK_EQ_I(jim_service_song.chunks, JIM_SONG_CHUNKS);
    CHECK(jim_service_song.room_kb > 4000u);
    CHECK(fetched(7, CB, 0, 0)); /* no song yet: zeros, answered 0 */
    CHECK_EQ_I(table_read(4096), 0);
    const uint32_t a = keep(0, 0, CB, 10), b = keep(1, CB, CB, 11), c = keep(300, 2u * CB, CB / 2u, 12);
    static const uint32_t all[] = { 0, 1, 300 };
    const uint32_t t = commit(500, 20, all, 3);
    settle();
    CHECK_EQ_I(result_of(a), CB);
    CHECK_EQ_I(result_of(b), CB);
    CHECK_EQ_I(result_of(c), CB / 2u);
    CHECK_EQ_I(result_of(t), 500);
    CHECK_EQ_I(jim_service_song.table_bytes, 500);
    CHECK(file_there("tape/table") && file_there("tape/00/0000") && file_there("tape/00/0001") &&
          file_there("tape/01/012c"));
    for (int restart = 0; restart < 2; restart++) {
        CHECK(fetched(0, CB, CB, 10));
        CHECK(fetched(1, CB, CB, 11));
        CHECK(fetched(300, CB, CB / 2u, 12)); /* shorter than asked: the rest zeros */
        CHECK(fetched(1, 1000, 1000, 11));    /* less than it has */
        CHECK(fetched(2, CB, 0, 0));
        CHECK(table_is(500, 20));
        CHECK_EQ_I(table_read(100), 100); /* at most what was asked */
        boot(0);
        CHECK_EQ_I(jim_service_song.table_bytes, 500);
    }
    CHECK_EQ_I(nand.violations, 0);
}

/* A step moves 8 KB (32 KB when urgent), a write or a removal is one call: the main loop is never held for a chunk. */
static void test_steps(void)
{
    boot(1);
    (void)keep(3, 0, 131328, 30);
    settle();
    memset(memory, 0xA5, 131328);
    CHECK_EQ_I(jim_song_ask(JIM_SONG_FETCH, 3, 0, 131328, 0), 0);
    uint32_t steps = 0;
    for (; jim_service_song.done != jim_service_song.asked && steps < 100u; steps++) {
        jim_song_step(now += 8u);
        const uint32_t there = (steps + 1u) * 8192u < 131328u ? (steps + 1u) * 8192u : 131328u;
        CHECK(there == 131328u || (memory[there - 1u] != 0xA5 || memory[there - 2u] != 0xA5)); /* read so far */
        CHECK(there == 131328u || (memory[there] == 0xA5 && memory[there + 1u] == 0xA5));     /* and no further */
    }
    CHECK_EQ_I(steps, 17); /* 16 of 8 KB, and the last 256 bytes */
    pattern(want, 131328, 30);
    CHECK(memcmp(memory, want, 131328) == 0);
    CHECK_EQ_I(jim_song_ask(JIM_SONG_FETCH, 3, 0, 131328, 1), 0);
    for (steps = 0; jim_service_song.done != jim_service_song.asked && steps < 100u; steps++) {
        jim_song_step(now += 8u);
    }
    CHECK_EQ_I(steps, 5);
    CHECK(memcmp(memory, want, 131328) == 0);

    /* E306: a write is handed to the store 8 KB a pass too. While its parts come, the store's ticks write nothing of
     * it (nor what is asked after it), the old file is the one read; after the last, the new one, and the chip holds
     * the same pages as when it was one call. */
    settle();
    const uint32_t programs = nand.programs;
    const uint32_t n = keep(3, 0, 131328, 31);
    for (steps = 0; jim_service_song.done == n && steps < 100u; steps++) {
        jim_song_step(now += 8u);
        if (!steps) { /* asked after the chunk's first part: written after it */
            CHECK_EQ_I(jim_hal_store_write("samples/after.raw", "xyz", 3, 0, 0), 0);
        }
        jim_op1_store_tick();
        uint8_t b[4];
        if (jim_service_song.done == n) {
            CHECK_EQ_I(nand.programs, programs);
            CHECK_EQ_I(jim_hal_store_read("tape/00/0003", 0, b, 4), 4);
            pattern(want, 4, 30);
            CHECK(memcmp(b, want, 4) == 0); /* the old one */
        }
    }
    CHECK_EQ_I(steps, 17);
    CHECK_EQ_I(result_of(n), 131328);
    settle();
    CHECK(nand.programs > programs);
    CHECK(fetched(3, 131328, 131328, 31));
    CHECK(file_there("samples/after.raw"));

    /* dropped half handed over (a computer took the files, the multitrack went): nothing of it, the old file stays */
    const uint32_t m = keep(3, 0, 131328, 32);
    for (int i = 0; i < 5; i++) {
        jim_song_step(now += 8u);
        jim_op1_store_tick();
    }
    jim_song_reset();
    CHECK_EQ_I(result_of(m), -1);
    CHECK(!jim_song_busy());
    settle();
    CHECK(jim_fs_idle(jim_op1_store_fs()));
    CHECK(fetched(3, 131328, 131328, 31));
    CHECK_EQ_I(nand.violations, 0);
}

/* A new table drops a chunk: removed after it, and a chunk kept after the table was asked stays. The other files'
 * listings see none of it (the count of changes less the song's own stays). */
static void test_dropped(void)
{
    boot(1);
    CHECK_EQ_I(jim_hal_store_write("samples/a.wav", "abc", 3, 0, 0), 0);
    jim_storage_info info;
    CHECK_EQ_I(jim_hal_storage_info(&info), 0);
    const uint32_t others = info.changes - jim_song_own_changes();
    (void)keep(0, 0, CB, 10);
    (void)keep(1, CB, CB, 11);
    (void)keep(600, 2u * CB, CB, 12);
    static const uint32_t all[] = { 0, 1, 600 }, fewer[] = { 0 };
    (void)commit(100, 20, all, 3);
    settle();
    CHECK(file_there("tape/00/0001") && file_there("tape/02/0258"));
    (void)commit(120, 21, fewer, 1);
    (void)keep(9, 3u * CB, CB, 13); /* not in that table: the next one's */
    settle();
    CHECK(file_there("tape/00/0000") && file_there("tape/00/0009"));
    CHECK(!file_there("tape/00/0001") && !file_there("tape/02/0258"));
    CHECK(fetched(1, CB, 0, 0));
    CHECK(fetched(9, CB, CB, 13));
    CHECK(table_is(120, 21));
    CHECK_EQ_I(jim_hal_storage_info(&info), 0);
    CHECK_EQ_I(info.changes - jim_song_own_changes(), others);
    CHECK_EQ_I(jim_hal_store_write("samples/b.wav", "abc", 3, 0, 0), 0); /* someone else's is still seen */
    CHECK_EQ_I(jim_hal_storage_info(&info), 0);
    CHECK(info.changes - jim_song_own_changes() != others);
    boot(0); /* after a restart the same: the dropped ones gone, chunk 9 there (no table names it: the next drops it) */
    CHECK(!file_there("tape/00/0001") && file_there("tape/00/0009"));
    (void)commit(120, 21, fewer, 1);
    settle();
    CHECK(!file_there("tape/00/0009") && file_there("tape/00/0000"));
    CHECK_EQ_I(nand.violations, 0);
}

/* The power cut at every flash operation of: a new chunk, a chunk kept again longer, a table that names them and
 * drops another, and that one's removal. After each, a restart: the old table with all its chunks as they were, or
 * the new with all of its. */
static void test_power_cut(void)
{
    static uint8_t base[sizeof nand_mem];
    boot(1);
    (void)keep(0, 0, CB, 10);
    (void)keep(1, CB, CB, 11);
    (void)keep(300, 2u * CB, CB / 2u, 12);
    static const uint32_t old_set[] = { 0, 1, 300 }, new_set[] = { 0, 300, 5 };
    (void)commit(500, 20, old_set, 3);
    settle();
    memcpy(base, nand_mem, sizeof base);
    uint32_t cuts = 0, olds = 0, news = 0;
    for (long cut = 0;; cut++) {
        memcpy(nand_mem, base, sizeof base);
        nand.cut = 0;
        nand.cut_after = -1;
        boot(0);
        nand.cut_after = cut;
        (void)keep(5, 0, CB, 13);
        (void)keep(300, CB, CB, 12); /* the same sound, more of it (a pool only grows) */
        (void)commit(700, 21, new_set, 3);
        settle();
        const int whole = !nand.cut;
        nand.cut = 0;
        nand.cut_after = -1;
        boot(0);
        CHECK(fetched(0, CB, CB, 10));
        if (jim_service_song.table_bytes == 500) {
            CHECK(table_is(500, 20));
            CHECK(fetched(1, CB, CB, 11));
            /* chunk 300: the old half, or already the longer one, whose first half is the same */
            memset(memory, 0, CB);
            CHECK_EQ_I(jim_song_ask(JIM_SONG_FETCH, 300, 0, CB / 2u, 0), 0);
            settle();
            pattern(want, CB / 2u, 12);
            CHECK(memcmp(memory, want, CB / 2u) == 0);
            olds++;
        } else {
            CHECK(table_is(700, 21));
            CHECK(fetched(5, CB, CB, 13));
            CHECK(fetched(300, CB, CB, 12));
            news++;
        }
        if (whole) {
            CHECK_EQ_I(jim_service_song.table_bytes, 700);
            CHECK(!file_there("tape/00/0001"));
            break;
        }
        cuts++;
        if (cut > 5000) {
            CHECK(0);
            break;
        }
    }
    CHECK(cuts > 20u && olds > 10u && news > 1u);
    test_print("    cuts: ");
    test_print_int(cuts);
    test_print(", the old song after ");
    test_print_int(olds);
    test_print(", the new after ");
    test_print_int(news);
    test_print("\n");
    CHECK_EQ_I(nand.violations, 0);
}

/* A full storage: the chunk is refused at once (not waited for), and the song there stays whole. */
static void test_full(void)
{
    static uint8_t filler[200000];
    boot(1);
    (void)keep(0, 0, CB, 10);
    static const uint32_t one[] = { 0 };
    (void)commit(100, 20, one, 1);
    settle();
    char name[16] = "fill/00";
    for (unsigned i = 0; i < 99u; i++) {
        name[5] = (char)('0' + i / 10u);
        name[6] = (char)('0' + i % 10u);
        int ok = 0;
        for (int tries = 0; tries < 4000 && !ok; tries++) { /* (its queue takes one at a time) */
            ok = jim_hal_store_write(name, filler, sizeof filler, 0, 0) == 0;
            jim_op1_store_tick();
        }
        if (!ok) {
            break;
        }
    }
    settle();
    name[3] = 'k'; /* and the rest in small files, until the storage takes no more */
    for (unsigned i = 0; i < 99u; i++) {
        name[5] = (char)('0' + i / 10u);
        name[6] = (char)('0' + i % 10u);
        if (jim_hal_store_write(name, filler, 20000, 0, 0) != 0) {
            break;
        }
        settle();
    }
    jim_song_step(now += 8u);
    CHECK(jim_service_song.room_kb < 300u);
    const uint32_t n = keep(1, CB, 131328, 11);
    uint32_t steps = 0;
    for (; jim_service_song.done != jim_service_song.asked && steps < 1000u; steps++) {
        jim_song_step(now += 8u);
        jim_op1_store_tick();
    }
    CHECK(steps <= 2u);
    CHECK_EQ_I(result_of(n), -1);
    CHECK(fetched(0, CB, CB, 10));
    CHECK(table_is(100, 20));
    CHECK(!file_there("tape/00/0001"));
    boot(0);
    CHECK(fetched(0, CB, CB, 10));
    CHECK(table_is(100, 20));
    CHECK_EQ_I(nand.violations, 0);
}

/* A slow storage: its queue (256 KB here) takes two chunks of 100 KB; the third waits for it, a pass at a time, and
 * is kept when there is room. One that never drains: answered -1 after three seconds, and the next request goes on.
 * E306: a chunk is handed to the store 8 KB a pass, 13 passes for 100,000 bytes. */
static void test_slow_and_stuck(void)
{
    boot(1);
    const uint32_t a = keep(0, 0, 100000, 10), b = keep(1, 100000, 100000, 11), c = keep(2, 200000, 100000, 12);
    for (int i = 0; i < 12; i++) {
        jim_song_step(now += 8u);
    }
    CHECK_EQ_I(jim_service_song.done, a);
    jim_song_step(now += 8u);
    CHECK_EQ_I(jim_service_song.done, a + 1u);
    for (int i = 0; i < 13; i++) {
        jim_song_step(now += 8u);
    }
    CHECK_EQ_I(jim_service_song.done, b + 1u);
    for (int i = 0; i < 5; i++) {
        jim_song_step(now += 8u); /* the storage's queue is full: asked again each pass */
    }
    CHECK_EQ_I(jim_service_song.done, b + 1u);
    const uint32_t passes = settle();
    CHECK(passes > 10u);
    CHECK_EQ_I(result_of(a), 100000);
    CHECK_EQ_I(result_of(c), 100000);
    CHECK(fetched(2, 100000, 100000, 12));
    /* stuck: the storage's step never runs */
    const uint32_t d = keep(3, 0, 100000, 13), e = keep(4, 100000, 100000, 14), f = keep(5, 200000, 100000, 15);
    const uint32_t g = jim_service_song.asked;
    CHECK_EQ_I(jim_song_ask(JIM_SONG_FETCH, 0, 300000, 100000, 1), 0);
    const uint32_t t0 = now;
    while (jim_service_song.done != jim_service_song.asked && now - t0 < 10000u) {
        jim_song_step(now += 8u);
    }
    CHECK(now - t0 >= 3000u + 26u * 8u && now - t0 < 3200u + 26u * 8u); /* (d and e: 13 passes each) */
    CHECK_EQ_I(result_of(d), 100000);
    CHECK_EQ_I(result_of(e), 100000);
    CHECK_EQ_I(result_of(f), -1);
    CHECK_EQ_I(result_of(g), 100000); /* the fetch behind it was carried out */
    pattern(want, 100000, 10);
    CHECK(memcmp(memory + 300000, want, 100000) == 0);
    settle();
    CHECK_EQ_I(nand.violations, 0);
}

/* A chunk the chip can't give back (two bits wrong in a page: more than its ECC corrects): answered -1 and silence,
 * never wrong sound; the others still read. */
static void test_unreadable(void)
{
    boot(1);
    (void)keep(0, 0, CB, 10);
    (void)keep(1, CB, CB, 11);
    settle();
    pattern(want, CB, 11);
    unsigned found = 0;
    for (uint32_t block = 132; block < 132u + HELD; block++) {
        for (uint32_t page = 0; page < 64u; page++) {
            uint8_t *p = nand_ram_page(&nand, block, page);
            if (p && memcmp(p, want + 4096, 64) == 0) { /* chunk 1's third page */
                p[10] ^= 0x11;
                p[300] ^= 0x03;
                found++;
            }
        }
    }
    CHECK_EQ_I(found, 1);
    boot(0);
    const uint32_t n = jim_service_song.asked;
    memset(memory, 0xA5, CB);
    CHECK_EQ_I(jim_song_ask(JIM_SONG_FETCH, 1, 0, CB, 0), 0);
    settle();
    CHECK_EQ_I(result_of(n), -1);
    for (uint32_t i = 0; i < CB; i++) { /* (the step that failed read nothing: its 8 KB are silence too) */
        if (memory[i]) {
            CHECK(0);
            break;
        }
    }
    CHECK(fetched(0, CB, CB, 10));
}

/* What is refused: more than sixteen waiting, a place outside the memory, a number out of range; and what a
 * multitrack taken away, or the files given to a computer, leaves: every waiting request answered -1. */
static void test_refused(void)
{
    boot(1);
    CHECK_EQ_I(jim_song_ask(JIM_SONG_FETCH, JIM_SONG_CHUNKS, 0, 100, 0), -1);
    CHECK_EQ_I(jim_song_ask(JIM_SONG_FETCH, 0, sizeof memory - 99u, 100, 0), -1);
    CHECK_EQ_I(jim_song_ask(JIM_SONG_FETCH, 0, 0xFFFFFFF0u, 100, 0), -1);
    CHECK_EQ_I(jim_song_ask(JIM_SONG_FETCH, 0, 16, 0xFFFFFFF0u, 0), -1);
    CHECK_EQ_I(jim_song_ask(JIM_SONG_KEEP, 0, 0, JIM_SONG_CHUNK_MAX + 1u, 0), -1);
    CHECK_EQ_I(jim_song_ask(JIM_SONG_COMMIT, 0, 0, JIM_SONG_TABLE_MAX + 1u, USED_AT), -1);
    CHECK_EQ_I(jim_song_ask(JIM_SONG_COMMIT, 0, 0, 100, sizeof memory - USED_BYTES + 1u), -1);
    CHECK_EQ_I(jim_song_ask(0, 0, 0, 100, 0), -1);
    CHECK_EQ_I(jim_song_ask(JIM_SONG_TABLE + 1u, 0, 0, 100, 0), -1);
    CHECK_EQ_I(jim_service_song.asked, jim_service_song.done);
    const uint32_t first = jim_service_song.asked;
    for (unsigned i = 0; i < JIM_SONG_QUEUE; i++) {
        CHECK_EQ_I(jim_song_ask(JIM_SONG_FETCH, i, 0, 100, 0), 0);
    }
    CHECK_EQ_I(jim_song_ask(JIM_SONG_FETCH, 99, 0, 100, 0), -1);
    CHECK_EQ_I(jim_service_song.asked, first + JIM_SONG_QUEUE);
    CHECK(jim_song_busy());
    jim_song_reset(); /* the multitrack was taken away */
    CHECK_EQ_I(jim_service_song.done, first + JIM_SONG_QUEUE);
    CHECK_EQ_I(result_of(first + JIM_SONG_QUEUE - 1u), -1);
    CHECK(!jim_song_busy());
    memset(memory, 0xA5, 100);
    jim_song_step(now += 8u);
    CHECK_EQ_I(memory[0], 0xA5); /* and nothing was written to its memory */
    /* another memory (a multitrack put with its own): the same */
    CHECK_EQ_I(jim_song_ask(JIM_SONG_FETCH, 0, 0, 100, 0), 0);
    jim_song_memory(memory + 4096, sizeof memory - 4096u);
    CHECK_EQ_I(jim_service_song.done, jim_service_song.asked);
    CHECK_EQ_I(jim_song_ask(JIM_SONG_FETCH, 0, sizeof memory - 4196u, 100, 0), 0);
    CHECK_EQ_I(jim_song_ask(JIM_SONG_FETCH, 0, sizeof memory - 4195u, 100, 0), -1);
    jim_song_memory(memory, sizeof memory);
    /* disk mode: not ready while a computer has the files, read again after */
    (void)keep(0, 0, CB, 10);
    settle();
    CHECK_EQ_I(jim_song_ask(JIM_SONG_FETCH, 0, 0, 100, 0), 0);
    disk_state = JIM_DISK_MODE_ON;
    jim_song_step(now += 8u);
    CHECK(!jim_service_song.ready);
    CHECK_EQ_I(jim_service_song.done, jim_service_song.asked);
    CHECK_EQ_I(jim_song_ask(JIM_SONG_FETCH, 0, 0, 100, 0), -1);
    disk_state = JIM_DISK_MODE_OFF;
    for (int i = 0; i < 100000 && !jim_service_song.ready; i++) {
        jim_song_step(now += 8u);
    }
    CHECK(jim_service_song.ready);
    CHECK(fetched(0, CB, CB, 10));
}

/* E305: chunks dropped while the store's queue is full (a table and big chunks just written, as on the unit): their
 * removals are refused for a while, and tried again until they are taken: none is left on the storage. */
static void test_dropped_while_busy(void)
{
    boot(1);
    (void)keep(0, 0, CB, 10);
    (void)keep(1, CB, CB, 11);
    (void)keep(2, 2u * CB, CB, 12);
    static const uint32_t all[] = { 0, 1, 2 }, last[] = { 3 };
    (void)commit(100, 20, all, 3);
    settle();
    CHECK(file_there("tape/00/0000") && file_there("tape/00/0001") && file_there("tape/00/0002"));
    (void)keep(3, 0, 200000, 13); /* the queue's worth */
    (void)commit(120, 21, last, 1);
    settle();
    static const uint32_t none[] = { 0 };
    (void)keep(4, 0, CB, 14); /* kept, and dropped by a table before the store has written it */
    (void)commit(140, 22, none, 0);
    settle();
    CHECK(!file_there("tape/00/0004"));
    CHECK(!file_there("tape/00/0003"));
    CHECK(!file_there("tape/00/0000"));
    CHECK(!file_there("tape/00/0001"));
    CHECK(!file_there("tape/00/0002"));
    CHECK(table_is(140, 22));
    CHECK_EQ_I(nand.violations, 0);
}

int main(void)
{
    RUN(test_kept);
    RUN(test_steps);
    RUN(test_dropped);
    RUN(test_power_cut);
    RUN(test_full);
    RUN(test_slow_and_stuck);
    RUN(test_unreadable);
    RUN(test_refused);
    RUN(test_dropped_while_busy);
    return test_summary();
}
