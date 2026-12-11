/*
 * The song on the storage (song.h; E302; docs/plans/tape.md, "The six-minute tape: the design").
 *
 * Files: tape/NN/CCCC, chunk number CCCC in hex (four digits) in the folder of its high byte NN (two digits), so no
 * folder has more than 256 names; and tape/table. Each written whole through the store (jim/hal.h: afterwards the
 * old file or the new, never half), which carries its writes out in the order asked. So the order here is the song's
 * safety: a table is asked for after the chunks it names, and the chunks it no longer names are removed after it. A
 * power cut leaves the last table that reached the chip, with every chunk it names.
 *
 * What is measured (E301, the unit, a screen animating and a note held): a read of 8 KB takes 1.4 ms and of 32 KB
 * 5.2 ms, a 128 KB write 5.7 ms in its call (a copy into the store's queue: the chip is written a page a pass after
 * it), and 8.9 ms beside a recording (E305), which with a frame's drawing in the same pass was 22 to 26 ms, about a
 * panel refresh. So a step is one read of 8 KB (32 KB when urgent), or a part of a write handed to the store (E306: the
 * unit's 8 KB, half a millisecond; the store writes none of the file until it has all of it, so what reaches the chip
 * and in what order is as before), or one removal: the main loop is never held longer than that.
 */
#include "song.h"

#include "jim/gfx.h"
#include "jim/hal.h"

#if defined(__bfin__)
#define MAIN_LOOP_DATA __attribute__((section(".sdram"))) /* the main loop's: SDRAM, zeroed */
#else
#define MAIN_LOOP_DATA
#endif

#define STEP 8192u
#define STEP_URGENT 32768u
#define GIVE_UP_MS 3000u /* a write refused with room to spare (the store's queue full) is tried again this long */
#define MARGIN (256u * 1024u) /* free space a write leaves */
#define SCAN_STEP 32u         /* names a pass while the folder is read */
#define SWEEP_BYTES 256u      /* of the bitmaps a pass while dropped chunks are looked for */
#define BITS (JIM_SONG_CHUNKS / 8u)
#define FOLDERS (JIM_SONG_CHUNKS / 256u)

typedef struct {
    uint8_t op, urgent, tried;
    uint8_t open; /* a write: the store has taken it, and has `moved` of its bytes (E306) */
    uint32_t chunk, at, bytes, extra;
    uint32_t moved; /* a read: bytes there so far; a write: bytes handed to the store */
    uint32_t since; /* when it was first refused, or answered "not now" */
} req_t;

jim_tracks_song jim_service_song MAIN_LOOP_DATA;

static struct {
    uint8_t *memory;
    uint32_t memory_bytes;
    req_t q[JIM_SONG_QUEUE];
    uint32_t head, count;
    uint8_t stored[BITS]; /* a chunk's file is there (or queued in the store) */
    uint8_t used[BITS];   /* the last table's chunks, and every one kept since */
    uint8_t scanned, sweeping, was_ready;
    int32_t scan_folder; /* -1: tape/ itself */
    uint32_t scan_at;
    uint32_t sweep_at;
    uint32_t sweep_tries; /* E305: the passes the removal at sweep_at has been refused */
    uint32_t own;
} song MAIN_LOOP_DATA;

JIM_COLD static void hex(char *to, uint32_t v, unsigned digits)
{
    for (unsigned i = 0; i < digits; i++) {
        const uint32_t d = (v >> (4u * (digits - 1u - i))) & 15u;
        to[i] = (char)(d < 10u ? '0' + d : 'a' + d - 10u);
    }
}

/* "tape/NN/CCCC" (folder_only: "tape/NN"). */
JIM_COLD static void path_of(char *to, uint32_t chunk, int folder_only)
{
    const char *dir = JIM_SONG_DIR;
    unsigned n = 0;
    for (; dir[n]; n++) {
        to[n] = dir[n];
    }
    to[n++] = '/';
    hex(to + n, chunk >> 8, 2);
    n += 2;
    if (!folder_only) {
        to[n++] = '/';
        hex(to + n, chunk, 4);
        n += 4;
    }
    to[n] = 0;
}

/* A name of exactly `digits` hex digits (lower case): its value, or -1. */
JIM_COLD static int32_t unhex(const char *name, unsigned digits)
{
    uint32_t v = 0;
    for (unsigned i = 0; i < digits; i++) {
        const char c = name[i];
        if (c >= '0' && c <= '9') {
            v = v << 4 | (uint32_t)(c - '0');
        } else if (c >= 'a' && c <= 'f') {
            v = v << 4 | (uint32_t)(c - 'a' + 10);
        } else {
            return -1;
        }
    }
    return name[digits] ? -1 : (int32_t)v;
}

JIM_COLD static void zero(uint8_t *at, uint32_t bytes)
{
    for (uint32_t i = 0; i < bytes; i++) {
        at[i] = 0;
    }
}

JIM_COLD static uint32_t changes_now(void)
{
    jim_storage_info info;
    return jim_hal_storage_info(&info) == 0 ? info.changes : 0u;
}

/* The head request is done. */
JIM_COLD static void answer(int32_t result)
{
    jim_tracks_song *s = &jim_service_song;
    s->result[s->done % JIM_SONG_RESULTS] = result;
    s->done = s->done + 1u;
    song.head = (song.head + 1u) % JIM_SONG_QUEUE;
    song.count--;
}

JIM_COLD void jim_song_reset(void)
{
    if (song.count && song.q[song.head].open) { /* E306: a write half handed over: the store drops it */
        jim_hal_store_write_abort();
    }
    while (song.count) {
        answer(-1);
    }
}

JIM_COLD void jim_song_memory(uint8_t *memory, uint32_t bytes)
{
    if (memory != song.memory || bytes != song.memory_bytes) {
        jim_song_reset();
        song.memory = memory;
        song.memory_bytes = bytes;
    }
}

JIM_COLD int jim_song_busy(void)
{
    return song.count != 0 || song.sweeping;
}

JIM_COLD uint32_t jim_song_own_changes(void)
{
    return song.own;
}

JIM_COLD int jim_song_ask(uint32_t op, uint32_t chunk, uint32_t at, uint32_t bytes, uint32_t extra)
{
    jim_tracks_song *s = &jim_service_song;
    const uint32_t have = song.memory ? song.memory_bytes : 0u;
    if (!s->ready || song.count >= JIM_SONG_QUEUE || at > have || bytes > have - at) {
        return -1;
    }
    if (op == JIM_SONG_FETCH || op == JIM_SONG_KEEP) {
        if (chunk >= JIM_SONG_CHUNKS || bytes > JIM_SONG_CHUNK_MAX) {
            return -1;
        }
    } else if (op == JIM_SONG_COMMIT) {
        if (bytes > JIM_SONG_TABLE_MAX || extra > have || BITS > have - extra) {
            return -1;
        }
    } else if (op != JIM_SONG_TABLE) {
        return -1;
    }
    if (op == JIM_SONG_TABLE && bytes > JIM_SONG_TABLE_MAX) {
        bytes = JIM_SONG_TABLE_MAX;
    }
    req_t *r = &song.q[(song.head + song.count) % JIM_SONG_QUEUE];
    *r = (req_t){ .op = (uint8_t)op, .urgent = op == JIM_SONG_FETCH && extra, .chunk = chunk, .at = at, .bytes = bytes,
                  .extra = extra };
    song.count++;
    s->asked = s->asked + 1u;
    return 0;
}

/* The folder read, SCAN_STEP names a pass: which chunks are there, and the table's size. */
JIM_COLD static void scan_step(void)
{
    char path[16], name[24];
    for (unsigned i = 0; i < SCAN_STEP; i++) {
        uint32_t bytes = 0;
        int is_dir = 0;
        if (song.scan_folder < 0) {
            if (jim_hal_store_list(JIM_SONG_DIR, song.scan_at, name, sizeof name, &bytes, &is_dir) != 0) {
                song.scan_folder = 0;
                song.scan_at = 0;
                continue;
            }
            song.scan_at++;
            if (!is_dir && jim_str_equal(name, "table")) {
                jim_service_song.table_bytes = bytes;
            }
            continue;
        }
        if ((uint32_t)song.scan_folder >= FOLDERS) {
            song.scanned = 1;
            return;
        }
        path_of(path, (uint32_t)song.scan_folder << 8, 1);
        if (jim_hal_store_list(path, song.scan_at, name, sizeof name, &bytes, &is_dir) != 0) {
            song.scan_folder++;
            song.scan_at = 0;
            continue;
        }
        song.scan_at++;
        const int32_t n = is_dir ? -1 : unhex(name, 4);
        if (n >= 0 && (uint32_t)n < JIM_SONG_CHUNKS && (n >> 8) == song.scan_folder) {
            song.stored[n >> 3] |= (uint8_t)(1u << (n & 7));
        }
    }
}

#define SWEEP_TRIES 512u /* a removal refused this many passes running is left (about two seconds on the unit) */
/* Chunks the last table doesn't name: one removed a pass, found SWEEP_BYTES of the bitmaps a pass. */
JIM_COLD static void sweep_step(void)
{
    char path[16];
    const uint32_t end = song.sweep_at + SWEEP_BYTES < BITS ? song.sweep_at + SWEEP_BYTES : BITS;
    for (; song.sweep_at < end; song.sweep_at++) {
        const uint8_t gone = (uint8_t)(song.stored[song.sweep_at] & ~song.used[song.sweep_at]);
        if (gone) {
            unsigned bit = 0;
            while (!(gone >> bit & 1u)) {
                bit++;
            }
            path_of(path, song.sweep_at * 8u + bit, 0);
            const uint32_t before = changes_now();
            const int taken = jim_hal_store_remove(path) == 0;
            song.own += changes_now() - before;
            /* E305: refused (the store busy with it, its queue full): asked again at the next passes, so the chunk
             * isn't left on the storage with nothing to say it is there; given up after SWEEP_TRIES (no such file,
             * or one that can't be removed), and found again at the next start */
            if (taken || ++song.sweep_tries >= SWEEP_TRIES) {
                song.sweep_tries = 0;
                song.stored[song.sweep_at] &= (uint8_t)~(1u << bit);
            }
            return;
        }
    }
    if (song.sweep_at >= BITS) {
        song.sweeping = 0;
    }
}

JIM_COLD static void read_step(req_t *r, const char *path, int there, uint32_t now_ms)
{
    const uint32_t step = r->urgent ? STEP_URGENT : STEP, left = r->bytes - r->moved;
    const uint32_t want = left < step ? left : step;
    int32_t n = there && want ? jim_hal_store_read(path, r->moved, song.memory + r->at + r->moved, want) : 0;
    if (n == -2) { /* not now: again next pass, for a while */
        if (!r->tried) {
            r->tried = 1;
            r->since = now_ms;
        }
        if (now_ms - r->since < GIVE_UP_MS) {
            return;
        }
        n = -1;
    }
    r->tried = 0;
    if (n > 0) {
        r->moved += (uint32_t)n;
    }
    if (n < 0 || (uint32_t)(n < 0 ? 0 : n) < want || r->moved >= r->bytes) {
        zero(song.memory + r->at + r->moved, r->bytes - r->moved); /* what the storage hasn't: silence */
        answer(n < 0 ? -1 : (int32_t)r->moved);
    }
}

/* E306: a write is handed to the store a part a pass, as much as the platform takes at once (the unit: 8 KB, half a
 * millisecond). The store has the whole file queued from the first pass, in its place among what is asked of it, and
 * writes nothing of it (nor of what was asked after it) until the last part is there: the chip sees what it saw when
 * the copy was one call, the passes later. What the place holds may change meanwhile only where it could before
 * (the copy was made whenever the request reached the head): the tape gives a slot to no other chunk while its keep
 * waits, and sound a recording adds to a kept chunk's end is kept again after the answer, before a table names it. */
JIM_COLD static void write_step(req_t *r, const char *path, uint32_t now_ms)
{
    const uint32_t before = changes_now();
    int ok = 1;
    if (!r->open) {
        ok = jim_hal_store_write_begin(path, r->bytes) == 0;
        r->open = (uint8_t)(ok && r->bytes);
        r->moved = 0;
    }
    if (ok && r->open) {
        const int32_t n = jim_hal_store_write_part(song.memory + r->at + r->moved, r->bytes - r->moved);
        if (n < 0) { /* the store dropped it (the files went to a computer meanwhile) */
            r->open = 0;
            song.own += changes_now() - before;
            answer(-1);
            return;
        }
        r->moved += (uint32_t)n;
        if (r->moved < r->bytes) {
            song.own += changes_now() - before;
            return;
        }
        r->open = 0;
    }
    song.own += changes_now() - before;
    if (!ok) {
        jim_storage_info info;
        const int have = jim_hal_storage_info(&info) == 0;
        const uint32_t room = have && info.free_bytes > info.reserve_bytes ? info.free_bytes - info.reserve_bytes : 0u;
        if (!r->tried) {
            r->tried = 1;
            r->since = now_ms;
        }
        if (room < r->bytes + MARGIN || now_ms - r->since >= GIVE_UP_MS) {
            /* E342: which of the two, in the log: the tape says "storage full" either way, and on the unit (0.1.5) it
             * said so with the storage almost empty */
            char line[64], n[12];
            jim_str_copy(line, sizeof line, room < r->bytes + MARGIN ? "write refused, full: room KB " :
                                                                        "write refused 3 s, room KB ");
            jim_decimal(n, (int32_t)(room >> 10));
            jim_str_append(line, sizeof line, n);
            jim_hal_log(JIM_LOG_WARN, "song", line);
            answer(-1); /* full, or failing */
        }
        return;
    }
    if (r->op == JIM_SONG_KEEP) {
        song.stored[r->chunk >> 3] |= (uint8_t)(1u << (r->chunk & 7u));
        song.used[r->chunk >> 3] |= (uint8_t)(1u << (r->chunk & 7u));
    } else { /* the table: what it doesn't name goes, after it */
        const uint8_t *used = song.memory + r->extra;
        for (uint32_t i = 0; i < BITS; i++) {
            song.used[i] = used[i];
        }
        song.sweeping = 1;
        song.sweep_at = 0;
        song.sweep_tries = 0;
        jim_service_song.table_bytes = r->bytes;
    }
    answer((int32_t)r->bytes);
}

JIM_COLD void jim_song_step(uint32_t now_ms)
{
    jim_tracks_song *s = &jim_service_song;
    jim_storage_info info;
    jim_disk_info disk;
    s->chunks = JIM_SONG_CHUNKS;
    s->chunk_max = JIM_SONG_CHUNK_MAX;
    if (jim_hal_storage_info(&info) != 0) {
        return; /* no storage here: never ready */
    }
    jim_hal_disk_info(&disk);
    if (!info.ready || disk.state != JIM_DISK_MODE_OFF) { /* mounting, or a computer has the files: read again after */
        if (song.was_ready) {
            jim_song_reset();
        }
        s->ready = 0;
        song.was_ready = song.scanned = song.sweeping = 0;
        return;
    }
    const uint32_t room = info.free_bytes > info.reserve_bytes + MARGIN ? info.free_bytes - info.reserve_bytes - MARGIN
                                                                        : 0u;
    s->room_kb = room >> 10;
    if (!song.was_ready) {
        song.was_ready = 1;
        song.scan_folder = -1;
        song.scan_at = 0;
        s->table_bytes = 0;
        zero(song.stored, BITS);
        zero(song.used, BITS);
    }
    if (!song.scanned) {
        scan_step();
        if (song.scanned) {
            for (uint32_t i = 0; i < BITS; i++) {
                song.used[i] = song.stored[i]; /* until a table says otherwise, nothing is removed */
            }
            s->ready = 1;
        }
        return;
    }
    if (song.sweeping) {
        sweep_step();
    }
    if (!song.count || !song.memory) {
        return;
    }
    req_t *r = &song.q[song.head];
    char path[16];
    if (r->op == JIM_SONG_FETCH) {
        path_of(path, r->chunk, 0);
        read_step(r, path, song.stored[r->chunk >> 3] >> (r->chunk & 7u) & 1u, now_ms);
    } else if (r->op == JIM_SONG_TABLE) {
        read_step(r, JIM_SONG_DIR "/table", s->table_bytes != 0, now_ms);
    } else if (r->op == JIM_SONG_KEEP) {
        path_of(path, r->chunk, 0);
        write_step(r, path, now_ms);
    } else {
        write_step(r, JIM_SONG_DIR "/table", now_ms);
    }
}
