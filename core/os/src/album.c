/*
 * The album (ADR 0010, M7; inside core/os): the recorder's recording on the storage. Its recording lives in storage
 * (streamed as it grows); the recorder's memory is a ring over it (the album service's state, E285: services.c's
 * jim_service_album, read by the recorder a few times a block): filled behind the head while recording (streamed out),
 * ahead of the playhead otherwise (read in). Written as a stereo 16-bit 44.1 kHz WAV, the recorder's name in a
 * LIST/INFO chunk after the audio (E362), the recorder's saved state in a file beside it. Main loop only; the audio
 * path (audio.c) knows none of it: it hands over the recorder it has placed.
 */
#include "album.h"

#include "albumname.h"
#include "modules.h"
#include "services.h"
#include "jim/hal.h"
#include "jim/store.h"

#if defined(__bfin__)
#define MAIN_LOOP_DATA __attribute__((section(".sdram"))) /* main loop only: SDRAM, not L1 (not loaded, so set at use) */
#else
#define MAIN_LOOP_DATA
#endif

#define album_window jim_service_album
/* album_load: a recording to read back at start (its length and overview first). */
static struct {
    const jim_module *module;
    uint32_t length; /* frames of the recording in storage (0: none) */
    int pending;     /* its length and overview still to read at start */
    /* the stream out while recording, and its end */
    int stream, tried, ending, written, full;
    uint32_t sent, kept; /* sent: taken by storage; kept: what it holds once full */
    /* E362: the recorder's name in the WAV, a LIST/INFO chunk after the audio: what the file in storage holds, and
     * the chunk being written at a save's end (its bytes, how many are taken) */
    char wav_name[JIM_ALBUM_NAME_MAX + 1u], saving_name[JIM_ALBUM_NAME_MAX + 1u];
    uint32_t tail_bytes, tail_at;
    int tail_set;
    /* and the name in the recorder's saved state beside it (state_known: the recorder told it since it was put) */
    char state_name[JIM_ALBUM_NAME_MAX + 1u];
    int state_known;
} album_load MAIN_LOOP_DATA; /* not loaded: set when the recorder is put (jim_album_put), nothing before */

JIM_COLD void jim_album_put(const jim_module *e)
{
    album_load.module = e;
    album_load.length = 0;
    album_load.pending = 1;
    album_load.stream = -1;
    album_load.tried = album_load.ending = album_load.full = 0;
    album_load.written = 1;
    album_load.sent = 0;
    album_load.wav_name[0] = 0; /* E362: read with the recording's state */
    album_load.state_known = 0;
    album_window.saved = album_window.first = album_window.end = 0;
    jim_services_album_untold(); /* E362: until this recorder tells its name, the WAV's stays */
}

JIM_COLD void jim_album_replaced(const jim_module *old, const jim_module *now)
{
    if (album_load.module == old) {
        album_load.module = now;
    }
}

#define ALBUM_PIECE 8192u                   /* bytes pushed to storage a pass while recording (it takes 2 pages) */
#define ALBUM_READ 2048u                    /* bytes read a pass for playback: a page, ~3 ms on the unit, so the
                                             * main loop stays smooth (E129: 8 KB made 12 ms passes); 176 KB/s needed */
#define ALBUM_STATE "recording.state"        /* the recorder's saved state beside the recording: length, overview */
#define ALBUM_STATE_MAX 320u                 /* its bytes at most (the recorder's: 278, E362) */
#define ALBUM_TAIL_MAX 40u                   /* E362: the LIST chunk with the name: 38 bytes at most */

JIM_COLD static void put32(uint8_t *at, uint32_t v)
{
    for (unsigned k = 0; k < 4u; k++) {
        at[k] = (uint8_t)(v >> (8u * k));
    }
}

JIM_COLD static uint32_t get32(const uint8_t *at)
{
    return (uint32_t)at[0] | (uint32_t)at[1] << 8 | (uint32_t)at[2] << 16 | (uint32_t)at[3] << 24;
}

JIM_COLD static int is_tag(const uint8_t *at, const char *tag)
{
    return at[0] == (uint8_t)tag[0] && at[1] == (uint8_t)tag[1] && at[2] == (uint8_t)tag[2] && at[3] == (uint8_t)tag[3];
}

/* E362: the recorder's name as the chunk that follows the WAV's audio: LIST, its size, INFO, then INAM with the name
 * ended by a zero, padded to an even size (RIFF's rule). Its bytes; 0 for no name (no chunk). */
JIM_COLD static uint32_t album_tail(uint8_t t[ALBUM_TAIL_MAX], const char *name)
{
    uint32_t len = 0;
    while (name && name[len] && len < JIM_ALBUM_NAME_MAX) {
        len++;
    }
    if (!len) {
        return 0;
    }
    const uint32_t inam = len + 1u, padded = (inam + 1u) & ~1u, list = 4u + 8u + padded;
    static const char tags[] = "LIST\0\0\0\0INFOINAM";
    for (unsigned i = 0; i < 16u; i++) {
        t[i] = (uint8_t)tags[i];
    }
    put32(t + 4, list);
    put32(t + 16, inam);
    for (uint32_t i = 0; i < padded; i++) {
        t[20u + i] = i < len ? (uint8_t)name[i] : 0u;
    }
    return 8u + list;
}

/* E362: the name in the WAV's LIST/INFO chunk after its `data` bytes of audio, into `out` ("" none); -2 while the
 * storage mounts, else 0. */
JIM_COLD static int album_wav_name(char out[JIM_ALBUM_NAME_MAX + 1u], uint32_t data)
{
    uint8_t t[64];
    out[0] = 0;
    const int32_t n = jim_store_read(JIM_ALBUM_DIR, JIM_ALBUM_FILE, 44u + data, t, sizeof t);
    if (n == -2) {
        return -2;
    }
    if (n < 12 || !is_tag(t, "LIST") || !is_tag(t + 8, "INFO")) {
        return 0; /* none: a recording from before E362, or unnamed */
    }
    const uint32_t list = get32(t + 4), end = list < (uint32_t)n - 8u ? 8u + list : (uint32_t)n;
    for (uint32_t at = 12u; at + 8u <= end;) {
        const uint32_t size = get32(t + at + 4u);
        if (is_tag(t + at, "INAM")) {
            jim_album_name_clean(out, (const char *)(t + at + 8u), size < end - at - 8u ? size : end - at - 8u);
            return 0;
        }
        if (size > end) {
            break;
        }
        at += 8u + size + (size & 1u);
    }
    return 0;
}

/* At start: the recording's length and overview, from its state file, or (an older recording) its WAV header. 1 if
 * still waiting for storage. */
JIM_COLD static int album_read_state(const jim_module *e, void *state)
{
    _Alignas(8) uint8_t saved[ALBUM_STATE_MAX];
    const int32_t n = jim_store_read(JIM_ALBUM_DIR, ALBUM_STATE, 0, saved, sizeof saved);
    uint8_t h[44];
    const int32_t wav = jim_store_read(JIM_ALBUM_DIR, JIM_ALBUM_FILE, 0, h, sizeof h);
    if (n == -2 || wav == -2) {
        return 1; /* the storage still mounting */
    }
    if (wav != (int32_t)sizeof h) {
        return 0; /* no recording */
    }
    const uint32_t data = get32(h + 40);
    if (album_wav_name(album_load.wav_name, data) == -2) { /* E362: the name it holds */
        return 1;
    }
    if (n >= 4) {
        jim_module_call_load(e, state, saved, (uint32_t)n, e->state_version);
    } else {
        _Alignas(8) const uint8_t length[4] = { (uint8_t)(data / 4u), (uint8_t)(data / 4u >> 8), (uint8_t)(data / 4u >> 16),
                                    (uint8_t)(data / 4u >> 24) };
        jim_module_call_load(e, state, length, 4u, e->state_version);
    }
    album_load.length = data / 4u;
    char line[48], num[12];
    jim_str_copy(line, sizeof line, "recording read back: frames ");
    jim_decimal(num, (int32_t)(data / 4u));
    jim_str_append(line, sizeof line, num);
    jim_hal_log(JIM_LOG_INFO, "album", line);
    return 0;
}

/* Not recording: the part of the recording around the playhead into the ring, a piece a pass (the recorder plays
 * only what the ring holds). 1 if it read. */
JIM_COLD static int album_feed(const jim_module *e, void *state, uint8_t *bulk, uint32_t ring_frames)
{
    const uint32_t length = album_load.length;
    if (!length || !e->bulk_wanted || !ring_frames) {
        return 0;
    }
    const uint32_t want = jim_module_call_bulk_wanted(e, state), margin = ring_frames / 8u;
    uint32_t first = album_window.first, end = album_window.end;
    if (want < first || want > end) { /* a jump: start again there */
        album_window.end = want; /* first last: the recorder never sees a range it doesn't hold */
        album_window.first = want;
        first = end = want;
    }
    if (end >= length || end >= want + ring_frames - margin) {
        return 0; /* all there, or far enough ahead */
    }
    const uint32_t at = end % ring_frames, room = ring_frames - at;
    const uint32_t piece = end - want < JIM_SAMPLE_RATE ? 4u * ALBUM_READ : ALBUM_READ; /* under 1 s ahead: catch up */
    uint32_t k = length - end < piece / 4u ? length - end : piece / 4u;
    k = k < room ? k : room;
    if (end + k > ring_frames && end + k - ring_frames > first) {
        album_window.first = end + k - ring_frames; /* what this overwrites leaves the ring first */
    }
    const int32_t got = jim_store_read(JIM_ALBUM_DIR, JIM_ALBUM_FILE, 44u + end * 4u, bulk + at * 4u, k * 4u);
    if (got > 0) {
        album_window.end = end + (uint32_t)got / 4u;
    }
    return 1;
}

/* The WAV header for `used` bytes of interleaved stereo 16-bit frames, `tail` bytes of chunks after them (E362). */
JIM_COLD static void album_header(uint8_t h[44], uint32_t used, uint32_t after)
{
    const uint32_t fields[] = { 36u + used + after, 16u, 1u | 2u << 16, JIM_SAMPLE_RATE, JIM_SAMPLE_RATE * 4u, 4u | 16u << 16,
                                used };
    const char *tags = "RIFF" "\0\0\0\0" "WAVE" "fmt " "\0\0\0\0" "\0\0\0\0" "\0\0\0\0" "\0\0\0\0" "\0\0\0\0" "data";
    for (unsigned i = 0; i < 40u; i++) {
        h[i] = (uint8_t)tags[i];
    }
    static const uint8_t at[] = { 4, 16, 20, 24, 28, 32, 40 };
    for (unsigned f = 0; f < 7u; f++) {
        for (unsigned k = 0; k < 4u; k++) {
            h[at[f] + k] = (uint8_t)(fields[f] >> (8u * k));
        }
    }
}

/* E362: a name told after the recording was saved: the WAV copied into a new one with the new name's chunk, a piece a
 * pass (the storage can't change a file in place). The audio is read ALBUM_READ bytes at a time from the old file, as
 * playback reads it, and streamed out (jim_hal_store_stream_*); the old file is read, by playback too, until the new
 * one is whole (stream_end puts it in its place). Never while recording: a recording begun meanwhile drops it. A name
 * told meanwhile drops it too, and the next pass starts again with that one. */
static struct {
    uint8_t active, ending, waiting, failed_set;
    char name[JIM_ALBUM_NAME_MAX + 1u], failed[JIM_ALBUM_NAME_MAX + 1u];
    uint32_t data, copied, have, at, tail_bytes, tail_at;
    uint8_t tail[ALBUM_TAIL_MAX];
    _Alignas(4) uint8_t buf[ALBUM_READ];
} album_rename MAIN_LOOP_DATA;

JIM_COLD static void album_rename_log(int level, const char *what, const char *name)
{
    char line[JIM_ALBUM_NAME_MAX + 48u];
    jim_str_copy(line, sizeof line, what);
    jim_str_append(line, sizeof line, name[0] ? name : "(none)");
    jim_hal_log(level, "album", line);
}

JIM_COLD static void album_rename_drop(const char *why)
{
    if (album_rename.active) {
        jim_hal_store_stream_abort(0);
        album_rename.active = album_rename.ending = 0;
        album_rename_log(JIM_LOG_INFO, why, album_rename.name);
    }
}

JIM_COLD static void album_rename_failed(void)
{
    jim_hal_store_stream_abort(0);
    album_rename.active = album_rename.ending = 0;
    jim_str_copy(album_rename.failed, sizeof album_rename.failed, album_rename.name);
    album_rename.failed_set = 1; /* not tried again for this name: the next name, or the next save, tries */
    album_rename_log(JIM_LOG_WARN, "renaming failed, the recording kept as it was: ", album_rename.name);
}

/* E362: the recorder's state written again beside the recording when the name it told differs from the one the state
 * holds (the first name told after it is put is the one it loaded). */
JIM_COLD static void album_state_follow(const jim_module *e, void *state)
{
    const char *told = jim_services_album_told();
    if (!told || (album_load.state_known && jim_str_equal(told, album_load.state_name))) {
        return;
    }
    if (album_load.state_known && album_load.length && e->save) {
        _Alignas(8) uint8_t saved[ALBUM_STATE_MAX];
        const uint32_t n = jim_module_call_save(e, state, saved, sizeof saved);
        if (n && jim_store_write(JIM_ALBUM_DIR, ALBUM_STATE, saved, n) != 0) {
            return; /* again next pass */
        }
    }
    jim_str_copy(album_load.state_name, sizeof album_load.state_name, told);
    album_load.state_known = 1;
}

/* A step: started when the name told differs from the WAV's, a piece copied, or its end. `fed`: playback read this
 * pass, so no piece is read (one storage read a pass). */
JIM_COLD static void album_rename_step(int fed)
{
    const char *told = jim_services_album_told();
    if (album_rename.active && !album_rename.ending && (!told || !jim_str_equal(told, album_rename.name))) {
        album_rename_drop("renaming again, left: "); /* a newer name: from the start with it, next pass */
        return;
    }
    if (!album_rename.active) {
        if (!told || jim_str_equal(told, album_load.wav_name) || !album_load.length ||
            (album_rename.failed_set && jim_str_equal(told, album_rename.failed))) {
            return;
        }
        uint8_t h[44];
        if (jim_store_read(JIM_ALBUM_DIR, JIM_ALBUM_FILE, 0, h, sizeof h) != (int32_t)sizeof h || !is_tag(h, "RIFF") ||
            !is_tag(h + 36, "data")) {
            return;
        }
        char path[JIM_STORE_PATH_MAX + 1u];
        jim_str_copy(path, sizeof path, JIM_ALBUM_DIR "/" JIM_ALBUM_FILE);
        if (jim_hal_store_stream_begin(path, 44u) != 0) {
            if (!album_rename.waiting) { /* another file streaming (a push over USB), or disk mode: again next pass */
                album_rename.waiting = 1;
                album_rename_log(JIM_LOG_INFO, "renaming waits for the storage: ", told);
            }
            return;
        }
        album_rename.waiting = 0;
        album_rename.active = 1;
        album_rename.ending = 0;
        jim_str_copy(album_rename.name, sizeof album_rename.name, told);
        album_rename.data = get32(h + 40);
        album_rename.copied = album_rename.have = album_rename.at = album_rename.tail_at = 0;
        album_rename.tail_bytes = album_tail(album_rename.tail, album_rename.name);
        album_rename_log(JIM_LOG_INFO, "renaming the recording: ", album_rename.name);
        return;
    }
    if (album_rename.ending) {
        uint8_t h[44];
        album_header(h, album_rename.data, album_rename.tail_bytes);
        const int r = jim_hal_store_stream_end(0, h);
        if (r == 1) {
            return;
        }
        album_rename.active = album_rename.ending = 0;
        if (r != 0) {
            album_rename_failed();
            return;
        }
        jim_str_copy(album_load.wav_name, sizeof album_load.wav_name, album_rename.name);
        album_rename_log(JIM_LOG_INFO, "renamed the recording: ", album_rename.name);
        return;
    }
    if (album_rename.at == album_rename.have && album_rename.copied < album_rename.data) { /* the next piece read */
        if (fed) {
            return; /* playback first */
        }
        const uint32_t left = album_rename.data - album_rename.copied;
        const int32_t got = jim_store_read(JIM_ALBUM_DIR, JIM_ALBUM_FILE, 44u + album_rename.copied, album_rename.buf,
                                           left < ALBUM_READ ? left : ALBUM_READ);
        if (got == -2) {
            return;
        }
        if (got <= 0) {
            album_rename_failed();
            return;
        }
        album_rename.have = (uint32_t)got;
        album_rename.at = 0;
        album_rename.copied += (uint32_t)got;
    }
    if (album_rename.at < album_rename.have) { /* given to the stream, as much as it takes now */
        const int32_t took = jim_hal_store_stream(0, album_rename.buf + album_rename.at, album_rename.have - album_rename.at);
        if (took < 0) {
            album_rename_failed();
            return;
        }
        album_rename.at += (uint32_t)took;
        return;
    }
    if (album_rename.copied < album_rename.data) {
        return;
    }
    if (album_rename.tail_at < album_rename.tail_bytes) { /* the audio all there: the name's chunk */
        const int32_t took = jim_hal_store_stream(0, album_rename.tail + album_rename.tail_at,
                                                  album_rename.tail_bytes - album_rename.tail_at);
        if (took < 0) {
            album_rename_failed();
            return;
        }
        album_rename.tail_at += (uint32_t)took;
        return;
    }
    album_rename.ending = 1; /* the header, then the file whole: next pass on */
}

/* Every main-loop pass: the album. At start the recording's length and overview; while recording, the audio out of the
 * ring to storage as it comes (the owner: saved as it records, up to a side; ADR 0010), then its end, its header and
 * the recorder's state beside it; otherwise the ring kept full around the playhead. Without streaming (a platform may
 * not have it) the recording is what fits the memory, written whole once stopped, as before. */
JIM_COLD void jim_album_step(const jim_module *e, void *state, uint8_t *bulk, uint32_t bulk_bytes)
{
    const uint32_t ring_frames = bulk_bytes / 4u, ring_bytes = ring_frames * 4u;
    if (!e || !bulk || album_load.module != e) {
        album_rename_drop("renaming left, the recorder gone: "); /* E362 */
        return; /* no recorder, or not put the way that sets the album up (album_load's fields are set then) */
    }
    if (album_load.pending) {
        if (!album_read_state(e, state)) {
            album_load.pending = 0;
        }
        return;
    }
    const uint32_t growing = e->bulk_recording ? jim_module_call_bulk_recording(e, state) : 0u;
    if (growing) { /* recording: out of the ring as it comes */
        album_load.written = 0;
        album_load.length = 0; /* the old recording is being replaced */
        album_window.first = album_window.end = 0;
        if (!album_load.tried) {
            album_rename_drop("renaming left for a new recording: "); /* E362: one stream at a time; it is replaced */
            album_load.tried = 1;
            album_load.full = 0;
            album_load.tail_set = 0;
            album_load.tail_bytes = album_load.tail_at = 0;
            album_load.sent = album_load.kept = 0;
            album_window.saved = 0;
            char path[JIM_STORE_PATH_MAX + 1u];
            jim_str_copy(path, sizeof path, JIM_ALBUM_DIR "/" JIM_ALBUM_FILE);
            album_load.stream = jim_hal_store_stream_begin(path, 44u);
        }
    }
    if (album_load.stream >= 0 && album_load.sent < (growing ? growing : (e->bulk_used ? jim_module_call_bulk_used(e, state) : 0u))) {
        const uint32_t have = growing ? growing : jim_module_call_bulk_used(e, state);
        const uint32_t off = album_load.sent % ring_bytes;
        uint32_t n = have - album_load.sent < ring_bytes - off ? have - album_load.sent : ring_bytes - off;
        n = n < ALBUM_PIECE ? n : ALBUM_PIECE;
        const int32_t took = album_load.full ? -1 : jim_hal_store_stream(album_load.stream, bulk + off, n);
        if (took < 0) { /* storage full: saved this far; the recorder stops once its ring is unsaved, kept this far */
            if (!album_load.full) {
                jim_hal_log(JIM_LOG_WARN, "album", "storage full: the recording ends here");
            }
            album_load.full = 1;
            if (!growing) {
                album_load.sent = jim_module_call_bulk_used(e, state); /* stopped: on to the end (it closes the file as written) */
            }
        } else {
            album_load.sent += (uint32_t)took;
            album_load.kept = album_load.sent;
            album_window.saved = album_load.sent / 4u;
        }
        return;
    }
    if (growing) {
        return;
    }
    album_load.tried = 0;
    const uint32_t used = e->bulk_used ? jim_module_call_bulk_used(e, state) : 0u;
    if (!used || album_load.written) {
        if (!album_load.ending) {
            const int fed = album_feed(e, state, bulk, ring_frames);
            if (album_load.stream < 0) { /* E362: a name told after the save: the state and the WAV rewritten with it */
                album_state_follow(e, state);
                album_rename_step(fed);
            }
        }
        if (!used) {
            album_load.written = 0;
        }
        return;
    }
    const uint32_t stored = album_load.stream >= 0 && album_load.full ? album_load.kept : used;
    if (album_load.stream >= 0 && !album_load.ending) { /* E362: the audio all sent: the recorder's name after it */
        static uint8_t name_chunk[ALBUM_TAIL_MAX] MAIN_LOOP_DATA;
        if (!album_load.tail_set) {
            const char *told = jim_services_album_told();
            jim_str_copy(album_load.saving_name, sizeof album_load.saving_name, told && !album_load.full ? told : "");
            album_load.tail_bytes = album_tail(name_chunk, album_load.saving_name);
            album_load.tail_at = 0;
            album_load.tail_set = 1;
        }
        if (album_load.tail_at < album_load.tail_bytes) {
            const int32_t took = jim_hal_store_stream(album_load.stream, name_chunk + album_load.tail_at,
                                                      album_load.tail_bytes - album_load.tail_at);
            if (took < 0) { /* no room for it: the recording without its name (past the RIFF's end what was taken) */
                album_load.tail_bytes = 0;
                album_load.saving_name[0] = 0;
            } else {
                album_load.tail_at += (uint32_t)took;
                return;
            }
        }
    }
    uint8_t h[44];
    album_header(h, stored, album_load.stream >= 0 ? album_load.tail_bytes : 0u);
    if (album_load.stream >= 0) { /* everything sent: the header and the file whole, a little a pass */
        album_load.ending = 1;
        const int r = jim_hal_store_stream_end(album_load.stream, h);
        if (r == 1) {
            return;
        }
        album_load.stream = -1;
        album_load.ending = 0;
        album_load.written = 1;
        if (r == 0) {
            jim_str_copy(album_load.wav_name, sizeof album_load.wav_name, album_load.saving_name);
        }
        jim_hal_log(r == 0 ? JIM_LOG_INFO : JIM_LOG_WARN, "album", r == 0 ? "recording saved" : "saving failed");
        if (r == 0 && album_load.saving_name[0]) {
            album_rename_log(JIM_LOG_INFO, "recording saved as ", album_load.saving_name);
        }
    } else { /* no streaming here: the recording whole, without a name (the rename streams too) */
        album_load.written = 1;
        char path[JIM_STORE_PATH_MAX + 1u];
        jim_str_copy(path, sizeof path, JIM_ALBUM_DIR "/" JIM_ALBUM_FILE);
        const int failed = used > ring_bytes || jim_hal_store_write(path, h, sizeof h, bulk, used);
        jim_hal_log(failed ? JIM_LOG_WARN : JIM_LOG_INFO, "album",
                    failed ? "the recording didn't fit in storage" : "recording saved");
        album_load.wav_name[0] = 0;
    }
    album_rename.failed_set = 0; /* a new recording: a name that failed before may be tried again */
    _Alignas(8) uint8_t saved[ALBUM_STATE_MAX]; /* the recorder's state beside it: its length, overview, name */
    const uint32_t n = e->save ? jim_module_call_save(e, state, saved, sizeof saved) : 0u;
    if (n >= 4u && stored < used) { /* storage filled: the recording is what it holds */
        for (unsigned k = 0; k < 4u; k++) {
            saved[k] = (uint8_t)((stored / 4u) >> (8u * k));
        }
        jim_module_call_load(e, state, saved, n, e->state_version);
    }
    if (n) {
        (void)jim_store_write(JIM_ALBUM_DIR, ALBUM_STATE, saved, n);
    }
    { /* E362: the name the state holds now: the one told (the recorder unnames a new recording before it ends) */
        const char *told = jim_services_album_told();
        jim_str_copy(album_load.state_name, sizeof album_load.state_name, told ? told : "");
        album_load.state_known = told != 0;
    }
    album_load.length = stored / 4u;
    album_window.first = album_window.end = 0; /* a recording that filled storage overran its ring: refilled */
    if (stored == used) {
        album_window.first = used / 4u > ring_frames ? used / 4u - ring_frames : 0u; /* the ring holds its end */
        album_window.end = used / 4u;
    }
}
