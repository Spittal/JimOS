/*
 * Module files (ADR 0018): every module JimOS runs is one; the image links none (the owner, 2026-12-08). Here:
 *  - loading one while the OS runs, replacing a module of the same id at a block boundary, unloading it;
 *  - the storage's modules folder (issue #35, "The modules folder"), read at start and again whenever
 *    the drive's files change (disk mode's eject, `jimos module install`): how a module is installed;
 *  - the bundled set: the image's payload of module files, written into the modules folder on the first start of a
 *    new version by the seed rules (seed_run), and with no storage the payload loaded into RAM instead (no_storage);
 *  - the fixed places filled once the folder is read, each with the module the saved setup names for it, else the
 *    first of its kind in the lists' order (apply_defaults).
 * Main loop only.
 *
 * A module file's code and data are one block from the platform's code memory (jim_os_module_setup): on the unit,
 * SDRAM after the image's code, within a CALL of the core. Its state is the core's to place, by role, as any module's
 * (memory.c). A replaced module's block is freed once the audio path has let go of it and a few frames have been
 * drawn (a frame's recorded drawing may point at its strings): frames asked for until then (collect), since a still
 * screen draws none.
 */
#include "modules.h"

#include "arena.h"
#include "audio.h"
#include "bytes.h"
#include "live.h"
#include "memory.h"
#include "services.h"
#include "song.h"
#include "jim/isolate.h"
#include "jim/gfx.h"
#include "jim/hal.h"
#include "jim/os.h"
#include "jim/store.h"

#define LOADED (JIM_ISOLATED_MAX + 16u) /* module files loaded at once: every isolated one, and 16 privileged */
#define DYING 16u
#define FOLDER "modules"
#define CHUNK 8192u      /* bytes of a file read a pass (on the unit about 12 ms: E120's 1.5 us a byte) */
#define REFUSED 16u      /* files refused, remembered so the next scan doesn't say it again */
#define FRAMES_AFTER 3u  /* frames drawn before a replaced block is freed */
#define HEAD 48u         /* the header's bytes a scan reads first: magic, size, CRC, machine */
#define SEED_MAX JIM_ISOLATED_MAX /* modules in a payload, and entries in the seed record, at most */
#define SEED_MAGIC 0x4445534Au /* "JSED": tools/mkseed.py */
#define SEED_HEAD 32u
#define RECORD_PATH "system/seeded"
#define SOURCES_PATH "system/sources" /* issue #104: where each installed file came from, by its installer */
enum { FROM_LINKED, FROM_DISK, FROM_IMAGE, FROM_PUSHED }; /* a loaded module's way in (loaded_t.from) */
#define RECORD_MAX (320u + SEED_MAX * (JIM_MODFILE_ID_MAX + 24u)) /* the record's text: a line an entry */

typedef struct {
    const jim_module *m;
    const jim_module *before;   /* what it replaced that wasn't a file (a module the platform added itself): put back
                                 * when it goes */
    void *block;                /* its code and data (a .jmod), or null */
    void *handle;               /* the platform's (a host library), or null */
    void (*release)(void *handle);
    uint32_t crc;
    uint8_t disk;   /* from the modules folder: unloaded when its file goes */
    uint8_t privileged; /* ADR 0019: its manifest declares it (it runs as built in), or isolated */
    uint32_t caps;      /* ADR 0020: what its file's manifest declares: the capabilities (JIM_MODFILE_CAP_*:
                         * declared is given) */
    uint32_t version;   /* its file's (major << 16 | minor << 8 | patch): the system service's */
    uint8_t from;   /* how it came (FROM_*): its help says (issue #104) */
    uint8_t seen;   /* found by the scan under way */
    char path[JIM_STORE_PATH_MAX + 1u]; /* its file in the modules folder */
} loaded_t;

static struct {
    loaded_t loaded[LOADED];
    unsigned count;
    struct {
        void *block, *handle;
        void (*release)(void *handle);
        const jim_module *isolated; /* ADR 0019: its isolation closed with it */
        uint32_t mark, frame;
    } dying[DYING];
    jim_arena code;
    /* E412: a block for every module file there can be and the gaps between them */
    jim_arena_block code_blocks[2u * JIM_ISOLATED_MAX + 8u];
    int have_code;
    const jim_module *entering; /* ADR 0020: the module enter() takes now (placed, so configured, before it is */
    uint32_t entering_caps;     /* recorded), and the capabilities its file declares */
    uint32_t entering_version;  /* and its version */
    const jim_export *exports;
    uint32_t export_count;
    void (*code_written)(const void *p, uint32_t bytes);
    const jim_module *(*host_open)(const void *library, uint32_t bytes, void **handle, void (**release)(void *));
    char last[160]; /* what the last load or unload did, for the developer's tools: a whole log line (say) */
    char denied[96]; /* why an isolated module was refused: load_from's, off its stack */
    /* the modules folder's scan */
    int ready;        /* the first scan is done (or there is no storage) */
    int scanning;
    int rescan;       /* read the folder again (a pushed module unloaded: its file's version comes back) */
    int arrived;      /* a module entered since the fixed places were last filled (a push: apply_defaults again) */
    int now;          /* jim_os_module_start_now: the platform's storage can be read before it says it is ready */
    int restoring;    /* a pushed module's file loaded back in its place (back_to_file) */
    uint32_t changes; /* the storage's count of changes the last scan saw */
    unsigned phase, next_payload; /* 0: the payload's files where they belong, in its order; 1: the kinds' folders */
    uint8_t claimed[SEED_MAX];    /* the payload's files phase 0 found */
    unsigned kind, index;
    unsigned first_loads, first_from_image; /* the first scan's, said in one line */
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

/* E343: the default between two modules' process(): nothing (jim/hal.h). The unit defines its own. */
__attribute__((weak)) void jim_hal_audio_between(void)
{
}

JIM_COLD int jim_os_module_privileged(const jim_module *m)
{
    for (unsigned i = 0; i < mods.count; i++) {
        if (mods.loaded[i].m == m) {
            return mods.loaded[i].privileged;
        }
    }
    return -1;
}

/* ADR 0020: the capabilities by name, in the order of their bits from bit 8 (tools/mkjmod.py's CAPABILITIES). */
static const char *const cap_names[] = { "log",    "radio",  "power",      "time",   "input",   "output", "transport",
                                         "screen", "system", "screen-set", "motion", "samples", "storage",
                                         "time-set", "tracks", "expression", "album",  "midi",   "sends",
                                         "levels", "usb-out", "history" };

/* Modules the platform linked in and declared (jim_os_module_declare): what a file's header would say of each. */
#define DECLARED 8u
static struct {
    const jim_module *m;
    uint32_t requests;
} declared[DECLARED];
static unsigned declared_count;

JIM_COLD int jim_os_module_declare(const jim_module *m, uint32_t requests)
{
    for (unsigned i = 0; i < declared_count; i++) {
        if (declared[i].m == m) {
            declared[i].requests = requests;
            return 0;
        }
    }
    if (!m || declared_count == DECLARED) {
        return -1;
    }
    declared[declared_count].m = m;
    declared[declared_count++].requests = requests;
    return 0;
}

/* What `m`'s manifest says (its file's requests word, or what the platform declared); 1 and *out, or 0: not known. */
JIM_COLD static int requests_of(const jim_module *m, uint32_t *out)
{
    if (m && m == mods.entering) {
        *out = mods.entering_caps;
        return 1;
    }
    for (unsigned i = 0; i < mods.count; i++) {
        if (mods.loaded[i].m == m) {
            *out = mods.loaded[i].caps;
            return 1;
        }
    }
    for (unsigned i = 0; i < declared_count; i++) {
        if (declared[i].m == m) {
            *out = declared[i].requests;
            return 1;
        }
    }
    return 0;
}

JIM_COLD uint32_t jim_os_module_declared(const jim_module *m)
{
    uint32_t requests = 0;
    return requests_of(m, &requests) ? requests & JIM_MODFILE_CAPS : 0u;
}

JIM_COLD const char *jim_os_capability_name(uint32_t bit)
{
    for (unsigned i = 0; i < sizeof cap_names / sizeof cap_names[0]; i++) {
        if (bit == 0x100u << i) {
            return cap_names[i];
        }
    }
    return 0;
}

JIM_COLD uint32_t jim_os_module_capabilities(const jim_module *m)
{
    uint32_t requests = 0;
    if (requests_of(m, &requests)) {
        return requests & JIM_MODFILE_CAPS;
    }
    /* E268: an isolated module the loader no longer lists (unloaded, its isolation not yet closed) has none: whatever a
     * last call of it left in its queue is refused. (No call of it is made after the unload: test_graph.c.) */
    if (m && jim_isolate_is(m)) {
        return 0;
    }
    /* Not from a file: one the platform linked in and gave the core itself (a host test's; no image has any, ADR 0018).
     * It is as trusted as the core it is linked with: every capability. A file gets only what its header declares. */
    return m ? JIM_MODFILE_CAPS : 0;
}

JIM_COLD uint32_t jim_os_module_version(const jim_module *m)
{
    if (m && m == mods.entering) {
        return mods.entering_version;
    }
    for (unsigned i = 0; i < mods.count; i++) {
        if (mods.loaded[i].m == m) {
            return mods.loaded[i].version;
        }
    }
    return 0;
}

JIM_COLD void jim_os_module_setup(void *code, uint32_t bytes, const jim_export *exports, uint32_t count,
                                  void (*code_written)(const void *p, uint32_t bytes))
{
    jim_arena_init(&mods.code, mods.code_blocks, sizeof mods.code_blocks / sizeof mods.code_blocks[0], code, bytes);
    mods.have_code = code && bytes;
    mods.exports = exports;
    mods.export_count = count;
    mods.code_written = code_written;
}

JIM_COLD void jim_os_module_host(const jim_module *(*open)(const void *library, uint32_t bytes, void **handle,
                                                           void (**release)(void *handle)))
{
    mods.host_open = open;
}

JIM_COLD const char *jim_os_module_last(void)
{
    return mods.last;
}

JIM_COLD const jim_module *jim_os_module_find(const char *id)
{
    return id ? jim_audio_find(id) : 0;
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

/* Gives back a block or a library once nothing can still be running it; an isolated module's isolation closed then. */
JIM_COLD static void retire(void *block, void *handle, void (*release)(void *handle), const jim_module *isolated)
{
    if (!block && !handle) {
        if (isolated) {
            jim_isolate_close(isolated);
        }
        return;
    }
    for (unsigned i = 0; i < DYING; i++) {
        if (!mods.dying[i].block && !mods.dying[i].handle) {
            mods.dying[i].block = block;
            mods.dying[i].handle = handle;
            mods.dying[i].release = release;
            mods.dying[i].isolated = isolated;
            mods.dying[i].mark = jim_audio_mark();
            mods.dying[i].frame = jim_os_frames() + FRAMES_AFTER;
            return;
        }
    }
    jim_hal_log(JIM_LOG_WARN, "module", "too many replaced modules waiting: one's memory kept");
}

/* What waits to go, gone once the audio path has let go of it and its frames have been drawn. The frames are asked
 * for while one waits: after a module goes only the first is sure to be drawn (jim_os_module_replaced), and on a still
 * screen no other would come, so its memory and its isolation's slot would be kept until something else drew. */
JIM_COLD static void collect(void)
{
    int waiting = 0;
    for (unsigned i = 0; i < DYING; i++) {
        if (!mods.dying[i].block && !mods.dying[i].handle) {
            continue;
        }
        if (!jim_audio_reached(mods.dying[i].mark) || (int32_t)(jim_os_frames() - mods.dying[i].frame) < 0) {
            waiting = 1;
            continue;
        }
        if (mods.dying[i].isolated) {
            jim_isolate_close(mods.dying[i].isolated);
            mods.dying[i].isolated = 0;
        }
        if (mods.dying[i].block) {
            jim_arena_free(&mods.code, mods.dying[i].block);
        }
        if (mods.dying[i].handle && mods.dying[i].release) {
            mods.dying[i].release(mods.dying[i].handle);
        }
        mods.dying[i].block = mods.dying[i].handle = 0;
    }
    if (waiting) {
        jim_os_redraw();
    }
}

/* A module in memory, ready to run, entered: it replaces the module of its id where that is, or joins its kind's list.
 * 0, or -1 and why (the caller keeps its memory). */
JIM_COLD static int enter(const jim_module *m, void *block, void *handle, void (*release)(void *handle),
                          const char *origin, uint32_t crc, const char *path, int privileged, char *why, uint32_t max)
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
    if (old == m) {
        /* the very same module (the simulator opens a library of the same bytes once): nothing to swap */
    } else if (old) {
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
        if (l->m != m) {
            jim_services_forget(l->m); /* E257: the service tables that were the old one's own */
        }
        retire(l->block, l->handle, l->release, l->privileged ? 0 : l->m);
    } else {
        l = &mods.loaded[mods.count++];
        l->before = old;
        l->disk = 0;
        l->path[0] = 0;
    }
    l->m = m;
    l->block = block;
    l->handle = handle;
    l->release = release;
    l->crc = crc;
    /* pushed over a file's module: it keeps the file's path, to go back to when it is unloaded */
    const int stands_in = !path && (l->disk || l->path[0]);
    l->privileged = (uint8_t)privileged;
    l->caps = mods.entering == m ? mods.entering_caps : 0u;
    l->version = mods.entering == m ? mods.entering_version : 0u;
    l->disk = path != 0;
    l->from = (uint8_t)(path ? FROM_DISK : origin && jim_str_equal(origin, "image") ? FROM_IMAGE : FROM_PUSHED);
    l->seen = 1;
    if (!stands_in) {
        jim_str_copy(l->path, (int)sizeof l->path, path ? path : "");
    }
    char from[40] = "";
    if (origin && origin[0]) {
        jim_str_copy(from, (int)sizeof from, " (");
        jim_str_append(from, (int)sizeof from, origin);
        jim_str_append(from, (int)sizeof from, ")");
    }
    jim_str_append(from, (int)sizeof from, privileged ? ", privileged" : ", isolated"); /* ADR 0019 */
    mods.arrived = 1;
    if (mods.ready) {
        say(JIM_LOG_INFO, old ? "replaced " : "loaded ", m->id, from);
        jim_os_say(old ? "new version: " : "loaded: ", m->name);
    } else { /* the first reading at start: one line for all of them (jim_modules_tick) */
        say(JIM_LOG_DEBUG, "loaded ", m->id, from);
        mods.first_loads++;
    }
    return 0;
}

/* 0 loaded, -1 refused (said), 1 left: a module of its id pushed into RAM stands until it is unloaded. */
JIM_COLD static int load_from(const void *file, uint32_t bytes, const char *origin, const char *path, char *why,
                              uint32_t max)
{
    jim_modfile_info f;
    const char *no = jim_modfile_check(file, bytes, &f);
    void *block = 0, *handle = 0;
    void (*release)(void *) = 0;
    const jim_module *m = 0;
    if (!no && path && !mods.restoring) {
        const loaded_t *l = find(f.id);
        if (l && !l->disk) {
            return 1;
        }
    }
    /* ADR 0019 as amended (E276): privileged if its manifest declares it ("privileged": true, the header's request),
     * isolated otherwise, however the file came. Nobody grants it and nothing on the unit asks: the owner reads what
     * a module declares before installing it. */
    const int privileged = !no && (f.requests & JIM_MODFILE_PRIVILEGED) != 0;
    if (!no && f.machine == JIM_MODFILE_MACHINE_HOST) { /* the simulator's: a host library the platform opens */
        if (!mods.host_open) {
            no = "built for the simulator, not the unit";
        } else {
            m = mods.host_open((const uint8_t *)file + f.image, f.image_bytes, &handle, &release);
            no = !m ? "its library doesn't open"
                 : !jim_str_equal(m->id, f.id) || m->kind != f.kind ? "its library isn't the module its header names"
                                                                     : 0;
        }
    } else if (!no) {
        if (!mods.have_code) {
            no = mods.host_open ? "built for the unit, not the simulator" : "this platform runs no module files";
        }
        if (!no) {
            block = jim_arena_alloc(&mods.code, f.block_bytes, f.block_align);
            no = block ? 0 : "no room for its code";
        }
        if (!no) {
            no = jim_modfile_link(file, &f, block, mods.exports, mods.export_count, &m); /* E234: every export, isolated
                                                                                           * or not */
        }
        if (!no && mods.code_written) {
            mods.code_written(block, f.block_bytes);
        }
    }
#if defined(__bfin__)
    /* E331: isolated, its calls have their own stack; without isolation they'd be made directly, on the core's */
    if (!no && !privileged && f.machine != JIM_MODFILE_MACHINE_HOST && !jim_isolate_active() &&
        !jim_modfile_stack_fits(file, &f, 1)) {
        no = "it needs more stack than a module may have without isolation";
    }
#endif
    int isolating = 0;
    if (!no && !privileged) {
        const char *w = 0;
        if (jim_isolate_open(m, block, block ? f.block_bytes : 0u, &w) != 0) {
            no = w;
        } else {
            isolating = 1;
        }
    }
    /* E254: an isolated module's data and bss (its static variables) go in its own memory, where its code may write
     * them: its block is with the code, which user mode only reads. Linked again with them there. */
    if (isolating && block && (f.requests & JIM_MODFILE_DATA_APART) && f.block_bytes > f.data_at &&
        f.descriptor < f.data_at && jim_isolate_has_memory(m)) {
        void *statics = jim_isolate_statics(m, f.block_bytes - f.data_at);
        const jim_module *again = 0;
        no = !statics ? "no room for its data in the isolation arena"
                      : jim_modfile_link_apart(file, &f, block, statics, mods.exports, mods.export_count, &again);
        if (!no && mods.code_written) {
            mods.code_written(block, f.block_bytes);
        }
    }
    mods.denied[0] = 0; /* not `no` here: enter's reason in its place */
    mods.entering = no ? 0 : m; /* ADR 0020: what its file declares, given from its first config */
    /* E276 (ADR 0020, section 1 as amended): a capability its manifest declares is given, however the file came and
     * whether it runs isolated or privileged. Each service's own limits are the protection (services.c). */
    mods.entering_caps = no ? 0u : f.requests & JIM_MODFILE_CAPS;
    mods.entering_version = f.version;
    if (!no && enter(m, block, handle, release, origin, f.crc, path, privileged, mods.denied, sizeof mods.denied) != 0) {
        no = mods.denied;
    }
    mods.entering = 0;
    if (isolating && no) {
        jim_isolate_close(m);
    }
    if (no) {
        if (block) {
            jim_arena_free(&mods.code, block);
        }
        if (handle && release) {
            release(handle);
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
    return load_from(file, bytes, origin, 0, why, max) == 0 ? 0 : -1;
}

JIM_COLD int jim_os_module_add(const jim_module *m, const char *origin, void *handle, void (*release)(void *handle),
                               char *why, uint32_t max)
{
    char reason[80] = "";
    const char *w = 0; /* a host library has no file, so no manifest to declare privileges: isolated */
    if (m && jim_isolate_open(m, 0, 0, &w) != 0) {
        set_why(why, max, w);
        say(JIM_LOG_WARN, m->id ? m->id : "a module", " refused: ", w);
        return -1;
    }
    if (!m || enter(m, 0, handle, release, origin, 0, 0, 0, reason, sizeof reason) != 0) {
        if (m) {
            jim_isolate_close(m);
        }
        set_why(why, max, m ? reason : "no module");
        say(JIM_LOG_WARN, m && m->id ? m->id : "a module", " refused: ", m ? reason : "none");
        return -1;
    }
    loaded_t *l = find(m->id);
    if (l) {
        l->from = FROM_LINKED; /* no file: its help has no version line */
    }
    return 0;
}

static int back_to_file(const char *path);

JIM_COLD int jim_os_module_unload(const char *id, const char *why)
{
    loaded_t *l = id ? find(id) : 0;
    if (!l) {
        return -1;
    }
    if (!l->disk && l->path[0]) { /* pushed into RAM over a file's module: the file's back in its places */
        char path[JIM_STORE_PATH_MAX + 1u];
        jim_str_copy(path, (int)sizeof path, l->path);
        if (back_to_file(path) == 0) {
            say(JIM_LOG_INFO, "unloaded ", id, ": its file's version back");
            return 0;
        }
    }
    const int r = jim_audio_replace(l->m, l->before);
    if (r) {
        say(JIM_LOG_WARN, id, " can't be unloaded now: ", r == -2 ? "busy" : "nothing could take its place");
        return -1;
    }
    say(JIM_LOG_INFO, "unloaded ", id, why && why[0] ? why : "");
    jim_os_say("removed: ", l->m->name); /* copied: its block goes a few frames later */
    mods.rescan |= !l->disk; /* pushed into RAM: the modules folder's file of its id, if any, comes back */
    jim_services_forget(l->m); /* E257: the service tables that were its own */
    retire(l->block, l->handle, l->release, l->privileged ? 0 : l->m);
    *l = mods.loaded[--mods.count];
    return 0;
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

/* ---- the bundled set: the image's payload (tools/mkseed.py) ---- */

static struct {
    const uint8_t *data;
    uint32_t count, key;
    uint32_t at[SEED_MAX]; /* each file's offset */
    int done;              /* the seed rules ran this start */
} pay;

JIM_COLD void jim_os_module_payload(const void *payload, uint32_t bytes)
{
    const uint8_t *p = payload;
    pay.count = 0;
    pay.data = 0;
    pay.done = 0; /* the seed rules run at the next pass (again, if the OS runs: the simulator's `seed`) */
    if (!p || bytes < SEED_HEAD) {
        return;
    }
    const uint32_t count = jim_get32(p + 8);
    if (jim_get32(p) != SEED_MAGIC || jim_get32(p + 4) != 1u || jim_get32(p + 12) != bytes || count > SEED_MAX) {
        jim_hal_log(JIM_LOG_ERROR, "module", "the image's bundled modules are damaged: none used");
        return;
    }
    uint32_t at = SEED_HEAD;
    for (uint32_t i = 0; i < count; i++) {
        jim_modfile_info f;
        const uint32_t n = at + 12u <= bytes ? jim_get32(p + at + 8u) : 0u;
        const char *no = n && n <= bytes - at ? jim_modfile_check(p + at, n, &f) : "cut short";
        if (no) {
            say(JIM_LOG_ERROR, "the image's bundled modules: ", no, ": none used");
            return;
        }
        pay.at[i] = at;
        at += (n + 3u) & ~3u;
    }
    pay.data = p;
    pay.count = count;
    pay.key = jim_get32(p + 16);
}

static const uint8_t *pay_file(unsigned i)
{
    return pay.data + pay.at[i];
}

static uint32_t pay_bytes(unsigned i)
{
    return jim_get32(pay_file(i) + 8);
}

static uint32_t pay_crc(unsigned i)
{
    return jim_get32(pay_file(i) + 12);
}

static uint32_t pay_version(unsigned i)
{
    return jim_get32(pay_file(i) + 48);
}

static const char *pay_id(unsigned i)
{
    const uint8_t *f = pay_file(i);
    return (const char *)f + jim_get32(f + 88) + jim_get32(f + 96);
}

/* Where a payload's file goes: modules/<id>.jmod (one folder, the owner 2026-12-09: "you dump modules into the modules
 * folder and it loads it"; the kind is the file's header's) */
static void pay_path(unsigned i, char *out)
{
    jim_str_copy(out, JIM_STORE_PATH_MAX + 1, FOLDER "/");
    jim_str_append(out, JIM_STORE_PATH_MAX + 1, pay_id(i));
    jim_str_append(out, JIM_STORE_PATH_MAX + 1, ".jmod");
}

/* The file at `path` loaded now, whole, in the place of the module of its id (a pushed one being unloaded): from the
 * image's copy when it is that, else read. 0, or -1. */
JIM_COLD static int back_to_file(const char *path)
{
    uint8_t head[16];
    if (jim_hal_store_read(path, 0, head, sizeof head) != (int32_t)sizeof head || jim_get32(head) != JIM_MODFILE_MAGIC) {
        return -1;
    }
    const uint32_t bytes = jim_get32(head + 8), crc = jim_get32(head + 12);
    const uint8_t *file = 0;
    uint8_t *buffer = 0;
    for (unsigned i = 0; i < pay.count && !file; i++) {
        file = pay_crc(i) == crc && pay_bytes(i) == bytes ? pay_file(i) : 0;
    }
    if (!file) {
        uint32_t got = 0;
        buffer = bytes <= JIM_MODFILE_HOST_MAX ? jim_mem_bulk(-1, (bytes + 31u) & ~31u, &got) : 0;
        for (uint32_t at = 0; buffer && at < bytes;) {
            const int32_t n = jim_hal_store_read(path, at, buffer + at, bytes - at < CHUNK ? bytes - at : CHUNK);
            if (n <= 0) {
                jim_mem_free(buffer);
                buffer = 0;
            }
            at += n > 0 ? (uint32_t)n : 0u;
        }
        file = buffer;
    }
    mods.restoring = 1;
    const int r = file ? load_from(file, bytes, "disk", path, 0, 0) : -1;
    mods.restoring = 0;
    jim_mem_free(buffer);
    return r == 0 ? 0 : -1;
}

/* ---- the seed record (system/seeded): each id the payloads have written, with the version and CRC written ---- */

static struct {
    struct {
        char id[JIM_MODFILE_ID_MAX + 1u];
        uint32_t version, crc;
    } e[SEED_MAX];
    unsigned count;
    uint32_t key;
    int have_key;
} rec;

static char record_text[RECORD_MAX];

static uint32_t hex_at(const char **s)
{
    uint32_t v = 0;
    for (; **s == ' '; (*s)++) {
    }
    for (;; (*s)++) {
        const char c = **s;
        const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0) {
            return v;
        }
        v = v << 4 | (uint32_t)d;
    }
}

JIM_COLD static void record_read(void)
{
    rec.count = 0;
    rec.have_key = 0;
    const int32_t n = jim_hal_store_read(RECORD_PATH, 0, record_text, RECORD_MAX - 1u);
    record_text[n > 0 ? n : 0] = 0;
    for (const char *line = record_text; *line;) {
        const char *end = line;
        while (*end && *end != '\n') {
            end++;
        }
        if (line[0] == 's' && line[1] == 'e' && line[2] == 't' && line[3] == ' ') {
            const char *s = line + 4;
            rec.key = hex_at(&s);
            rec.have_key = 1;
        } else if (line[0] != '#' && line < end && rec.count < SEED_MAX) {
            unsigned k = 0;
            while (line + k < end && line[k] != ' ' && k < JIM_MODFILE_ID_MAX) {
                rec.e[rec.count].id[k] = line[k];
                k++;
            }
            rec.e[rec.count].id[k] = 0;
            const char *s = line + k;
            rec.e[rec.count].version = jim_version_at(&s); /* as the header's */
            rec.e[rec.count].crc = hex_at(&s);
            rec.count += k > 0;
        }
        line = *end ? end + 1 : end;
    }
}

JIM_COLD static int record_find(const char *id)
{
    for (unsigned i = 0; i < rec.count; i++) {
        if (jim_str_equal(rec.e[i].id, id)) {
            return (int)i;
        }
    }
    return -1;
}

/* Issue #104: where module `m`'s file came from, for its help: its version, then "from " what system/sources says
 * its installer was (the registry's name, "this computer"), for this very file (its id and CRC: one replaced since,
 * in disk mode, isn't the file the line was written for); else "bundled with JimOS" for one the seed rules wrote and
 * nobody has replaced (system/seeded), or one loaded from the image; "in RAM only" for one pushed. Nothing known:
 * the version alone. Empty for a module no file brought (linked in). The file is read now: call it when help opens,
 * not every frame. Uses the seed record's buffer (the seed rules ran at the start; they read the record again). */
JIM_COLD void jim_os_module_origin(const jim_module *m, char *out, int max)
{
    out[0] = 0;
    const loaded_t *l = 0;
    for (unsigned i = 0; i < mods.count && !l; i++) {
        l = mods.loaded[i].m == m ? &mods.loaded[i] : 0;
    }
    if (!l || l->from == FROM_LINKED || !m->id || max < 2) {
        return;
    }
    jim_str_copy(out, max, "version ");
    for (int part = 2; part >= 0; part--) {
        char n[4];
        jim_decimal(n, (int32_t)((l->version >> (8 * part)) & 255u));
        jim_str_append(out, max, n);
        jim_str_append(out, max, part ? "." : "");
    }
    if (l->from == FROM_IMAGE) {
        jim_str_append(out, max, ", bundled with JimOS");
        return;
    }
    if (l->from == FROM_PUSHED) {
        jim_str_append(out, max, ", in RAM only (pushed)");
        return;
    }
    const int32_t n = jim_hal_store_read(SOURCES_PATH, 0, record_text, RECORD_MAX - 1u);
    record_text[n > 0 ? n : 0] = 0;
    for (const char *line = record_text; *line;) { /* "ID VERSION CRC FROM...", one a line; '#' a comment */
        const char *end = line;
        while (*end && *end != '\n') {
            end++;
        }
        unsigned k = 0;
        while (line + k < end && line[k] != ' ' && m->id[k] && line[k] == m->id[k]) {
            k++;
        }
        if (line[0] != '#' && !m->id[k] && line + k < end && line[k] == ' ') {
            const char *at = line + k;
            (void)jim_version_at(&at);
            if (hex_at(&at) == l->crc) {
                while (at < end && *at == ' ') {
                    at++;
                }
                if (at < end) {
                    char from[33];
                    unsigned f = 0;
                    for (; at + f < end && f + 1u < sizeof from && at[f] >= ' ' && at[f] <= '~'; f++) {
                        from[f] = at[f];
                    }
                    from[f] = 0;
                    jim_str_append(out, max, ", from ");
                    jim_str_append(out, max, from);
                    return;
                }
            }
        }
        line = *end ? end + 1 : end;
    }
    record_read();
    const int r = record_find(m->id);
    if (r >= 0 && rec.e[r].crc == l->crc) {
        jim_str_append(out, max, ", bundled with JimOS");
    }
}

JIM_COLD static void record_write(void)
{
    char *t = record_text;
    const int max = (int)RECORD_MAX;
    jim_str_copy(t, max, "# JimOS: the bundled modules its versions have written into modules/ (ADR 0018): id, "
                         "version, CRC. A module you remove is never written back; one you replace is never "
                         "overwritten. Delete this file to have them all written again.\n");
    char n[12];
    if (rec.have_key) {
        jim_str_append(t, max, "set ");
        jim_hex(n, rec.key, 8);
        jim_str_append(t, max, n);
        jim_str_append(t, max, "\n");
    }
    for (unsigned i = 0; i < rec.count; i++) {
        jim_str_append(t, max, rec.e[i].id);
        jim_str_append(t, max, " ");
        for (int part = 2; part >= 0; part--) {
            jim_decimal(n, (int32_t)((rec.e[i].version >> (8 * part)) & 255u));
            jim_str_append(t, max, n);
            jim_str_append(t, max, part ? "." : " ");
        }
        jim_hex(n, rec.e[i].crc, 8);
        jim_str_append(t, max, n);
        jim_str_append(t, max, "\n");
    }
    uint32_t bytes = 0;
    while (t[bytes]) {
        bytes++;
    }
    if (jim_hal_store_write(RECORD_PATH, t, bytes, 0, 0) != 0) {
        jim_hal_log(JIM_LOG_WARN, "seed", "the seed record couldn't be written: the next start looks again");
    }
}

static void seed_say(const char *path, const char *what)
{
    char line[160];
    jim_str_copy(line, (int)sizeof line, path);
    jim_str_append(line, (int)sizeof line, what);
    jim_hal_log(JIM_LOG_INFO, "seed", line);
}

/* The seed rules (ADR 0018, section 5), once a start, before the modules folder is read: a payload whose key
 * the record holds was seeded already, and nothing is looked at. Otherwise, for each of its modules:
 *  - an id never seeded: written, unless a file of that name is there (the owner's: kept);
 *  - seeded, its file gone: the owner removed it; never written back;
 *  - seeded, its file not the one written (another CRC): the owner replaced it; never overwritten;
 *  - seeded and untouched: replaced by the payload's if that is newer (or the same version built again); never by an
 *    older one.
 * Writes go through the storage's own calls (SAFETY.md S3). A write refused (no room) leaves the record's key out, so
 * the next start tries again. */
__attribute__((noinline)) JIM_COLD static void seed_run(void) /* its frame off the tick's (check_stack) */
{
    pay.done = 1;
    if (!pay.count) {
        return;
    }
    record_read();
    if (rec.have_key && rec.key == pay.key) {
        return;
    }
    unsigned wrote = 0, kept = 0, same = 0, failed = 0;
    char path[JIM_STORE_PATH_MAX + 1u];
    for (unsigned i = 0; i < pay.count; i++) {
        pay_path(i, path);
        uint8_t head[16];
        const int32_t n = jim_hal_store_read(path, 0, head, sizeof head);
        const int present = n >= 0;
        const uint32_t file_crc = n == (int32_t)sizeof head && jim_get32(head) == JIM_MODFILE_MAGIC ? jim_get32(head + 12) : 0u;
        const uint32_t crc = pay_crc(i), version = pay_version(i);
        int r = record_find(pay_id(i));
        int write = 0;
        if (r < 0) {
            write = !present;
            if (present && file_crc != crc) {
                seed_say(path, ": a file of yours is there: kept");
            }
        } else if (!present) {
            kept++;
            seed_say(path, ": removed: not written back");
            continue;
        } else if (file_crc != crc && file_crc != rec.e[r].crc) {
            kept++;
            seed_say(path, ": replaced by yours: kept");
            continue;
        } else if (file_crc != crc) {
            write = version >= rec.e[r].version;
            if (!write) {
                seed_say(path, ": newer than this image's: kept");
            }
        }
        if (write && jim_hal_store_write(path, pay_file(i), pay_bytes(i), 0, 0) != 0) {
            failed++;
            seed_say(path, ": couldn't be written (no room?): the next start tries again");
            continue;
        }
        if (write) {
            wrote++;
            seed_say(path, r < 0 ? ": written" : ": a newer version written");
        } else {
            same += file_crc == crc;
            kept += file_crc != crc;
        }
        if (r < 0 && rec.count < SEED_MAX) { /* recorded as ours even when the owner's file was there first */
            r = (int)rec.count++;
            jim_str_copy(rec.e[r].id, (int)sizeof rec.e[r].id, pay_id(i));
            rec.e[r].version = version;
            rec.e[r].crc = crc;
        } else if (r >= 0 && (write || file_crc == crc)) {
            rec.e[r].version = version;
            rec.e[r].crc = crc;
        }
    }
    rec.key = pay.key;
    rec.have_key = failed == 0;
    record_write();
    char line[96], n[12];
    jim_str_copy(line, (int)sizeof line, "the image's modules: ");
    jim_decimal(n, (int32_t)wrote);
    jim_str_append(line, (int)sizeof line, n);
    jim_str_append(line, (int)sizeof line, " written, ");
    jim_decimal(n, (int32_t)same);
    jim_str_append(line, (int)sizeof line, n);
    jim_str_append(line, (int)sizeof line, " already there, ");
    jim_decimal(n, (int32_t)kept);
    jim_str_append(line, (int)sizeof line, n);
    jim_str_append(line, (int)sizeof line, " left as you left them");
    jim_hal_log(JIM_LOG_INFO, "seed", line);
}

/* The fixed places filled once the modules folder has been read, before the saved setup comes back. The OS names no
 * module (the owner, 2026-12-09; ADR 0018, "The fixed places"), and the saved setup decides which module fills a
 * place (the owner, 2026-12-12): each takes the module the setup names for it (live.h's jim_live_names), if that one
 * is installed and of the place's kind. A place the setup names nothing for, or names a module that is gone for, is
 * a fresh load: it takes the first installed module of its kind in the one order every list of modules has (the
 * owner, 2026-12-12: "should just be alphanumeric and first one in the list loads if it's a fresh load. This rule
 * should apply across the board for module types"; audio.c's `listed`): the place's own list's first row. Neither
 * the folder's order, the payload's nor the bundled list's has a say. A place the owner emptied (a list's "none":
 * jim_live_emptied) is not a fresh load: it stays empty, at this start and when a module arrives. The setup is then
 * saved with what was taken (live.c). The chains (effects, modulators, note effects) start empty, the master's too.
 * The multitrack first, so the mixer finds its tracks. After each later reading, and after a module pushed into RAM,
 * a place still empty is filled the same way (a synth installed into an empty JimOS plays at once); a place that has
 * a module is never touched, so a choice the owner made stays. The input (E265) is a row of the inputs list (os.c's
 * use_source): on the unit the OS starts before the folder is read, so its own first choice finds none. */
JIM_COLD static const jim_module *choose(jim_unit unit, unsigned place, const jim_module *const *list, unsigned n)
{
    const char *id = n ? jim_live_names(unit, place) : 0;
    unsigned row = 0;
    for (unsigned i = 0; id && i < n; i++) {
        if (list[i]->id && jim_str_equal(list[i]->id, id)) {
            row = i;
        }
    }
    return n ? list[row] : 0;
}

JIM_COLD static void apply_defaults(int first)
{
    static const struct {
        uint8_t unit, place, kind;
        const char *name;
    } places[] = {
        { JIM_UNIT_SYNTH, JIM_STYLE_PLACE, JIM_MODULE_SYNTH_EXPRESSION, 0 }, /* E283: each channel's expression */
        { JIM_UNIT_DRUM, JIM_STYLE_PLACE, JIM_MODULE_DRUM_EXPRESSION, 0 },   /* page (T2) */
        { JIM_UNIT_TAPE, 0, JIM_MODULE_MULTITRACK, "the tape" },
        { JIM_UNIT_MIXER, 0, JIM_MODULE_MIXER, "the mixer" },
        { JIM_UNIT_SYNTH, 0, JIM_MODULE_SYNTH, "the synth" },
        { JIM_UNIT_DRUM, 0, JIM_MODULE_DRUM, "the drum" },
        { JIM_UNIT_CLOCK, 0, JIM_MODULE_CLOCK, "the clock" },
        { JIM_UNIT_RECORDER, 0, JIM_MODULE_RECORDER, "the album" },
        { JIM_UNIT_INPUT, 0, JIM_MODULE_INPUT, "the input" },
        { JIM_UNIT_MASTER, 0, JIM_MODULE_MASTER, 0 }, /* E300: the master module (mixer mode's T2) */
    };
    mods.arrived = 0;
    for (unsigned i = 0; i < sizeof places / sizeof places[0]; i++) {
        const jim_unit unit = (jim_unit)places[i].unit;
        const unsigned place = places[i].place;
        const jim_module *const *list;
        const unsigned n = jim_audio_catalogue_of(places[i].kind, &list);
        if (jim_os_slot_module(unit, place)) {
            continue;
        }
        if (jim_live_emptied(unit, place)) {
            continue; /* the owner chose none */
        }
        const int source = place == 0 && (unit == JIM_UNIT_SYNTH || unit == JIM_UNIT_DRUM);
        const jim_module *m = choose(unit, place, list, n);
        if (!m) {
            if (first && places[i].name) {
                say(JIM_LOG_INFO, "none installed for ", places[i].name, ": left empty");
            }
        } else if (unit == JIM_UNIT_INPUT) {
            jim_audio_request(JIM_ACTION_HOST_INPUT_ROUTE, JIM_ROUTE_NONE); /* its init asks for its own (E212) */
            if (jim_os_put(unit, 0, m)) {
                say(JIM_LOG_WARN, m->id, " refused at its place", "");
            } else {
                for (unsigned row = 0; row < n; row++) { /* its row of the inputs list */
                    if (list[row] == m) {
                        jim_audio_request(JIM_ACTION_HOST_INPUT_SOURCE, (int32_t)row);
                    }
                }
                char line[48]; /* not say(): `last` stays what the load said, for the developer's tools */
                jim_str_copy(line, (int)sizeof line, "input: ");
                jim_str_append(line, (int)sizeof line, m->name);
                jim_hal_log(JIM_LOG_INFO, "module", line);
            }
        } else if (source ? jim_os_set_source(unit, m, 0, 0, 0, 0, 0) : jim_os_put(unit, place, m)) {
            say(JIM_LOG_WARN, m->id, " refused at its place", "");
        }
    }
}

/* Is anything installed? (the empty OS says how to add modules: os.c) */
JIM_COLD int jim_modules_none(void)
{
    const jim_module *const *list;
    return mods.ready && jim_audio_installed(&list) == 0u;
}

/* The first reading done: the defaults placed, one line for what loaded. */
JIM_COLD static void first_done(const char *where)
{
    mods.ready = 1;
    apply_defaults(1);
    char line[120], n[12];
    jim_decimal(n, (int32_t)mods.first_loads);
    jim_str_copy(line, (int)sizeof line, n);
    jim_str_append(line, (int)sizeof line, mods.first_loads == 1u ? " module loaded " : " modules loaded ");
    jim_str_append(line, (int)sizeof line, where);
    if (mods.first_from_image) {
        jim_decimal(n, (int32_t)mods.first_from_image);
        jim_str_append(line, (int)sizeof line, " (");
        jim_str_append(line, (int)sizeof line, n);
        jim_str_append(line, (int)sizeof line, " linked from the image's copy)");
    }
    jim_hal_log(mods.first_loads ? JIM_LOG_INFO : JIM_LOG_WARN, "module", mods.first_loads ? line : "no modules installed: "
                "add them in disk mode (modules/) or with jimos module install");
}

/* No storage (jimos-os-nostore, a NAND that didn't mount): the image's own set, loaded into RAM; nothing written. */
__attribute__((noinline)) JIM_COLD static void no_storage(void)
{
    for (unsigned i = 0; i < pay.count; i++) {
        (void)load_from(pay_file(i), pay_bytes(i), "image", 0, 0, 0);
    }
    first_done("from the image (no storage)");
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

/* The folder: a folder inside it, or a file that isn't a .jmod, is said once a scan, and left. */
JIM_COLD static void check_top(void)
{
    char name[JIM_STORE_PATH_MAX + 1u];
    uint32_t bytes = 0;
    int is_dir = 0;
    for (uint32_t i = 0; jim_hal_store_list(FOLDER, i, name, sizeof name, &bytes, &is_dir) == 0; i++) {
        if (name[0] != '.' && (is_dir || !ends_with_jmod(name))) {
            say(JIM_LOG_WARN, FOLDER "/", name, is_dir ? ": a folder: ignored (module files go in modules/ itself)"
                                                     : ": not a .jmod: ignored");
        }
    }
}

/* Whether phase 0 read `path` already (a payload's file where it belongs). */
JIM_COLD static int claimed(const char *path)
{
    char p[JIM_STORE_PATH_MAX + 1u];
    for (unsigned i = 0; i < pay.count; i++) {
        if (mods.claimed[i]) {
            pay_path(i, p);
            if (jim_str_equal(p, path)) {
                return 1;
            }
        }
    }
    return 0;
}

/* The next .jmod of the scan: its path in mods.path, its size; 0 when the scan is through. Phase 0 takes the image's
 * modules first (found by name, linked from the image's copy: no reading); phase 1 the folder, every other file. The
 * order they are read in decides nothing: the lists have their own (audio.c's `listed`). */
JIM_COLD static uint32_t next_file(void)
{
    while (mods.phase == 0 && mods.next_payload < pay.count) {
        const unsigned i = mods.next_payload++;
        pay_path(i, mods.path);
        uint8_t head[12];
        if (jim_hal_store_read(mods.path, 0, head, sizeof head) == (int32_t)sizeof head &&
            jim_get32(head) == JIM_MODFILE_MAGIC && jim_get32(head + 8)) {
            mods.claimed[i] = 1;
            return jim_get32(head + 8);
        }
    }
    mods.phase = 1;
    char name[JIM_STORE_PATH_MAX + 1u];
    while (mods.kind) { /* 1 while the folder is being listed */
        uint32_t bytes = 0;
        int is_dir = 0;
        if (jim_hal_store_list(FOLDER, mods.index++, name, sizeof name, &bytes, &is_dir) != 0) {
            mods.kind = 0;
            break;
        }
        if (is_dir || !ends_with_jmod(name)) {
            continue;
        }
        jim_str_copy(mods.path, (int)sizeof mods.path, FOLDER "/");
        jim_str_append(mods.path, (int)sizeof mods.path, name);
        if (claimed(mods.path)) {
            continue;
        }
        return bytes ? bytes : 1u;
    }
    return 0;
}

JIM_COLD static void scan_done(void)
{
    for (unsigned i = mods.count; i-- > 0;) { /* a file gone: its module goes */
        if (mods.loaded[i].disk && !mods.loaded[i].seen) {
            char id[JIM_MODFILE_ID_MAX + 1u];
            jim_str_copy(id, (int)sizeof id, mods.loaded[i].m->id);
            (void)jim_os_module_unload(id, ": its file is gone");
        }
    }
    mods.scanning = 0;
    if (!mods.ready) {
        first_done("from the modules folder");
    } else {
        apply_defaults(0);
    }
}

/* One step: find the next file, decide from its header whether it changed, and load it: from the image's copy when it
 * is byte for byte one of the image's modules (the same size and CRC: no reading), else read a piece a pass. */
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
            load_from(mods.buffer, mods.bytes, "disk", mods.path, 0, 0) < 0) {
            remember_refused(mods.path, mods.bytes >= 16u ? jim_get32(mods.buffer + 12) : 0u);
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
    uint8_t head[HEAD];
    if (jim_hal_store_read(mods.path, 0, head, sizeof head) != (int32_t)sizeof head) {
        say(JIM_LOG_WARN, mods.path, " refused: ", "not a module file");
        return;
    }
    const uint32_t crc = jim_get32(head + 12);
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
    const int host = jim_get32(head) == JIM_MODFILE_MAGIC && (head[46] | head[47] << 8) == JIM_MODFILE_MACHINE_HOST;
    if (bytes > (host ? JIM_MODFILE_HOST_MAX : JIM_MODFILE_MAX)) {
        say(JIM_LOG_WARN, mods.path, " refused: ", "too big for a module file");
        remember_refused(mods.path, crc);
        return;
    }
    for (unsigned i = 0; i < pay.count; i++) {
        if (pay_crc(i) == crc && pay_bytes(i) == bytes && jim_get32(head) == JIM_MODFILE_MAGIC) {
            mods.first_from_image += !mods.ready;
            if (load_from(pay_file(i), bytes, "disk", mods.path, 0, 0) < 0) {
                remember_refused(mods.path, crc);
            }
            return;
        }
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
    const char *dead = jim_isolate_service(); /* ADR 0019: an isolated module that stopped, named */
    if (dead) {
        (void)jim_os_module_unload(dead, ": isolated, it stopped");
    }
    collect();
    if (mods.arrived && mods.ready && !mods.scanning) { /* a module pushed: an empty fixed place takes it (E265) */
        apply_defaults(0);
    }
    jim_storage_info info;
    if (jim_hal_storage_info(&info) != 0) {
        if (!mods.ready) {
            no_storage();
        }
        return;
    }
    jim_disk_info disk;
    jim_hal_disk_info(&disk);
    if ((!info.ready && !mods.now) || disk.state != JIM_DISK_MODE_OFF) {
        return; /* mounting, or the computer has the files: after the eject */
    }
    if (!pay.done) {
        seed_run();
        (void)jim_hal_storage_info(&info); /* what it wrote isn't a change to read again */
    }
    /* E302: nor are the tape's chunks (E301: a scan a chunk held the loop); E393: nor any file the core wrote outside
     * this folder */
    info.changes -= jim_song_own_changes() + jim_store_own_changes(0);
    if (!mods.scanning && (!mods.ready || info.changes != mods.changes || mods.rescan)) {
        mods.scanning = 1;
        mods.rescan = 0;
        mods.changes = info.changes;
        mods.phase = 0;
        mods.next_payload = 0;
        for (unsigned i = 0; i < SEED_MAX; i++) {
            mods.claimed[i] = 0;
        }
        mods.kind = 1;
        mods.index = 0;
        for (unsigned i = 0; i < mods.count; i++) {
            mods.loaded[i].seen = !mods.loaded[i].disk;
        }
        check_top();
    }
    /* Steps until a file is being read (a chunk a pass) or the pass's budget is spent: 30 ms while the start screen is
     * up, 8 ms after (a frame is 24 ms). */
    const uint32_t hz = jim_hal_cycles_hz(), t0 = jim_hal_cycles(), budget = hz / (mods.ready ? 125u : 33u);
    while (mods.scanning) {
        const int reading = mods.buffer != 0;
        scan_step();
        if (reading || mods.buffer || (hz && jim_hal_cycles() - t0 > budget)) {
            break;
        }
    }
}

JIM_COLD void jim_os_module_start_now(void)
{
    mods.now = 1;
    for (unsigned n = 0; n < 100000u && !mods.ready; n++) {
        jim_modules_tick();
    }
    mods.now = 0;
}
