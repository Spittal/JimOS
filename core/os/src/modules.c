/*
 * Module files while the OS runs (ADR 0018): loaded, replacing a module of the same id at a block boundary, unloaded;
 * and the storage's modules folder (docs/plans/m4-modules.md, "The modules folder"), loaded at start and again whenever
 * the drive's files change (disk mode's eject, `jimos module install`). Main loop only.
 *
 * A module file's code and data are one block from the platform's code memory (jim_os_module_setup): on the unit,
 * SDRAM beside the built-in modules' code, within a CALL of the core. Its state is the core's to place, by role, as any
 * module's (memory.c). A replaced module's block is freed once the audio path has let go of it and a few frames have
 * been drawn (a frame's recorded drawing may point at its strings).
 */
#include "modules.h"

#include "arena.h"
#include "audio.h"
#include "memory.h"
#include "jim/gfx.h"
#include "jim/hal.h"
#include "jim/os.h"
#include "jim/store.h"

#define LOADED 16u
#define DYING 8u
#define FOLDER "modules"
#define CHUNK 8192u      /* bytes of a file read a pass (on the unit about 12 ms: E120's 1.5 us a byte) */
#define REFUSED 16u      /* files refused, remembered so the next scan doesn't say it again */
#define FRAMES_AFTER 3u  /* frames drawn before a replaced block is freed */

typedef struct {
    const jim_module *m;
    const jim_module *built_in; /* what it replaced (built in or none): put back when it goes */
    void *block;                /* its code and data (a .jmod), or null */
    uint32_t block_bytes;
    void *handle;               /* the platform's (a host library), or null */
    void (*release)(void *handle);
    uint32_t crc;
    uint8_t disk;   /* from the modules folder: unloaded when its file goes */
    uint8_t seen;   /* found by the scan under way */
    char path[JIM_STORE_PATH_MAX + 1u]; /* its file in the modules folder */
    char origin[8];
} loaded_t;

static struct {
    loaded_t loaded[LOADED];
    unsigned count;
    struct {
        void *block, *handle;
        void (*release)(void *handle);
        uint32_t mark, frame;
    } dying[DYING];
    jim_arena code;
    int have_code;
    const jim_export *exports;
    uint32_t export_count;
    void (*code_written)(const void *p, uint32_t bytes);
    char last[96]; /* what the last load or unload did, for the developer's tools */
    /* the modules folder's scan */
    int ready;        /* the first scan is done (or there is no storage) */
    int scanning;
    uint32_t changes; /* the storage's count of changes the last scan saw */
    unsigned kind, index;
    char path[JIM_STORE_PATH_MAX + 1u];
    uint8_t *buffer;
    uint32_t bytes, got;
    struct {
        char path[JIM_STORE_PATH_MAX + 1u];
        uint32_t crc;
    } refused[REFUSED];
    unsigned refused_next;
} mods;

static void say(jim_log_level level, const char *first, const char *second, const char *third)
{
    char line[160];
    jim_str_copy(line, (int)sizeof line, first);
    jim_str_append(line, (int)sizeof line, second ? second : "");
    jim_str_append(line, (int)sizeof line, third ? third : "");
    jim_hal_log(level, "module", line);
    jim_str_copy(mods.last, (int)sizeof mods.last, line);
}

static void set_why(char *why, uint32_t max, const char *text)
{
    if (why && max) {
        jim_str_copy(why, (int)max, text);
    }
}

JIM_COLD void jim_os_module_setup(void *code, uint32_t bytes, const jim_export *exports, uint32_t count,
                                  void (*code_written)(const void *p, uint32_t bytes))
{
    jim_arena_init(&mods.code, code, bytes);
    mods.have_code = code && bytes;
    mods.exports = exports;
    mods.export_count = count;
    mods.code_written = code_written;
}

JIM_COLD const char *jim_os_module_last(void)
{
    return mods.last;
}

JIM_COLD static loaded_t *find(const char *id)
{
    for (unsigned i = 0; i < mods.count; i++) {
        if (jim_str_equal(mods.loaded[i].m->id, id)) {
            return &mods.loaded[i];
        }
    }
    return 0;
}

/* Gives back a block or a library once nothing can still be running it. */
JIM_COLD static void retire(void *block, void *handle, void (*release)(void *handle))
{
    if (!block && !handle) {
        return;
    }
    for (unsigned i = 0; i < DYING; i++) {
        if (!mods.dying[i].block && !mods.dying[i].handle) {
            mods.dying[i].block = block;
            mods.dying[i].handle = handle;
            mods.dying[i].release = release;
            mods.dying[i].mark = jim_audio_mark();
            mods.dying[i].frame = jim_os_frames() + FRAMES_AFTER;
            return;
        }
    }
    jim_hal_log(JIM_LOG_WARN, "module", "too many replaced modules waiting: one's memory kept");
}

JIM_COLD static void collect(void)
{
    for (unsigned i = 0; i < DYING; i++) {
        if ((mods.dying[i].block || mods.dying[i].handle) && jim_audio_reached(mods.dying[i].mark) &&
            (int32_t)(jim_os_frames() - mods.dying[i].frame) >= 0) {
            if (mods.dying[i].block) {
                jim_arena_free(&mods.code, mods.dying[i].block);
            }
            if (mods.dying[i].handle && mods.dying[i].release) {
                mods.dying[i].release(mods.dying[i].handle);
            }
            mods.dying[i].block = mods.dying[i].handle = 0;
        }
    }
}

/* A module in memory, ready to run, entered: it replaces the module of its id (loaded or built in) where that is, or
 * joins its kind's list. 0, or -1 and why (the caller keeps its memory). */
JIM_COLD static int enter(const jim_module *m, void *block, void *handle, void (*release)(void *handle),
                          const char *origin, uint32_t crc, const char *path, char *why, uint32_t max)
{
    const char *no = jim_audio_refusal(m);
    if (no) {
        set_why(why, max, no);
        return -1;
    }
    loaded_t *l = find(m->id);
    const jim_module *old = l ? l->m : jim_audio_find(m->id);
    if (old && old->kind != m->kind) {
        set_why(why, max, "a module of that id but another kind is installed");
        return -1;
    }
    if (!l && mods.count >= LOADED) {
        set_why(why, max, "too many module files loaded");
        return -1;
    }
    if (old) {
        const int r = jim_audio_replace(old, m);
        if (r == -2) {
            set_why(why, max, "busy: try again");
            return -1;
        }
        if (r) {
            jim_hal_log(JIM_LOG_WARN, "module", "a place couldn't take the new version: left without it");
        }
    } else if (jim_audio_add(m)) {
        set_why(why, max, "its list is full");
        return -1;
    }
    if (l) {
        retire(l->block, l->handle, l->release);
    } else {
        l = &mods.loaded[mods.count++];
        l->built_in = old;
    }
    l->m = m;
    l->block = block;
    l->block_bytes = 0;
    l->handle = handle;
    l->release = release;
    l->crc = crc;
    l->disk = path != 0;
    l->seen = 1;
    jim_str_copy(l->path, (int)sizeof l->path, path ? path : "");
    jim_str_copy(l->origin, (int)sizeof l->origin, origin ? origin : "");
    char from[16] = "";
    if (origin && origin[0]) {
        jim_str_copy(from, (int)sizeof from, " (");
        jim_str_append(from, (int)sizeof from, origin);
        jim_str_append(from, (int)sizeof from, ")");
    }
    say(JIM_LOG_INFO, old ? "replaced " : "loaded ", m->id, from);
    jim_os_say(old ? "new version: " : "loaded: ", m->name);
    return 0;
}

JIM_COLD static int load_from(const void *file, uint32_t bytes, const char *origin, const char *path, char *why,
                              uint32_t max)
{
    jim_modfile_info f;
    const char *no = jim_modfile_check(file, bytes, &f);
    void *block = 0;
    const jim_module *m = 0;
    if (!no && !mods.have_code) {
        no = "this platform runs no module files";
    }
    if (!no && path) { /* the folder must agree with the kind (m4-modules.md: refuse, never guess) */
        char want[JIM_STORE_PATH_MAX + 1u];
        jim_str_copy(want, (int)sizeof want, FOLDER "/");
        jim_str_append(want, (int)sizeof want, jim_modfile_folder(f.kind));
        jim_str_append(want, (int)sizeof want, "/");
        unsigned n = 0;
        while (want[n] && want[n] == path[n]) {
            n++;
        }
        if (want[n]) {
            no = f.kind == JIM_MODULE_EFFECT   ? "an effect: it belongs in modules/effect/"
                 : f.kind == JIM_MODULE_SYNTH  ? "a synth: it belongs in modules/synth/"
                                               : "its kind's folder is another (modules/<kind>/)";
        }
    }
    if (!no) {
        block = jim_arena_alloc(&mods.code, f.block_bytes, f.block_align);
        no = block ? 0 : "no room for its code";
    }
    if (!no) {
        no = jim_modfile_link(file, &f, block, mods.exports, mods.export_count, &m);
    }
    if (!no && mods.code_written) {
        mods.code_written(block, f.block_bytes);
    }
    char reason[80] = "";
    if (!no && enter(m, block, 0, 0, origin, f.crc, path, reason, sizeof reason) != 0) {
        no = reason;
    } else if (!no) {
        find(m->id)->block_bytes = f.block_bytes;
    }
    if (no) {
        if (block) {
            jim_arena_free(&mods.code, block);
        }
        set_why(why, max, no);
        say(JIM_LOG_WARN, path ? path : (f.id ? f.id : "a module file"), " refused: ", no);
        jim_os_say(path ? "module refused: " : "refused: ", no);
        return -1;
    }
    return 0;
}

JIM_COLD int jim_os_module_load(const void *file, uint32_t bytes, const char *origin, char *why, uint32_t max)
{
    return load_from(file, bytes, origin, 0, why, max);
}

JIM_COLD int jim_os_module_add(const jim_module *m, const char *origin, void *handle, void (*release)(void *handle),
                               char *why, uint32_t max)
{
    char reason[80] = "";
    if (!m || enter(m, 0, handle, release, origin, 0, 0, reason, sizeof reason) != 0) {
        set_why(why, max, m ? reason : "no module");
        say(JIM_LOG_WARN, m && m->id ? m->id : "a module", " refused: ", m ? reason : "none");
        return -1;
    }
    return 0;
}

JIM_COLD int jim_os_module_unload(const char *id, const char *why)
{
    loaded_t *l = id ? find(id) : 0;
    if (!l) {
        return -1;
    }
    const int r = jim_audio_replace(l->m, l->built_in);
    if (r) {
        say(JIM_LOG_WARN, id, " can't be unloaded now: ", r == -2 ? "busy" : "nothing could take its place");
        return -1;
    }
    say(JIM_LOG_INFO, "unloaded ", id, why && why[0] ? why : "");
    retire(l->block, l->handle, l->release);
    *l = mods.loaded[--mods.count];
    return 0;
}

JIM_COLD const jim_module *jim_os_module_at(uintptr_t address)
{
    for (unsigned i = 0; i < mods.count; i++) {
        const loaded_t *l = &mods.loaded[i];
        if (l->block && address >= (uintptr_t)l->block && address - (uintptr_t)l->block < l->block_bytes) {
            return l->m;
        }
    }
    return 0;
}

JIM_COLD unsigned jim_os_module_count(void)
{
    return mods.count;
}

JIM_COLD const jim_module *jim_os_module_loaded(unsigned i, const char **origin)
{
    if (i >= mods.count) {
        return 0;
    }
    if (origin) {
        *origin = mods.loaded[i].origin;
    }
    return mods.loaded[i].m;
}

JIM_COLD void jim_modules_missing(const char *what, const char *id)
{
    char line[120];
    jim_str_copy(line, (int)sizeof line, what);
    jim_str_append(line, (int)sizeof line, " isn't installed (");
    jim_str_append(line, (int)sizeof line, id ? id : "?");
    jim_str_append(line, (int)sizeof line, "): left out");
    jim_hal_log(JIM_LOG_WARN, "module", line);
    const char *last = id ? id : "?"; /* the id's last part ("org.jimos.chef": "chef") fits the bar */
    for (const char *p = last; *p; p++) {
        if (*p == '.') {
            last = p + 1;
        }
    }
    jim_os_say("not installed: ", last);
}

/* ---- the modules folder ---- */

JIM_COLD int jim_modules_ready(void)
{
    return mods.ready;
}

JIM_COLD static int was_refused(const char *path, uint32_t crc)
{
    for (unsigned i = 0; i < REFUSED; i++) {
        if (mods.refused[i].path[0] && mods.refused[i].crc == crc && jim_str_equal(mods.refused[i].path, path)) {
            return 1;
        }
    }
    return 0;
}

JIM_COLD static void remember_refused(const char *path, uint32_t crc)
{
    jim_str_copy(mods.refused[mods.refused_next].path, (int)sizeof mods.refused[0].path, path);
    mods.refused[mods.refused_next].crc = crc;
    mods.refused_next = (mods.refused_next + 1u) % REFUSED;
}

static int ends_with_jmod(const char *name)
{
    unsigned n = 0;
    while (name[n]) {
        n++;
    }
    return n > 5u && jim_str_equal(name + n - 5u, ".jmod");
}

/* The folder's top: files there and folders it doesn't know are said once a scan, and left. */
JIM_COLD static void check_top(void)
{
    char name[JIM_STORE_PATH_MAX + 1u];
    uint32_t bytes = 0;
    int is_dir = 0;
    for (uint32_t i = 0; jim_hal_store_list(FOLDER, i, name, sizeof name, &bytes, &is_dir) == 0; i++) {
        int known = 0;
        for (uint32_t k = 1; is_dir && jim_modfile_folder(k); k++) {
            known |= jim_str_equal(jim_modfile_folder(k), name);
        }
        if (!known && name[0] != '.') {
            say(JIM_LOG_WARN, FOLDER "/", name, is_dir ? ": not a folder JimOS knows: ignored"
                                                     : ": ignored: module files go in modules/<kind>/");
        }
    }
}

/* The next .jmod of the scan: its path in mods.path, its size; 0 when the scan is through. */
JIM_COLD static uint32_t next_file(void)
{
    char name[JIM_STORE_PATH_MAX + 1u], dir[JIM_STORE_PATH_MAX + 1u];
    while (jim_modfile_folder(mods.kind)) {
        jim_str_copy(dir, (int)sizeof dir, FOLDER "/");
        jim_str_append(dir, (int)sizeof dir, jim_modfile_folder(mods.kind));
        uint32_t bytes = 0;
        int is_dir = 0;
        if (jim_hal_store_list(dir, mods.index++, name, sizeof name, &bytes, &is_dir) != 0) {
            mods.kind++;
            mods.index = 0;
            continue;
        }
        if (is_dir || !ends_with_jmod(name)) {
            continue;
        }
        jim_str_copy(mods.path, (int)sizeof mods.path, dir);
        jim_str_append(mods.path, (int)sizeof mods.path, "/");
        jim_str_append(mods.path, (int)sizeof mods.path, name);
        return bytes ? bytes : 1u;
    }
    return 0;
}

JIM_COLD static void scan_done(void)
{
    for (unsigned i = mods.count; i-- > 0;) { /* a file gone: its module goes (a built-in one back) */
        if (mods.loaded[i].disk && !mods.loaded[i].seen) {
            char id[JIM_MODFILE_ID_MAX + 1u];
            jim_str_copy(id, (int)sizeof id, mods.loaded[i].m->id);
            (void)jim_os_module_unload(id, ": its file is gone");
        }
    }
    mods.scanning = 0;
    mods.ready = 1;
}

/* One step a pass: find the next file, decide from its header whether it changed, read it a piece a pass, load it. */
JIM_COLD static void scan_step(void)
{
    if (mods.buffer) { /* reading one */
        const uint32_t want = mods.bytes - mods.got < CHUNK ? mods.bytes - mods.got : CHUNK;
        const int32_t n = jim_hal_store_read(mods.path, mods.got, mods.buffer + mods.got, want);
        if (n == -2) {
            return; /* not ready: again next pass */
        }
        if (n > 0) {
            mods.got += (uint32_t)n;
            if (mods.got < mods.bytes) {
                return;
            }
        }
        if (mods.got == mods.bytes &&
            load_from(mods.buffer, mods.bytes, "disk", mods.path, 0, 0) != 0) {
            remember_refused(mods.path, mods.bytes >= 16u ? (uint32_t)mods.buffer[12] | (uint32_t)mods.buffer[13] << 8 |
                                                                (uint32_t)mods.buffer[14] << 16 |
                                                                (uint32_t)mods.buffer[15] << 24
                                                          : 0u);
        }
        jim_mem_free(mods.buffer);
        mods.buffer = 0;
        return;
    }
    const uint32_t bytes = next_file();
    if (!bytes) {
        scan_done();
        return;
    }
    uint8_t head[16];
    if (jim_hal_store_read(mods.path, 0, head, sizeof head) != (int32_t)sizeof head) {
        say(JIM_LOG_WARN, mods.path, " refused: ", "not a module file");
        return;
    }
    const uint32_t crc = (uint32_t)head[12] | (uint32_t)head[13] << 8 | (uint32_t)head[14] << 16 |
                         (uint32_t)head[15] << 24;
    for (unsigned i = 0; i < mods.count; i++) {
        loaded_t *l = &mods.loaded[i];
        if (l->disk && l->crc == crc && jim_str_equal(l->path, mods.path)) {
            l->seen = 1; /* the same file: kept */
            return;
        }
    }
    if (was_refused(mods.path, crc)) {
        return;
    }
    if (bytes > JIM_MODFILE_MAX) {
        say(JIM_LOG_WARN, mods.path, " refused: ", "too big for a module file");
        remember_refused(mods.path, crc);
        return;
    }
    uint32_t got = 0;
    mods.buffer = jim_mem_bulk(-1, (bytes + 31u) & ~31u, &got);
    if (!mods.buffer) {
        say(JIM_LOG_WARN, mods.path, " refused: ", "no memory to read it");
        return;
    }
    mods.bytes = bytes;
    mods.got = 0;
}

JIM_COLD void jim_modules_tick(void)
{
    collect();
    jim_storage_info info;
    if (jim_hal_storage_info(&info) != 0) {
        mods.ready = 1; /* no storage: nothing to wait for */
        return;
    }
    jim_disk_info disk;
    jim_hal_disk_info(&disk);
    if (!info.ready || disk.state != JIM_DISK_MODE_OFF) {
        return; /* mounting, or the computer has the files: after the eject */
    }
    if (!mods.scanning && (!mods.ready || info.changes != mods.changes)) {
        mods.scanning = 1;
        mods.changes = info.changes;
        mods.kind = 1;
        mods.index = 0;
        for (unsigned i = 0; i < mods.count; i++) {
            mods.loaded[i].seen = !mods.loaded[i].disk;
        }
        check_top();
    }
    if (mods.scanning) {
        scan_step();
    }
}
