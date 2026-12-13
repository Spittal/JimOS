/*
 * The album (ADR 0010, M7; inside core/os): the recorder's recording on the storage. Its recording lives in storage
 * (streamed as it grows); the recorder's memory is a ring over it (the album service's state, E285: services.c's
 * jim_service_album, read by the recorder a few times a block): filled behind the head while recording (streamed out),
 * ahead of the playhead otherwise (read in). Main loop only; the audio path (audio.c) knows none of it: it hands over
 * the recorder it has placed.
 *
 * A recording is its WAV (the owner, 2026-12-12): no second file beside it. The file, album/recording.wav:
 *   the 44-byte header: RIFF, WAVE, fmt (PCM, stereo, 16 bits, 44.1 kHz), data
 *   the audio: the recording's length is its bytes / 4 (read back: what the header says or what the file holds of
 *           it, the smaller)
 *   LIST/INFO with INAM: the recording's name (E362), when it has one
 *   "jims": the recorder's saved state, when its save() gives one: u8 the module's id's length, the id, u16 its
 *           state_version, then what save() wrote, which the core never reads (the recorder's: its overview)
 * Read back at start from the WAV alone: the length from the data's size and the name from INAM, both given to the
 * recorder through the album service's state (frames, given; name, named); the "jims" chunk, when the recorder placed
 * has that id and state version, to its load(). A WAV with neither chunk (one copied in over USB) is read back the
 * same: its length, no name, whatever the recorder shows without a saved state. A chunk the core doesn't know is
 * skipped (a WAV is anyone's format); a file that isn't 16-bit stereo 44.1 kHz behind a plain header isn't read back.
 */
#include "album.h"

#include "albumname.h"
#include "bytes.h"
#include "modules.h"
#include "services.h"
#include "jim/hal.h"
#include "jim/store.h"

#include "sdram.h"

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
    album_load.wav_name[0] = 0; /* E362: read with the recording */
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
#define ALBUM_STATE_TAG "jims"               /* the chunk with the recorder's saved state (above) */
#define ALBUM_STATE_MAX 320u                 /* a saved state's bytes at most (the recorder's: 260) */
#define ALBUM_ID_MAX 47u                     /* a module's id in that chunk, at most */
#define ALBUM_NAME_CHUNK 40u                 /* E362: the LIST chunk with the name: 38 bytes at most */
/* the chunks after the audio, at most: the name's, then the state's (its header, the id's length, the id, the
 * version, the state, a padding byte) */
#define ALBUM_TAIL_MAX (ALBUM_NAME_CHUNK + 8u + 1u + ALBUM_ID_MAX + 2u + ALBUM_STATE_MAX + 1u)
#define ALBUM_HEAD 128u                      /* bytes of a chunk read to find what it holds */
#define ALBUM_CHUNKS 8u                      /* chunks looked at after the audio, at most */

/* The chunks after the audio, being written (a recording's end, or a rename's: never both at once, a rename runs only
 * with no recording streaming and is dropped when one begins), and a chunk being read back at start. */
_Alignas(8) static uint8_t album_chunks[ALBUM_TAIL_MAX] MAIN_LOOP_DATA;

JIM_COLD static int is_tag(const uint8_t *at, const char *tag)
{
    return at[0] == (uint8_t)tag[0] && at[1] == (uint8_t)tag[1] && at[2] == (uint8_t)tag[2] && at[3] == (uint8_t)tag[3];
}

/* E362: the recorder's name as the chunk that follows the WAV's audio: LIST, its size, INFO, then INAM with the name
 * ended by a zero, padded to an even size (RIFF's rule). Its bytes; 0 for no name (no chunk). */
JIM_COLD static uint32_t album_name_chunk(uint8_t t[ALBUM_NAME_CHUNK], const char *name)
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
    jim_put32(t + 4, list);
    jim_put32(t + 16, inam);
    for (uint32_t i = 0; i < padded; i++) {
        t[20u + i] = i < len ? (uint8_t)name[i] : 0u;
    }
    return 8u + list;
}

/* The recorder's saved state as the chunk after that (the file's layout, above): what save() gives now, behind the
 * module's id and state version. Its bytes; 0 for none (no save(), nothing saved, an id too long). */
JIM_COLD static uint32_t album_state_chunk(uint8_t *t, const jim_module *e, void *state)
{
    _Alignas(8) uint8_t saved[ALBUM_STATE_MAX];
    uint32_t id = 0;
    while (e->id && e->id[id] && id <= ALBUM_ID_MAX) {
        id++;
    }
    const uint32_t n = e->save && id && id <= ALBUM_ID_MAX ? jim_module_call_save(e, state, saved, sizeof saved) : 0u;
    if (!n || n > ALBUM_STATE_MAX) {
        return 0;
    }
    const uint32_t size = 1u + id + 2u + n;
    for (unsigned i = 0; i < 4u; i++) {
        t[i] = (uint8_t)ALBUM_STATE_TAG[i];
    }
    jim_put32(t + 4, size);
    t[8] = (uint8_t)id;
    for (uint32_t i = 0; i < id; i++) {
        t[9u + i] = (uint8_t)e->id[i];
    }
    t[9u + id] = (uint8_t)e->state_version;
    t[10u + id] = (uint8_t)(e->state_version >> 8);
    for (uint32_t i = 0; i < n; i++) {
        t[11u + id + i] = saved[i];
    }
    if (size & 1u) {
        t[8u + size] = 0u; /* RIFF's rule: an even size */
    }
    return 8u + size + (size & 1u);
}

/* Both, into album_chunks: the name's chunk ("" none), then the recorder's state's. Their bytes. */
JIM_COLD static uint32_t album_tail(const char *name, const jim_module *e, void *state)
{
    const uint32_t named = album_name_chunk(album_chunks, name);
    return named + album_state_chunk(album_chunks + named, e, state);
}

/* A plain header of what the album writes: PCM, stereo, 16 bits, 44.1 kHz, the audio right behind it. */
JIM_COLD static int album_header_ok(const uint8_t h[44])
{
    return is_tag(h, "RIFF") && is_tag(h + 8, "WAVE") && is_tag(h + 12, "fmt ") && jim_get32(h + 16) == 16u &&
           jim_get32(h + 20) == (1u | 2u << 16) && jim_get32(h + 24) == JIM_SAMPLE_RATE &&
           jim_get32(h + 32) == (4u | 16u << 16) && is_tag(h + 36, "data");
}

/* E362: the name in a LIST/INFO chunk, `n` bytes of it at `t` (its header first), into `out`. */
JIM_COLD static void album_list_name(char out[JIM_ALBUM_NAME_MAX + 1u], const uint8_t *t, uint32_t n)
{
    if (n < 12u || !is_tag(t + 8, "INFO")) {
        return;
    }
    const uint32_t list = jim_get32(t + 4), end = list < n - 8u ? 8u + list : n;
    for (uint32_t at = 12u; at + 8u <= end;) {
        const uint32_t size = jim_get32(t + at + 4u);
        if (is_tag(t + at, "INAM")) {
            jim_album_name_clean(out, (const char *)(t + at + 8u), size < end - at - 8u ? size : end - at - 8u);
            return;
        }
        if (size > end) {
            break;
        }
        at += 8u + size + (size & 1u);
    }
}

/* The recorder's saved state in a "jims" chunk at byte `at` of the file, `n` bytes of it at `t`: given to the
 * recorder's load() when the chunk names its id and state version and holds a whole state. 1 if it loaded. */
JIM_COLD static int album_state_back(const jim_module *e, void *state, uint32_t at, uint8_t *t, uint32_t n)
{
    const uint32_t size = jim_get32(t + 4), id = n > 8u ? t[8] : 0u;
    if (!e->load || !e->id || !id || id > ALBUM_ID_MAX || n < 11u + id || size < 3u + id ||
        size - 3u - id > ALBUM_STATE_MAX) {
        return 0;
    }
    for (uint32_t i = 0; i < id; i++) {
        if (!e->id[i] || e->id[i] != (char)t[9u + i]) {
            return 0; /* another module's state */
        }
    }
    if (e->id[id]) {
        return 0;
    }
    const uint32_t version = (uint32_t)t[9u + id] | (uint32_t)t[10u + id] << 8, bytes = size - 3u - id;
    if (version != e->state_version || !bytes) {
        return 0;
    }
    /* the state alone, at the buffer's start (aligned as a module may expect what it saved) */
    if (jim_store_read(JIM_ALBUM_DIR, JIM_ALBUM_FILE, at + 11u + id, t, bytes) != (int32_t)bytes) {
        return 0;
    }
    return jim_module_call_load(e, state, t, bytes, e->state_version) == 0;
}

/* The recording's file's size as the storage lists it (the header was read from it: it is there, 44 bytes at least).
 * A storage that doesn't list it: no limit, the header is believed. */
JIM_COLD static uint32_t album_file_bytes(void)
{
    char name[JIM_STORE_NAME_MAX + 1u];
    uint32_t bytes = 0;
    for (unsigned i = 0; jim_store_list(JIM_ALBUM_DIR, i, name, &bytes) == 0; i++) {
        if (jim_str_equal(name, JIM_ALBUM_FILE)) {
            return bytes < 44u ? 44u : bytes;
        }
    }
    return 0xFFFFFFFFu;
}

/* At start: the recording read back from its WAV alone (the file's layout, above): the length from the audio's size,
 * the name from INAM, the recorder's saved state from its chunk, if it is there and this recorder's. 1 if still
 * waiting for storage. */
JIM_COLD static int album_read_back(const jim_module *e, void *state)
{
    uint8_t h[44];
    const int32_t wav = jim_store_read(JIM_ALBUM_DIR, JIM_ALBUM_FILE, 0, h, sizeof h);
    if (wav == -2) {
        return 1; /* the storage still mounting */
    }
    if (wav != (int32_t)sizeof h) {
        if (wav >= 0) {
            jim_hal_log(JIM_LOG_WARN, "album", "a file shorter than a WAV's header: no recording");
        }
        return 0; /* no recording */
    }
    /* The audio is what the header says and the file holds: the smaller. A header may claim more than is there (a
     * copy cut short, a writer that never came back to its header): taken at its word, playback waited at the real
     * end for audio that never came, and the page showed the length claimed. The file's size is asked once, here; a
     * failed read later never shortens the recording (it may be the storage's trouble, not the file's). */
    const uint32_t said = jim_get32(h + 40), held = album_file_bytes() - 44u;
    const uint32_t data = said < held ? said : held, frames = data / 4u;
    if (!album_header_ok(h) || !frames) {
        jim_hal_log(JIM_LOG_WARN, "album", "a recording that isn't a plain 16-bit stereo 44.1 kHz WAV: not read back");
        return 0;
    }
    if (said > held) {
        char line[96], num[12];
        jim_str_copy(line, sizeof line, "the WAV's header says ");
        jim_decimal(num, (int32_t)said);
        jim_str_append(line, sizeof line, num);
        jim_str_append(line, sizeof line, " bytes of audio, the file holds ");
        jim_decimal(num, (int32_t)held);
        jim_str_append(line, sizeof line, num);
        jim_str_append(line, sizeof line, ": read as ");
        jim_str_append(line, sizeof line, num);
        jim_hal_log(JIM_LOG_WARN, "album", line);
    }
    int stated = 0;
    uint32_t at = 44u + data + (data & 1u);
    album_load.wav_name[0] = 0;
    for (unsigned k = 0; k < ALBUM_CHUNKS && at >= 44u; k++) {
        uint8_t *t = album_chunks;
        const int32_t n = jim_store_read(JIM_ALBUM_DIR, JIM_ALBUM_FILE, at, t, ALBUM_HEAD);
        if (n < 8) {
            break; /* the file's end */
        }
        const uint32_t size = jim_get32(t + 4), next = at + 8u + size + (size & 1u);
        if (is_tag(t, "LIST")) {
            if (!album_load.wav_name[0]) {
                album_list_name(album_load.wav_name, t, (uint32_t)n); /* E362: the name it holds */
            }
        } else if (is_tag(t, ALBUM_STATE_TAG) && !stated) {
            stated = album_state_back(e, state, at, t, (uint32_t)n);
        }
        if (next <= at) {
            break; /* a size that wraps: not a chunk */
        }
        at = next;
    }
    /* the length and the name to the recorder, through the album service's state: it takes them in its main loop */
    album_load.length = frames;
    album_window.frames = frames;
    album_window.given++;
    if (album_load.wav_name[0]) {
        jim_str_copy(album_window.name, sizeof album_window.name, album_load.wav_name);
        album_window.named++;
    }
    char line[64], num[12];
    jim_str_copy(line, sizeof line, "recording read back: frames ");
    jim_decimal(num, (int32_t)frames);
    jim_str_append(line, sizeof line, num);
    jim_str_append(line, sizeof line, stated ? "" : ", no saved state");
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
    uint32_t data, copied, have, at, tail_bytes, tail_at; /* its tail: album_chunks */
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

/* A step: started when the name told differs from the WAV's, a piece copied, or its end. `fed`: playback read this
 * pass, so no piece is read (one storage read a pass). The new file's chunks after the audio are made as a
 * recording's are: the name, then the recorder's state as it saves it now. */
JIM_COLD static void album_rename_step(const jim_module *e, void *state, int fed)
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
        if (jim_store_read(JIM_ALBUM_DIR, JIM_ALBUM_FILE, 0, h, sizeof h) != (int32_t)sizeof h || !album_header_ok(h)) {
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
        album_rename.data = album_load.length * 4u; /* the audio as read back: what the file holds of what it says */
        album_rename.copied = album_rename.have = album_rename.at = album_rename.tail_at = 0;
        album_rename.tail_bytes = album_tail(album_rename.name, e, state);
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
    if (album_rename.tail_at < album_rename.tail_bytes) { /* the audio all there: the chunks after it */
        const int32_t took = jim_hal_store_stream(0, album_chunks + album_rename.tail_at,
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

/* Every main-loop pass: the album. At start the recording read back; while recording, the audio out of the ring to
 * storage as it comes (the owner: saved as it records, up to a side; ADR 0010), then its end: the name's chunk, the
 * recorder's state's, the header; otherwise the ring kept full around the playhead. Without streaming (a platform may
 * not have it) the recording is what fits the memory, written whole once stopped: the audio alone. */
JIM_COLD void jim_album_step(const jim_module *e, void *state, uint8_t *bulk, uint32_t bulk_bytes)
{
    const uint32_t ring_frames = bulk_bytes / 4u, ring_bytes = ring_frames * 4u;
    if (!e || !bulk || album_load.module != e) {
        album_rename_drop("renaming left, the recorder gone: "); /* E362 */
        return; /* no recorder, or not put the way that sets the album up (album_load's fields are set then) */
    }
    const uint32_t growing = e->bulk_recording ? jim_module_call_bulk_recording(e, state) : 0u;
    if (album_load.pending) {
        if (growing) {
            album_load.pending = 0; /* recording before the storage was ready: the old recording is being replaced */
        } else {
            if (!album_read_back(e, state)) {
                album_load.pending = 0;
            }
            return;
        }
    }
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
            if (album_load.stream < 0) { /* E362: a name told after the save: the WAV rewritten with it */
                album_rename_step(e, state, fed);
            }
        }
        if (!used) {
            album_load.written = 0;
        }
        return;
    }
    const uint32_t stored = album_load.stream >= 0 && album_load.full ? album_load.kept : used;
    if (album_load.stream >= 0 && !album_load.ending) { /* the audio all sent: the name (E362) and the state after it */
        if (!album_load.tail_set) {
            const char *told = jim_services_album_told();
            jim_str_copy(album_load.saving_name, sizeof album_load.saving_name, told && !album_load.full ? told : "");
            /* storage full: the audio alone (the recording is shorter than the state the recorder would save) */
            album_load.tail_bytes = album_load.full ? 0u : album_tail(album_load.saving_name, e, state);
            album_load.tail_at = 0;
            album_load.tail_set = 1;
        }
        if (album_load.tail_at < album_load.tail_bytes) {
            const int32_t took = jim_hal_store_stream(album_load.stream, album_chunks + album_load.tail_at,
                                                      album_load.tail_bytes - album_load.tail_at);
            if (took < 0) { /* no room for them: the audio alone (past the RIFF's end what was taken) */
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
    } else { /* no streaming here: the audio whole, no chunk after it (the rename streams too) */
        album_load.written = 1;
        char path[JIM_STORE_PATH_MAX + 1u];
        jim_str_copy(path, sizeof path, JIM_ALBUM_DIR "/" JIM_ALBUM_FILE);
        const int failed = used > ring_bytes || jim_hal_store_write(path, h, sizeof h, bulk, used);
        jim_hal_log(failed ? JIM_LOG_WARN : JIM_LOG_INFO, "album",
                    failed ? "the recording didn't fit in storage" : "recording saved");
        album_load.wav_name[0] = 0;
    }
    album_rename.failed_set = 0; /* a new recording: a name that failed before may be tried again */
    album_window.frames = stored / 4u;
    if (stored < used) { /* storage filled: the recording is what it holds, and the recorder is told its length */
        album_window.given++;
    }
    album_load.length = stored / 4u;
    album_window.first = album_window.end = 0; /* a recording that filled storage overran its ring: refilled */
    if (stored == used) {
        album_window.first = used / 4u > ring_frames ? used / 4u - ring_frames : 0u; /* the ring holds its end */
        album_window.end = used / 4u;
    }
}
