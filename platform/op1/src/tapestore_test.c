/*
 * jimos-os-tapetest (E301; docs/plans/tape.md, "The six-minute tape"): what the storage gives a tape kept on it,
 * measured on the unit while the audio and the screen run. Built only into that image (JIM_TEST_TAPESTORE); run from
 * RAM only, never installed.
 *
 * Only jim/hal.h's storage calls (the files of a folder of its own, "tape6", removed at the end): nothing here names
 * the NAND, a block or a page (SAFETY.md S3: the driver and its rules are untouched). The filesystem's counters are
 * read (programs, erases, collection), never written.
 *
 * A step a main-loop pass, from 45 s after start (time for `jimos do` to set the tape playing):
 *   - files of 64, 128 and 256 KB written whole (jim_hal_store_write: the call copies into the queue, the queue lands
 *     a page a pass), the next when the queue is empty: the call's time, the rate to the flash;
 *   - each read back in pieces of 4 to 64 KB a pass (jim_hal_store_read, synchronous): each call's time, the rate;
 *   - a 4 MB stream (jim_hal_store_stream_*, the album's way);
 *   - the tape's own pattern for 20 s: 8 KB read every pass while a 128 KB file is written every 1.45 s (one track
 *     recording at normal speed), the files written over again and again so the store has garbage to collect;
 *   - the 256 KB files written over three times running, then everything removed.
 * For each: the bytes, the time, the calls and their longest, the main loop's passes and their longest, audio blocks
 * late, and the store's programs, erases and collection copies. The result in the log ("tape6:").
 */
#include <stdint.h>

#include "jim/hal.h"
#include "jim/module.h"
#include "jim/ui.h"
#include "jim/platform/op1_audio.h"
#include "jim/platform/op1_cycles.h"
#include "store_nand.h"

void jim_op1_tapestore_test(uint32_t now_ms, uint8_t *memory);

#define SD __attribute__((section(".sdram")))
#define KB 1024u
#define FILES 16u
#define SRC_BYTES (256u * KB)
#define DST_BYTES (64u * KB)

typedef struct {
    uint32_t t0_ms, bytes, calls, call_cycles, call_max, over5, over20, passes, pass_max, over10, over25;
    uint32_t late0, programs0, erases0, copies0, gc_erases0, refused;
} tally;

static tally m SD;
static uint32_t step SD, file SD, at SD, round SD, last_cycles SD, bad_words SD, next_write_ms SD, drain_max SD,
    drain_t0 SD;
static int stream SD, waiting SD;

JIM_COLD static void say(const char *what, const char *const *names, const uint32_t *values, unsigned n)
{
    char line[256], d[12];
    jim_str_copy(line, sizeof line, "tape6: ");
    jim_str_append(line, sizeof line, what);
    for (unsigned i = 0; i < n; i++) {
        jim_str_append(line, sizeof line, i ? ", " : ": ");
        jim_str_append(line, sizeof line, names[i]);
        jim_str_append(line, sizeof line, " ");
        jim_decimal(d, (int32_t)values[i]);
        jim_str_append(line, sizeof line, d);
    }
    jim_hal_log(JIM_LOG_INFO, "test", line);
}

JIM_COLD static void begin(uint32_t now_ms)
{
    const jim_fs *fs = jim_op1_store_fs();
    m = (tally){ 0 };
    m.t0_ms = now_ms;
    m.late0 = jim_op1_audio_late();
    m.programs0 = fs->stats.programs;
    m.erases0 = fs->stats.erases;
    m.copies0 = fs->stats.gc_copies;
    m.gc_erases0 = fs->stats.gc_erases;
    drain_max = 0;
}

JIM_COLD static void end(const char *what, uint32_t now_ms)
{
    const jim_fs *fs = jim_op1_store_fs();
    const uint32_t ms = now_ms - m.t0_ms ? now_ms - m.t0_ms : 1u;
    static const char *const a[] = { "kb", "ms", "kb/s", "calls", "call mean us", "call max us", "calls over 5 ms",
                                     "over 20 ms", "refused" };
    const uint32_t av[] = { m.bytes / KB, ms, m.bytes / KB * 1000u / ms, m.calls,
                            m.calls ? m.call_cycles / m.calls / 400u : 0u, m.call_max / 400u, m.over5, m.over20,
                            m.refused };
    say(what, a, av, 9);
    static const char *const b[] = { "passes", "pass max us", "passes over 10 ms", "over 25 ms", "late", "programs",
                                     "erases", "gc copies", "gc erases", "drain max ms", "bad words" };
    const uint32_t bv[] = { m.passes, m.pass_max / 400u, m.over10, m.over25, jim_op1_audio_late() - m.late0,
                            fs->stats.programs - m.programs0, fs->stats.erases - m.erases0,
                            fs->stats.gc_copies - m.copies0, fs->stats.gc_erases - m.gc_erases0, drain_max, bad_words };
    say(what, b, bv, 11);
}

JIM_COLD static void called(uint32_t cycles)
{
    m.calls++;
    m.call_cycles += cycles;
    m.call_max = cycles > m.call_max ? cycles : m.call_max;
    m.over5 += cycles > 5u * JIM_OP1_CYCLES_PER_MS;
    m.over20 += cycles > 20u * JIM_OP1_CYCLES_PER_MS;
}

JIM_COLD static void name_of(char *out, char kind, uint32_t n)
{
    static const char digits[] = "0123456789";
    const char name[] = { 't', 'a', 'p', 'e', '6', '/', kind, digits[n / 10u % 10u], digits[n % 10u], 0 };
    jim_str_copy(out, 12, name);
}

/* A file of `bytes` written whole when the queue is empty. 1 when it was taken. */
JIM_COLD static int write_file(char kind, uint32_t n, uint32_t bytes, uint8_t *src, uint32_t now_ms, int wait_idle)
{
    char path[12];
    if (wait_idle && !jim_fs_idle(jim_op1_store_fs())) {
        return 0;
    }
    if (waiting) { /* the file before is on the flash: how long it took from its call */
        drain_max = now_ms - drain_t0 > drain_max ? now_ms - drain_t0 : drain_max;
    }
    name_of(path, kind, n);
    ((uint32_t *)(void *)src)[0] = ((uint32_t)kind << 24) | n; /* which file this is */
    const uint32_t c0 = jim_op1_cycles();
    const int r = jim_hal_store_write(path, 0, 0, src, bytes);
    called(jim_op1_cycles() - c0);
    if (r) {
        m.refused++;
        return 0;
    }
    m.bytes += bytes;
    waiting = 1;
    drain_t0 = now_ms;
    return 1;
}

/* The next `piece` bytes of a file read and checked against the pattern (one word in 64). 1 at the file's end. */
JIM_COLD static int read_piece(char kind, uint32_t n, uint32_t piece, const uint8_t *src, uint8_t *dst)
{
    char path[12];
    name_of(path, kind, n);
    const uint32_t c0 = jim_op1_cycles();
    const int32_t got = jim_hal_store_read(path, at, dst, piece);
    called(jim_op1_cycles() - c0);
    if (got <= 0) {
        m.refused += got < 0;
        at = 0;
        return 1;
    }
    const uint32_t *w = (const uint32_t *)(const void *)dst, *p = (const uint32_t *)(const void *)(src + at);
    for (uint32_t i = at ? 0u : 64u; i < (uint32_t)got / 4u; i += 64u) {
        bad_words += w[i] != p[i];
    }
    m.bytes += (uint32_t)got;
    at += (uint32_t)got;
    return 0;
}

JIM_COLD void jim_op1_tapestore_test(uint32_t now_ms, uint8_t *memory)
{
    static const struct { char kind; uint32_t kb, piece_kb; const char *wrote, *read; } sets[] = {
        { 'a', 64, 8, "write 64 KB files", "read 8 KB a pass" },
        { 'b', 128, 16, "write 128 KB files", "read 16 KB a pass" },
        { 'c', 256, 32, "write 256 KB files", "read 32 KB a pass" },
        { 'c', 0, 64, "", "read 64 KB a pass" },
        { 'c', 0, 4, "", "read 4 KB a pass" },
        { 'c', 0, 2, "", "read 2 KB a pass" },
    };
    enum { SETS = sizeof sets / sizeof sets[0], S_WAIT = 0, S_SETS = 1, S_STREAM = S_SETS + 2 * SETS, S_STREAM_END,
           S_STREAM_READ, S_MIX, S_OVER, S_REMOVE, S_DRAIN, S_DONE };
    uint8_t *const src = memory, *const dst = memory + SRC_BYTES;
    const jim_fs *fs = jim_op1_store_fs();
    const uint32_t now = jim_op1_cycles(), pass = now - last_cycles;
    last_cycles = now;
    if (step == S_DONE || now_ms < 45000u || fs->state != JIM_FS_READY) {
        return;
    }
    m.passes++;
    m.pass_max = pass > m.pass_max ? pass : m.pass_max;
    m.over10 += pass > 10u * JIM_OP1_CYCLES_PER_MS;
    m.over25 += pass > 25u * JIM_OP1_CYCLES_PER_MS;
    if (step == S_WAIT) {
        if (!jim_fs_idle(fs)) {
            return;
        }
        jim_storage_info info;
        if (jim_hal_storage_info(&info) == 0) {
            static const char *const a[] = { "total kb", "free kb", "bad kb", "reserve kb", "blocks free", "used",
                                             "objects" };
            const uint32_t av[] = { info.total_bytes / KB, info.free_bytes / KB, info.bad_bytes / KB,
                                    info.reserve_bytes / KB, fs->stats.blocks_free, fs->stats.blocks_used,
                                    fs->stats.objects };
            say("storage", a, av, 7);
        }
        uint32_t *w = (uint32_t *)(void *)src;
        for (uint32_t i = 0; i < SRC_BYTES / 4u; i++) {
            w[i] = i * 2654435761u + 0x7E57u;
        }
        step = S_SETS;
        file = at = 0;
        waiting = 0;
        begin(now_ms);
        return;
    }
    if (step >= S_SETS && step < S_STREAM) {
        const unsigned set = (step - S_SETS) / 2u, reading = (step - S_SETS) & 1u;
        if (!reading) { /* the files written, each when the one before is on the flash */
            if (!sets[set].kb) {
                step++;
                file = at = 0;
                begin(now_ms);
            } else if (file < FILES) {
                file += (uint32_t)write_file(sets[set].kind, file, sets[set].kb * KB, src, now_ms, 1);
            } else if (jim_fs_idle(fs)) {
                drain_max = now_ms - drain_t0 > drain_max ? now_ms - drain_t0 : drain_max;
                waiting = 0;
                end(sets[set].wrote, now_ms);
                step++;
                file = at = 0;
                begin(now_ms);
            }
        } else if (read_piece(sets[set].kind, file, sets[set].piece_kb * KB, src, dst) && ++file == FILES) {
            end(sets[set].read, now_ms);
            step++;
            file = at = 0;
            begin(now_ms);
        }
        return;
    }
    switch (step) {
    case S_STREAM: /* 4 MB as the album streams: as much as the store takes, every pass */
        if (!at && !m.calls) {
            stream = jim_hal_store_stream_begin("tape6/stream", 0);
            if (stream < 0) {
                m.refused++;
                step = S_MIX;
                break;
            }
        }
        if (at < 4096u * KB) {
            const uint32_t c0 = jim_op1_cycles();
            const int32_t took = jim_hal_store_stream(stream, src + at % (SRC_BYTES - 8u * KB), 8u * KB);
            called(jim_op1_cycles() - c0);
            at += took > 0 ? (uint32_t)took : 0u;
            m.bytes += took > 0 ? (uint32_t)took : 0u;
            if (took < 0) {
                m.refused++;
                at = 4096u * KB;
            }
        } else {
            step = S_STREAM_END;
        }
        break;
    case S_STREAM_END:
        if (jim_hal_store_stream_end(stream, 0) <= 0 && jim_fs_idle(fs)) {
            end("stream 4 MB", now_ms);
            step = S_STREAM_READ;
            at = 0;
            begin(now_ms);
        }
        break;
    case S_STREAM_READ: {
        const uint32_t c0 = jim_op1_cycles();
        const int32_t got = jim_hal_store_read("tape6/stream", at, dst, 8u * KB);
        called(jim_op1_cycles() - c0);
        at += got > 0 ? (uint32_t)got : 0u;
        m.bytes += got > 0 ? (uint32_t)got : 0u;
        if (got <= 0) {
            end("read the stream 8 KB a pass", now_ms);
            step = S_MIX;
            file = at = round = 0;
            next_write_ms = now_ms;
            begin(now_ms);
        }
        break;
    }
    case S_MIX: /* the tape's pattern: 8 KB read every pass, a 128 KB file written every 1.45 s (88.2 KB/s) */
        if (now_ms >= next_write_ms && write_file('b', round % FILES, 128u * KB, src, now_ms, 0)) {
            round++;
            next_write_ms += 1450u;
        }
        if (read_piece('c', file, 8u * KB, src, dst)) {
            file = (file + 1u) % FILES;
        }
        if (now_ms - m.t0_ms >= 20000u && jim_fs_idle(fs)) {
            static const char *const a[] = { "files written" };
            say("the tape's pattern", a, &round, 1);
            end("the tape's pattern (reads and writes)", now_ms);
            step = S_OVER;
            file = round = at = 0;
            waiting = 0;
            begin(now_ms);
        }
        break;
    case S_OVER: /* the 256 KB files written over, three times: garbage for the store to collect */
        if (round < 3u) {
            if (write_file('c', file, 256u * KB, src, now_ms, 1) && ++file == FILES) {
                file = 0;
                round++;
            }
        } else if (jim_fs_idle(fs)) {
            end("256 KB files written over 3 times", now_ms);
            step = S_REMOVE;
            file = 0;
            begin(now_ms);
        }
        break;
    case S_REMOVE: {
        static const char kinds[] = "abc";
        char path[12];
        if (file < 3u * FILES) {
            name_of(path, kinds[file / FILES], file % FILES);
            m.refused += jim_hal_store_remove(path) != 0;
            file++;
        } else {
            m.refused += jim_hal_store_remove("tape6/stream") != 0;
            step = S_DRAIN;
        }
        break;
    }
    case S_DRAIN:
        if (jim_fs_idle(fs)) {
            if (jim_hal_store_remove("tape6") == 0) {
                break; /* the folder too: another pass or two */
            }
            end("everything removed", now_ms);
            jim_storage_info info;
            if (jim_hal_storage_info(&info) == 0) {
                static const char *const a[] = { "free kb", "blocks free", "used", "objects" };
                const uint32_t av[] = { info.free_bytes / KB, fs->stats.blocks_free, fs->stats.blocks_used,
                                        fs->stats.objects };
                say("storage after", a, av, 4);
            }
            jim_hal_log(JIM_LOG_INFO, "test", "tape6: done");
            step = S_DONE;
        }
        break;
    default:
        break;
    }
}
