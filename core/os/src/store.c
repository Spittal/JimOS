/* Storage for the core and the sample library (jim/store.h, ADR 0009). Main loop only: JIM_COLD. */
#include "jim/store.h"

#include "song.h"

#include "jim/gfx.h"
#include "jim/hal.h"
#include "jim/module.h"

JIM_COLD int jim_store_name_ok(const char *name)
{
    if (!name || !name[0] || name[0] == '.') {
        return 0;
    }
    unsigned n = 0;
    for (; name[n]; n++) {
        const char c = name[n];
        const int ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == ' ' || c == '.' || c == '_' ||
                       c == '-';
        if (!ok || n >= JIM_STORE_NAME_MAX) {
            return 0;
        }
    }
    return 1;
}

/* `dir` checked (names joined by '/'), then `dir/name` into `path`; 0, or -1. A null name: the directory alone. */
JIM_COLD static int join(char path[JIM_STORE_PATH_MAX + 1u], const char *dir, const char *name)
{
    if (!dir || !dir[0] || (name && !jim_store_name_ok(name))) {
        return -1;
    }
    char part[JIM_STORE_NAME_MAX + 2u];
    unsigned p = 0, at = 0;
    for (unsigned i = 0;; i++) { /* each part of the directory a valid name */
        const char c = dir[i];
        if (c == '/' || c == 0) {
            part[p] = 0;
            if (!jim_store_name_ok(part)) {
                return -1;
            }
            p = 0;
            if (!c) {
                break;
            }
        } else if (p > JIM_STORE_NAME_MAX) {
            return -1;
        } else {
            part[p++] = c;
        }
        if (at >= JIM_STORE_PATH_MAX) {
            return -1;
        }
        path[at++] = c;
    }
    path[at] = 0;
    if (name) {
        if (at + 1u + JIM_STORE_NAME_MAX > JIM_STORE_PATH_MAX) {
            return -1;
        }
        jim_str_append(path, JIM_STORE_PATH_MAX + 1u, "/");
        jim_str_append(path, JIM_STORE_PATH_MAX + 1u, name);
    }
    return 0;
}

JIM_COLD int jim_store_list(const char *dir, unsigned index, char name[JIM_STORE_NAME_MAX + 1u], uint32_t *bytes)
{
    char path[JIM_STORE_PATH_MAX + 1u];
    if (join(path, dir, 0)) {
        return -1;
    }
    /* the HAL lists directories too, and names the core never writes (cut to fit): the `index`-th of the files */
    char entry[JIM_STORE_NAME_MAX + 2u];
    uint32_t size = 0;
    int is_dir = 0;
    for (uint32_t i = 0; jim_hal_store_list(path, i, entry, sizeof entry, &size, &is_dir) == 0; i++) {
        if (is_dir || !jim_store_name_ok(entry)) {
            continue;
        }
        if (index-- == 0) {
            jim_str_copy(name, JIM_STORE_NAME_MAX + 1u, entry);
            if (bytes) {
                *bytes = size;
            }
            return 0;
        }
    }
    return -1;
}

JIM_COLD int32_t jim_store_read(const char *dir, const char *name, uint32_t offset, void *buf, uint32_t max)
{
    char path[JIM_STORE_PATH_MAX + 1u];
    return join(path, dir, name) ? -1 : jim_hal_store_read(path, offset, buf, max);
}

JIM_COLD int jim_store_write(const char *dir, const char *name, const void *buf, uint32_t bytes)
{
    char path[JIM_STORE_PATH_MAX + 1u];
    return join(path, dir, name) ? -1 : jim_store_write_path(path, buf, bytes);
}

JIM_COLD int jim_store_remove(const char *dir, const char *name)
{
    char path[JIM_STORE_PATH_MAX + 1u];
    return join(path, dir, name) ? -1 : jim_store_remove_path(path);
}


/* ---- the sample library (ADR 0011, E139): every audio file on the drive, where it is ---- */

/* Main-loop data off L1: in SDRAM on the unit (not loaded, not zeroed: each written before it is read). */
#if defined(__bfin__)
#define SLOW __attribute__((section(".sdram")))
#else
#define SLOW
#endif

#define FILE_NAME_MAX 40u /* a file's own name, its extension included: longer ones are left out */
/* A sample's id: the walk's count (21 bits) above its file's place in the index (10 bits: JIM_SAMPLES_FILES_MAX). */
#define ID_FILE_BITS 10u
#define ID_WALKS 0x1FFFFFu
_Static_assert(JIM_SAMPLES_FILES_MAX <= (1u << ID_FILE_BITS), "a file's place fits its id");
#define DEPTH 8u          /* directories deep */
#define STEP_ENTRIES 24u  /* listed a step (the listing is in memory on the unit: cheap after a directory's first) */
#define STEP_HEADERS 2u   /* WAV or AIFF headers read a step: a page each on the unit, about 0.3 ms */
#define POLL_MS 500u      /* how often the storage is asked whether its files changed */
#define MIN_BYTES 64u     /* smaller files are placeholders */
#define PIECE 8192u       /* a converted read's tail, through scratch (stereo or big-endian; E149) */

enum { KIND_NONE, KIND_RAW, KIND_WAV, KIND_AIFF };

typedef struct sample_info {
    uint32_t data_at, frames; /* frames: 0xFFFFFFFF if unknown (a .raw read by path: to its end) */
    uint8_t channels, swap;   /* swap: big-endian samples */
} sample_info;

typedef struct file_rec {
    char name[FILE_NAME_MAX + 1u];
    uint32_t bytes, frames;
} file_rec;

typedef struct folder_rec {
    char path[JIM_SAMPLE_PATH_MAX + 1u];
    uint16_t first, count;
    uint32_t bytes;
} folder_rec;

typedef struct lib_index {
    uint16_t folders, files;
    folder_rec folder[JIM_SAMPLES_FOLDERS_MAX];
    file_rec file[JIM_SAMPLES_FILES_MAX];
} lib_index;

/* Two: the one shown, and the one a walk is building (shown when complete, so rows never vanish while it walks). */
static lib_index indices[2] SLOW;
static struct {
    char path[JIM_SAMPLE_PATH_MAX + 1u];
    uint32_t at;   /* the next entry to list */
    uint8_t phase; /* 0: its files; 1: its directories, each walked in turn */
} stack[DEPTH] SLOW;
static struct {
    char path[JIM_SAMPLE_PATH_MAX + 1u];
    sample_info info;
} cache SLOW; /* the last sample read's header */
static uint8_t scratch[PIECE] SLOW;

static struct {
    uint8_t shown, have, walking, depth, dirty, cached;
    int16_t open_folder; /* the folder record the top directory's files go in, -1: none yet */
    uint32_t changes;    /* the storage's count of changes when the walk began */
    uint32_t steps;      /* this walk's, for the log */
    uint32_t next_poll;
    uint32_t walks; /* complete walks shown: a sample's id carries it (jim_samples_path) */
} walk; /* small, zeroed at start */

JIM_COLD static unsigned length(const char *s)
{
    unsigned n = 0;
    while (s[n]) {
        n++;
    }
    return n;
}

JIM_COLD static char lower(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

/* The kind of audio a name says, by its extension (any case), and where the extension starts. */
JIM_COLD static int kind_of(const char *name, unsigned *stem)
{
    static const struct {
        const char *ext;
        int kind;
    } exts[] = { { ".wav", KIND_WAV }, { ".raw", KIND_RAW }, { ".aif", KIND_AIFF }, { ".aiff", KIND_AIFF } };
    const unsigned n = length(name);
    for (unsigned e = 0; e < sizeof exts / sizeof exts[0]; e++) {
        const unsigned k = length(exts[e].ext);
        if (n <= k) {
            continue;
        }
        unsigned i = 0;
        while (i < k && lower(name[n - k + i]) == exts[e].ext[i]) {
            i++;
        }
        if (i == k) {
            if (stem) {
                *stem = n - k;
            }
            return exts[e].kind;
        }
    }
    return KIND_NONE;
}

/* E393 (the audit's 8): the files the core writes itself (a sound saved, the live setup, the album's state, a module's
 * own file) change the storage's count like anyone's, and each change set the modules folder's scan and the library's
 * walk going for nothing: neither lists such a file. Counted here by who could care, and taken off the count each
 * compares (as the song's are, E302): `modules` is every own change outside modules/, `library` every own change
 * the library doesn't list (in a folder it doesn't walk, or no audio file by its name). */
static struct {
    uint32_t modules, library;
} own;

JIM_COLD static uint32_t changes_now(void)
{
    jim_storage_info info;
    return jim_hal_storage_info(&info) == 0 ? info.changes : 0u;
}

JIM_COLD static int under(const char *path, const char *top)
{
    unsigned i = 0;
    while (top[i] && path[i] == top[i]) {
        i++;
    }
    return !top[i] && (path[i] == '/' || !path[i]);
}

JIM_COLD static void own_count(const char *path, uint32_t changes)
{
    const int in_modules = under(path, "modules");
    unsigned last = 0;
    for (unsigned i = 0; path[i]; i++) {
        if (path[i] == '/') {
            last = i + 1u;
        }
    }
    if (!in_modules) {
        own.modules += changes;
    }
    if (in_modules || under(path, "system") || under(path, "tape") || !kind_of(path + last, 0)) {
        own.library += changes;
    }
}

JIM_COLD int jim_store_write_path(const char *path, const void *buf, uint32_t bytes)
{
    const uint32_t before = changes_now();
    const int r = jim_hal_store_write(path, buf, bytes, 0, 0);
    own_count(path, changes_now() - before);
    return r;
}

JIM_COLD int jim_store_remove_path(const char *path)
{
    const uint32_t before = changes_now();
    const int r = jim_hal_store_remove(path);
    own_count(path, changes_now() - before);
    return r;
}

JIM_COLD uint32_t jim_store_own_changes(int library)
{
    return library ? own.library : own.modules;
}

/* A name the library shows: printable ASCII, not hidden, no '/'. */
JIM_COLD static int shown_name(const char *name)
{
    if (!name[0] || name[0] == '.') {
        return 0;
    }
    for (unsigned i = 0; name[i]; i++) {
        if (name[i] < ' ' || name[i] > '~' || name[i] == '/') {
            return 0;
        }
    }
    return 1;
}

/* `dir`/`name` into `out` ("" the root: `name` alone); 0, or -1 if it doesn't fit. */
JIM_COLD static int path_of(char out[JIM_SAMPLE_PATH_MAX + 1u], const char *dir, const char *name)
{
    const unsigned d = length(dir), n = length(name);
    if ((d ? d + 1u : 0u) + n > JIM_SAMPLE_PATH_MAX) {
        return -1;
    }
    jim_str_copy(out, JIM_SAMPLE_PATH_MAX + 1, dir);
    if (d) {
        jim_str_append(out, JIM_SAMPLE_PATH_MAX + 1, "/");
    }
    jim_str_append(out, JIM_SAMPLE_PATH_MAX + 1, name);
    return 0;
}

JIM_COLD static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

JIM_COLD static uint32_t le16(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8;
}

JIM_COLD static uint32_t be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | (uint32_t)p[3];
}

JIM_COLD static uint32_t be16(const uint8_t *p)
{
    return (uint32_t)p[0] << 8 | (uint32_t)p[1];
}

/* `n` bytes at `at`: 0, -1 (short, or none), -2 (not ready). */
JIM_COLD static int exactly(const char *path, uint32_t at, uint8_t *into, uint32_t n)
{
    const int32_t got = jim_hal_store_read(path, at, into, n);
    return got == -2 ? -2 : got == (int32_t)n ? 0 : -1;
}

/* A WAV's format and data: RIFF, 16-bit PCM, 44.1 kHz, mono or stereo. 0, -1, -2. */
JIM_COLD static int probe_wav(const char *path, sample_info *info)
{
    uint8_t h[24];
    int r = exactly(path, 0, h, 12);
    if (r) {
        return r;
    }
    if (le32(h) != 0x46464952u || le32(h + 8) != 0x45564157u) {
        return -1; /* not "RIFF....WAVE" */
    }
    int format_ok = 0;
    uint32_t at = 12;
    for (int chunks = 0; chunks < 32; chunks++) {
        if ((r = exactly(path, at, h, 8)) != 0) {
            return r;
        }
        const uint32_t id = le32(h), size = le32(h + 4);
        if (id == 0x20746D66u) { /* "fmt " */
            if (size < 16u) {
                return -1;
            }
            if ((r = exactly(path, at + 8u, h + 8, 16)) != 0) {
                return r;
            }
            info->channels = (uint8_t)le16(h + 10);
            format_ok = le16(h + 8) == 1u && (info->channels == 1u || info->channels == 2u) &&
                        le32(h + 12) == JIM_SAMPLE_RATE && le16(h + 22) == 16u;
        } else if (id == 0x61746164u) { /* "data" */
            if (!format_ok) {
                return -1;
            }
            info->data_at = at + 8u;
            info->frames = size / (2u * info->channels);
            info->swap = 0;
            return 0;
        }
        if (size > 0x7FFFFFFFu) {
            return -1;
        }
        at += 8u + size + (size & 1u);
    }
    return -1;
}

/* An AIFF's (or uncompressed AIFF-C's) format and data: 16-bit, 44.1 kHz, mono or stereo. 0, -1, -2. */
JIM_COLD static int probe_aiff(const char *path, sample_info *info)
{
    static const uint8_t rate[10] = { 0x40, 0x0E, 0xAC, 0x44, 0, 0, 0, 0, 0, 0 }; /* 44100 as an 80-bit float */
    uint8_t h[32];
    int r = exactly(path, 0, h, 12);
    if (r) {
        return r;
    }
    const uint32_t form = be32(h + 8);
    if (be32(h) != 0x464F524Du || (form != 0x41494646u && form != 0x41494643u)) {
        return -1; /* not "FORM....AIFF" or "AIFC" */
    }
    int format_ok = 0;
    uint32_t at = 12;
    for (int chunks = 0; chunks < 32; chunks++) {
        if ((r = exactly(path, at, h, 8)) != 0) {
            return r;
        }
        const uint32_t id = be32(h), size = be32(h + 4);
        if (id == 0x434F4D4Du) { /* "COMM" */
            const uint32_t want = form == 0x41494643u ? 22u : 18u;
            if (size < want) {
                return -1;
            }
            if ((r = exactly(path, at + 8u, h + 8, want)) != 0) {
                return r;
            }
            info->channels = (uint8_t)be16(h + 8);
            info->frames = be32(h + 10);
            int same_rate = 1;
            for (unsigned i = 0; i < 10u; i++) {
                same_rate &= h[16u + i] == rate[i];
            }
            const uint32_t compression = form == 0x41494643u ? be32(h + 26) : 0x4E4F4E45u; /* "NONE" */
            info->swap = compression != 0x736F7774u; /* "sowt": little-endian */
            format_ok = (info->channels == 1u || info->channels == 2u) && be16(h + 14) == 16u && same_rate &&
                        (compression == 0x4E4F4E45u || compression == 0x736F7774u);
        } else if (id == 0x53534E44u) { /* "SSND" */
            if (!format_ok || (r = exactly(path, at + 8u, h + 8, 4)) != 0) {
                return r ? r : -1;
            }
            info->data_at = at + 16u + be32(h + 8);
            const uint32_t room = size >= 8u + be32(h + 8) ? (size - 8u - be32(h + 8)) / (2u * info->channels) : 0u;
            info->frames = room < info->frames ? room : info->frames;
            return 0;
        }
        if (size > 0x7FFFFFFFu) {
            return -1;
        }
        at += 8u + size + (size & 1u);
    }
    return -1;
}

/* The sample's format and where its frames are: 0, -1 (not a sample), -2 (not ready). `bytes`: its size if known. */
JIM_COLD static int probe(const char *path, int kind, uint32_t bytes, sample_info *info)
{
    if (kind == KIND_RAW) {
        info->data_at = 0;
        info->frames = bytes ? bytes / 2u : 0xFFFFFFFFu;
        info->channels = 1;
        info->swap = 0;
        return 0;
    }
    return kind == KIND_WAV ? probe_wav(path, info) : kind == KIND_AIFF ? probe_aiff(path, info) : -1;
}

JIM_COLD static const lib_index *shown(void)
{
    return walk.have ? &indices[walk.shown] : 0;
}

/* The walk done: JimOS's own folder first, then it is shown. */
JIM_COLD static void walk_done(void)
{
    lib_index *x = &indices[!walk.shown];
    for (unsigned f = 1; f < x->folders; f++) {
        if (jim_str_equal(x->folder[f].path, JIM_SAMPLES_DIR)) {
            const folder_rec ours = x->folder[f];
            for (unsigned g = f; g > 0; g--) {
                x->folder[g] = x->folder[g - 1u];
            }
            x->folder[0] = ours;
            break;
        }
    }
    walk.shown = (uint8_t)!walk.shown;
    walk.have = 1;
    walk.walks++;
    walk.walking = 0;
    walk.cached = 0;
    char line[64], n[12];
    jim_str_copy(line, sizeof line, "library: folders ");
    jim_decimal(n, x->folders);
    jim_str_append(line, sizeof line, n);
    jim_str_append(line, sizeof line, ", samples ");
    jim_decimal(n, x->files);
    jim_str_append(line, sizeof line, n);
    jim_str_append(line, sizeof line, ", steps ");
    jim_decimal(n, (int32_t)walk.steps);
    jim_str_append(line, sizeof line, n);
    jim_hal_log(JIM_LOG_INFO, "samples", line);
}

/* A file into the index being built, in the top directory's folder (made with its first file). */
JIM_COLD static void add_file(const char *name, uint32_t bytes, uint32_t frames)
{
    lib_index *x = &indices[!walk.shown];
    if (x->files >= JIM_SAMPLES_FILES_MAX) {
        return;
    }
    if (walk.open_folder < 0) {
        if (x->folders >= JIM_SAMPLES_FOLDERS_MAX) {
            return;
        }
        folder_rec *f = &x->folder[x->folders];
        jim_str_copy(f->path, sizeof f->path, stack[walk.depth - 1u].path);
        f->first = x->files;
        f->count = 0;
        f->bytes = 0;
        walk.open_folder = (int16_t)x->folders++;
    }
    folder_rec *f = &x->folder[walk.open_folder];
    file_rec *r = &x->file[x->files++];
    jim_str_copy(r->name, sizeof r->name, name);
    r->bytes = bytes;
    r->frames = frames;
    f->count++;
    f->bytes += bytes;
}

/* One step of the walk: the top directory's entries, up to a step's worth; into a child, or back up, ends the step. */
JIM_COLD static void walk_step(void)
{
    const unsigned top = walk.depth - 1u;
    unsigned headers = 0;
    for (unsigned entries = 0; entries < STEP_ENTRIES; entries++) {
        char name[64];
        uint32_t bytes = 0;
        int is_dir = 0;
        if (jim_hal_store_list(stack[top].path, stack[top].at, name, sizeof name, &bytes, &is_dir) != 0) {
            if (stack[top].phase == 0) { /* its files done: now its directories, from the first */
                stack[top].phase = 1;
                stack[top].at = 0;
                walk.open_folder = -1;
            } else if (--walk.depth == 0) {
                walk_done();
            }
            return;
        }
        const unsigned n = length(name);
        if (!shown_name(name) || n + 1u >= sizeof name || (stack[top].phase == 0) == (is_dir != 0)) {
            stack[top].at++; /* hidden, cut short, or for the other phase */
            continue;
        }
        if (stack[top].phase == 1 && !stack[top].path[0] &&
            (jim_str_equal(name, "modules") || jim_str_equal(name, "system") || jim_str_equal(name, "tape"))) {
            stack[top].at++; /* ADR 0018: JimOS's module files and its seed record, never audio: not walked; E302:
                              * nor the multitrack's song (thousands of chunks, no file a sample) */
            continue;
        }
        if (stack[top].phase == 1) { /* a directory: walked now, this one's next entry after it */
            stack[top].at++;
            if (walk.depth < DEPTH && path_of(stack[walk.depth].path, stack[top].path, name) == 0) {
                stack[walk.depth].at = 0;
                stack[walk.depth].phase = 0;
                walk.depth++;
                walk.open_folder = -1;
                return;
            }
            continue;
        }
        const int kind = kind_of(name, 0);
        char path[JIM_SAMPLE_PATH_MAX + 1u];
        if (!kind || bytes < MIN_BYTES || n > FILE_NAME_MAX || path_of(path, stack[top].path, name)) {
            stack[top].at++;
            continue;
        }
        sample_info info;
        if (kind != KIND_RAW && headers++ == STEP_HEADERS) {
            return; /* this one next step */
        }
        const int r = probe(path, kind, bytes, &info);
        if (r == -2) {
            return; /* the storage isn't ready: this one again later */
        }
        if (r == 0 && info.frames) {
            add_file(name, bytes, info.frames);
        }
        stack[top].at++;
    }
}

JIM_COLD void jim_samples_step(uint32_t now_ms)
{
    if (walk.walking) {
        walk.steps++;
        walk_step();
        return;
    }
    if (walk.have && !walk.dirty && (int32_t)(now_ms - walk.next_poll) < 0) {
        return; /* (until the first walk, asked every pass: the library is wanted as soon as the drive is ready) */
    }
    walk.next_poll = now_ms + POLL_MS;
    jim_storage_info info;
    if (jim_hal_storage_info(&info) != 0 || !info.ready) {
        return;
    }
    /* E302: the tape's chunks aren't the library's (E301: a walk a chunk); E393: nor the core's other files */
    info.changes -= jim_song_own_changes() + jim_store_own_changes(1);
    if (walk.have && !walk.dirty && info.changes == walk.changes) {
        return;
    }
    walk.walking = 1; /* from the root, into the index not shown */
    walk.dirty = 0;
    walk.changes = info.changes;
    lib_index *x = &indices[!walk.shown];
    x->folders = x->files = 0;
    stack[0].path[0] = 0;
    stack[0].at = 0;
    stack[0].phase = 0;
    walk.depth = 1;
    walk.open_folder = -1;
    walk.steps = 1;
    walk_step();
}

JIM_COLD int jim_samples_indexing(void)
{
    jim_storage_info info;
    return walk.walking || (!walk.have && jim_hal_storage_info(&info) == 0); /* walking, or the drive still mounting */
}

JIM_COLD static int folder_index(const lib_index *x, const char *folder)
{
    for (unsigned f = 0; x && f < x->folders; f++) {
        if (jim_str_equal(x->folder[f].path, folder)) {
            return (int)f;
        }
    }
    return -1;
}

JIM_COLD int32_t jim_samples_count(const char *folder)
{
    const lib_index *x = shown();
    if (!folder || !folder[0]) {
        return x ? x->folders : 0;
    }
    const int f = folder_index(x, folder);
    return f < 0 ? -1 : x->folder[f].count;
}

JIM_COLD int jim_samples_entry(const char *folder, uint32_t index, jim_sample_entry *out)
{
    const lib_index *x = shown();
    if (!x || !out) {
        return -1;
    }
    if (!folder || !folder[0]) {
        if (index >= x->folders) {
            return -1;
        }
        const folder_rec *f = &x->folder[index];
        jim_str_copy(out->path, sizeof out->path, f->path);
        jim_str_copy(out->name, sizeof out->name, f->path);
        out->bytes = f->bytes;
        out->frames = f->count;
        out->folder = 1;
        out->id = -1;
        return 0;
    }
    const int f = folder_index(x, folder);
    if (f < 0 || index >= x->folder[f].count) {
        return -1;
    }
    const file_rec *r = &x->file[x->folder[f].first + index];
    if (path_of(out->path, x->folder[f].path, r->name)) {
        return -1;
    }
    unsigned stem = length(r->name);
    (void)kind_of(r->name, &stem);
    jim_str_copy(out->name, (int)(stem + 1u < sizeof out->name ? stem + 1u : sizeof out->name), r->name);
    out->bytes = r->bytes;
    out->frames = r->frames;
    out->folder = 0;
    out->id = (int32_t)(((walk.walks & ID_WALKS) << ID_FILE_BITS) | (x->folder[f].first + index));
    return 0;
}

JIM_COLD int jim_samples_path(int32_t id, char *path, uint32_t max)
{
    const lib_index *x = shown();
    if (!x || id < 0 || ((uint32_t)id >> ID_FILE_BITS) != (walk.walks & ID_WALKS)) {
        return -1; /* none, or from another walk: the drive changed */
    }
    const uint32_t i = (uint32_t)id & ((1u << ID_FILE_BITS) - 1u);
    for (unsigned f = 0; f < x->folders; f++) {
        if (i >= x->folder[f].first && i < x->folder[f].first + x->folder[f].count) {
            char p[JIM_SAMPLE_PATH_MAX + 1u];
            if (path_of(p, x->folder[f].path, x->file[i].name) || length(p) + 1u > max) {
                return -1;
            }
            jim_str_copy(path, (int)max, p);
            return 0;
        }
    }
    return -1;
}

JIM_COLD int32_t jim_samples_read(const char *path, uint32_t frame, void *into, uint32_t max_bytes)
{
    const int kind = path ? kind_of(path, 0) : KIND_NONE;
    if (!kind || length(path) > JIM_SAMPLE_PATH_MAX) {
        return -1;
    }
    if (!walk.cached || !jim_str_equal(cache.path, path)) {
        walk.cached = 0;
        const int r = probe(path, kind, 0, &cache.info);
        if (r) {
            return r;
        }
        jim_str_copy(cache.path, sizeof cache.path, path);
        walk.cached = 1;
    }
    const sample_info *info = &cache.info;
    if (frame >= info->frames) {
        return 0;
    }
    uint32_t n = max_bytes / 2u;
    n = n < info->frames - frame ? n : info->frames - frame;
    const uint32_t width = 2u * info->channels;
    if (info->channels == 1u && !info->swap) { /* as it is on the drive */
        const int32_t got = jim_hal_store_read(path, info->data_at + frame * 2u, into, n * 2u);
        return got < 0 ? got : got & ~1;
    }
    /* E149: converted in place: the frames' raw bytes read straight into what is left of `into`, then narrowed
     * forward (frame i's output, at byte 2i, never passes frame i's input, at byte width * i), so a piece is a few
     * large reads (one for mono) instead of one per 2 KB (32 for a library piece, each crossing NAND pages: 51 ms on
     * the unit for 64 KB). Only the last frames, whose raw bytes don't fit what is left, go through `scratch`. */
    int16_t *out = into;
    uint32_t done = 0;
    while (done < n) {
        const uint32_t room = (n - done) * 2u; /* output bytes left, where the raw bytes go */
        uint32_t k = room / width;
        uint8_t *raw = (uint8_t *)(out + done);
        if (k * width < PIECE) { /* small: through scratch */
            k = PIECE / width;
            raw = scratch;
        }
        k = k < n - done ? k : n - done;
        const int32_t got = jim_hal_store_read(path, info->data_at + (frame + done) * width, raw, k * width);
        if (got < 0) {
            return done ? (int32_t)(done * 2u) : got;
        }
        const uint32_t whole = (uint32_t)got / width;
        for (uint32_t i = 0; i < whole; i++) {
            const uint8_t *b = raw + i * width;
            int32_t v = (int16_t)(info->swap ? be16(b) : le16(b));
            if (info->channels == 2u) {
                v = (v + (int16_t)(info->swap ? be16(b + 2) : le16(b + 2))) >> 1;
            }
            out[done + i] = (int16_t)v;
        }
        done += whole;
        if (whole < k) {
            break;
        }
    }
    return (int32_t)(done * 2u);
}

JIM_COLD static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

JIM_COLD int jim_samples_add(const void *frames, uint32_t bytes, char *path, uint32_t path_max)
{
    char stem[16], file[JIM_STORE_NAME_MAX + 1u], probe_byte[4];
    for (unsigned n = 1; n <= 99u; n++) {
        jim_str_copy(stem, sizeof stem, n < 10u ? "sample 0" : "sample ");
        char digits[4];
        jim_decimal(digits, (int32_t)n);
        jim_str_append(stem, sizeof stem, digits);
        jim_str_copy(file, sizeof file, stem);
        jim_str_append(file, sizeof file, ".wav");
        const int32_t there = jim_store_read(JIM_SAMPLES_DIR, file, 0, probe_byte, 1);
        if (there == -2) {
            return -1; /* the storage isn't ready: no telling which names are free */
        }
        if (there >= 0) {
            continue; /* taken */
        }
        uint8_t h[44] = { 'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ', 16, 0, 0, 0, 1, 0, 1, 0,
                          0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 16, 0, 'd', 'a', 't', 'a', 0, 0, 0, 0 };
        bytes &= ~1u;
        put32(h + 4, 36u + bytes);
        put32(h + 24, JIM_SAMPLE_RATE);
        put32(h + 28, JIM_SAMPLE_RATE * 2u);
        put32(h + 40, bytes);
        char full[JIM_STORE_PATH_MAX + 1u];
        if (join(full, JIM_SAMPLES_DIR, file) || jim_hal_store_write(full, h, sizeof h, frames, bytes)) {
            return -1;
        }
        walk.dirty = 1; /* in the library at the next walk */
        jim_str_copy(path, (int)path_max, full);
        return 0;
    }
    return -1; /* 99 samples called "sample NN" already */
}

/* Through the module ABI (config->samples). */
const jim_samples jim_samples_library = { jim_samples_count, jim_samples_entry, jim_samples_read, jim_samples_indexing, 0 };
