/*
 * Module files (ADR 0018): every module JimOS runs is one; the image links none (the owner, 2026-12-08). Here:
 *  - loading one while the OS runs, replacing a module of the same id at a block boundary, unloading it;
 *  - the storage's modules folder (docs/plans/m4-modules.md, "The modules folder"), read at start and again whenever
 *    the drive's files change (disk mode's eject, `jimos module install`): how a module is installed;
 *  - the default set: the image's payload of module files, written into the modules folder on the first start of a
 *    new version by the seed rules (seed_run), and with no storage the payload loaded into RAM instead (no_storage);
 *  - the fixed places filled once the folder is read, each with the first module of its kind (apply_defaults).
 * Main loop only.
 *
 * A module file's code and data are one block from the platform's code memory (jim_os_module_setup): on the unit,
 * SDRAM after the image's code, within a CALL of the core. Its state is the core's to place, by role, as any module's
 * (memory.c). A replaced module's block is freed once the audio path has let go of it and a few frames have been
 * drawn (a frame's recorded drawing may point at its strings).
 */
#include "modules.h"

#include "arena.h"
#include "audio.h"
#include "memory.h"
#include "privilege.h"
#include "services.h"
#include "jim/isolate.h"
#include "jim/gfx.h"
#include "jim/hal.h"
#include "jim/os.h"
#include "jim/store.h"

#define LOADED 64u
#define DYING 16u
#define FOLDER "modules"
#define CHUNK 8192u      /* bytes of a file read a pass (on the unit about 12 ms: E120's 1.5 us a byte) */
#define REFUSED 16u      /* files refused, remembered so the next scan doesn't say it again */
#define FRAMES_AFTER 3u  /* frames drawn before a replaced block is freed */
#define HEAD 48u         /* the header's bytes a scan reads first: magic, size, CRC, machine */
#define SEED_MAX 64u     /* modules in a payload, and entries in the seed record, at most */
#define SEED_MAGIC 0x4445534Au /* "JSED": tools/mkseed.py */
#define SEED_HEAD 32u
#define RECORD_PATH "system/seeded"
#define RECORD_MAX 4096u

typedef struct {
    const jim_module *m;
    const jim_module *before;   /* what it replaced that wasn't a file (a module the platform added itself): put back
                                 * when it goes */
    void *block;                /* its code and data (a .jmod), or null */
    uint32_t block_bytes;
    void *handle;               /* the platform's (a host library), or null */
    void (*release)(void *handle);
    uint32_t crc;
    uint8_t disk;   /* from the modules folder: unloaded when its file goes */
    uint8_t privileged; /* ADR 0019: granted (runs as built in), or isolated */
    uint8_t pushed_grant; /* E237: privileged by the push that brought it (push --privileged): this copy only */
    uint8_t asked;      /* its manifest asks for privileges */
    uint32_t caps;      /* ADR 0020: the capabilities its file declares (JIM_MODFILE_CAP_*), the Asked ones only if
                         * granted */
    uint32_t declared;  /* E269: every capability its file declares, granted or not */
    uint32_t pushed_caps; /* E269: the Asked ones granted by the push that brought it (push --grant): this copy only */
    uint32_t version;   /* its file's (major << 16 | minor << 8 | patch): the system service's */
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
        const jim_module *isolated; /* ADR 0019: its isolation closed with it */
        uint32_t mark, frame;
    } dying[DYING];
    jim_arena code;
    int have_code;
    const jim_module *entering; /* ADR 0020: the module enter() takes now (placed, so configured, before it is */
    uint32_t entering_caps;     /* recorded), and the capabilities its file declares */
    uint32_t entering_version;  /* and its version */
    const jim_export *exports;
    uint32_t export_count;
    void (*code_written)(const void *p, uint32_t bytes);
    const jim_module *(*host_open)(const void *library, uint32_t bytes, void **handle, void (**release)(void *));
    char last[160]; /* what the last load or unload did, for the developer's tools: a whole log line (say) */
    int push_privileged; /* E237: the next load_from of a pushed file (no path) is privileged */
    uint32_t push_caps;  /* E269: and the Asked capabilities it is granted (push --grant) */
    /* the privileges asked for and answered no this run (asked again when the file changes) */
    struct {
        char id[JIM_MODFILE_ID_MAX + 1u];
        uint32_t crc;
    } declined[REFUSED];
    unsigned declined_next;
    char asking[JIM_MODFILE_ID_MAX + 1u]; /* the module the question on screen is about */
    char denied[96]; /* why an isolated module was refused: load_from's, off its stack */
    uint32_t asking_crc;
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

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* ---- privileges (ADR 0019) ---- */

JIM_COLD static int declined(const char *id, uint32_t crc)
{
    for (unsigned i = 0; i < REFUSED; i++) {
        if (mods.declined[i].id[0] && mods.declined[i].crc == crc && jim_str_equal(mods.declined[i].id, id)) {
            return 1;
        }
    }
    return 0;
}

/* A module file asking for privileges, without them: the owner is asked on screen (once a file, this run). */
JIM_COLD static void ask(const char *id, const char *name, uint32_t crc)
{
    if (declined(id, crc) || (mods.asking[0] && jim_str_equal(mods.asking, id))) {
        return;
    }
    jim_str_copy(mods.asking, (int)sizeof mods.asking, id);
    mods.asking_crc = crc;
    say(JIM_LOG_INFO, id, " asks for privileges: ", "the owner is asked on screen");
    jim_os_ask_privileges(id, name);
}

JIM_COLD void jim_os_module_ask(const char *id, const char *name, uint32_t crc)
{
    ask(id, name, crc);
}

JIM_COLD void jim_os_module_answer(const char *id, int yes)
{
    if (!id || !mods.asking[0] || !jim_str_equal(id, mods.asking)) {
        return;
    }
    if (yes) {
        (void)jim_os_module_grant(mods.asking, mods.asking_crc); /* the modules folder loads it again with them */
        say(JIM_LOG_INFO, id, ": privileges granted by the owner", "");
    } else {
        jim_str_copy(mods.declined[mods.declined_next].id, (int)sizeof mods.declined[0].id, id);
        mods.declined[mods.declined_next].crc = mods.asking_crc;
        mods.declined_next = (mods.declined_next + 1u) % REFUSED;
        say(JIM_LOG_INFO, id, ": stays isolated (the owner said no)", "");
    }
    mods.asking[0] = 0;
}

JIM_COLD int jim_os_module_privileged(const jim_module *m, int *asked)
{
    for (unsigned i = 0; i < mods.count; i++) {
        if (mods.loaded[i].m == m) {
            if (asked) {
                *asked = mods.loaded[i].asked;
            }
            return mods.loaded[i].privileged;
        }
    }
    return -1;
}

/* ---- E269: the Asked capabilities (ADR 0020, section 1), each granted by itself ---- */

/* What a file is given of what it declares: the Open capabilities always; the Asked ones when the file has privileges,
 * or each one the owner granted to this file (its id and CRC: privilege.c) or to this pushed copy (`pushed`). One it
 * asks without the grant is said in the log, and its service's table is null: the module still loads. */
__attribute__((noinline)) JIM_COLD static uint32_t caps_given(const jim_modfile_info *f, int privileged, uint32_t pushed)
{
    const uint32_t declared = f->requests & JIM_MODFILE_CAPS, asks = declared & JIM_MODFILE_CAPS_ASKED;
    const uint32_t granted = privileged ? asks : asks & (jim_os_module_granted_caps(f->id, f->crc) | pushed);
    if (asks & ~granted) {
        say(JIM_LOG_INFO, f->id, ": not given, until the owner grants it: ", jim_privilege_names(asks & ~granted));
    }
    if (!privileged && (granted & pushed & ~jim_os_module_granted_caps(f->id, f->crc))) {
        say(JIM_LOG_INFO, f->id, ": granted to this pushed copy (push --grant): ",
            jim_privilege_names(granted & pushed));
    }
    return (declared & ~JIM_MODFILE_CAPS_ASKED) | granted;
}

/* Whether the grants as they are now would give the loaded module other Asked capabilities than it has. */
JIM_COLD static int caps_changed(const loaded_t *l)
{
    if (l->privileged) {
        return 0; /* it has all it declares; losing its privileges is privileges_again's own test */
    }
    const uint32_t asks = l->declared & JIM_MODFILE_CAPS_ASKED;
    const uint32_t now = asks & ((l->crc ? jim_os_module_granted_caps(l->m->id, l->crc)
                                         : jim_privilege_caps_id(l->m->id)) | l->pushed_caps);
    return now != (l->caps & JIM_MODFILE_CAPS_ASKED);
}

JIM_COLD int jim_os_module_grants(const jim_module *m, uint32_t *declared, uint32_t *given)
{
    for (unsigned i = 0; i < mods.count; i++) {
        if (mods.loaded[i].m == m) {
            *declared = mods.loaded[i].declared;
            *given = mods.loaded[i].caps;
            return 0;
        }
    }
    return -1;
}

JIM_COLD int jim_os_module_load_granted(const void *file, uint32_t bytes, const char *origin, uint32_t caps, char *why,
                                        uint32_t max)
{
    mods.push_caps = caps & JIM_MODFILE_CAPS_ASKED;
    return jim_os_module_load(file, bytes, origin, why, max);
}

JIM_COLD uint32_t jim_os_module_capabilities(const jim_module *m)
{
    if (m && m == mods.entering) {
        return mods.entering_caps;
    }
    for (unsigned i = 0; i < mods.count; i++) {
        if (mods.loaded[i].m == m) {
            return mods.loaded[i].caps;
        }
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
    jim_arena_init(&mods.code, code, bytes);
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

JIM_COLD static void collect(void)
{
    for (unsigned i = 0; i < DYING; i++) {
        if ((mods.dying[i].block || mods.dying[i].handle) && jim_audio_reached(mods.dying[i].mark) &&
            (int32_t)(jim_os_frames() - mods.dying[i].frame) >= 0) {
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
    l->block_bytes = 0;
    l->handle = handle;
    l->release = release;
    l->crc = crc;
    /* pushed over a file's module: it keeps the file's path, to go back to when it is unloaded */
    const int stands_in = !path && (l->disk || l->path[0]);
    l->privileged = (uint8_t)privileged;
    l->asked = 0;
    l->declared = l->pushed_caps = 0;
    l->caps = mods.entering == m ? mods.entering_caps : 0u;
    l->version = mods.entering == m ? mods.entering_version : 0u;
    l->disk = path != 0;
    l->seen = 1;
    if (!stands_in) {
        jim_str_copy(l->path, (int)sizeof l->path, path ? path : "");
    }
    jim_str_copy(l->origin, (int)sizeof l->origin, origin ? origin : "");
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

/* `s` past `prefix`, or null if it doesn't start with it. */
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
    /* ADR 0019: the owner's grant, or isolated. E237: or a push the developer asked privileged (S5's developer
     * command, from the owner's computer), for this copy in RAM only: never a file read from the storage */
    const int pushed_grant = !no && !path && mods.push_privileged && !jim_os_module_granted(f.id, f.crc);
    const int privileged = !no && (jim_os_module_granted(f.id, f.crc) || pushed_grant);
    const uint32_t pushed_caps = path ? 0u : mods.push_caps; /* E269: push --grant, as push --privileged: never a file */
    mods.push_privileged = 0;
    mods.push_caps = 0;
    if (pushed_grant) {
        say(JIM_LOG_INFO, f.id, ": privileged: ", "the owner's grant for this pushed copy (push --privileged)");
    }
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
    int isolating = 0;
    if (!no && !privileged) {
        const char *w = 0;
        if (jim_isolate_open(m, block, block ? f.block_bytes : 0u, &w) != 0) {
            no = w; /* a module that can't run isolated needs privileges */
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
    mods.entering_caps = no ? 0u : caps_given(&f, privileged, pushed_caps); /* E269: the Asked ones as granted */
    mods.entering_version = f.version;
    if (!no && enter(m, block, handle, release, origin, f.crc, path, privileged, mods.denied, sizeof mods.denied) != 0) {
        no = mods.denied;
    } else if (!no) {
        find(m->id)->block_bytes = block ? f.block_bytes : 0u;
        find(m->id)->pushed_grant = (uint8_t)pushed_grant;
        find(m->id)->asked = (f.requests & JIM_MODFILE_ASKS_PRIVILEGED) != 0;
        find(m->id)->declared = f.requests & JIM_MODFILE_CAPS;
        find(m->id)->pushed_caps = pushed_caps;
    }
    mods.entering = 0;
    if (isolating && no) {
        jim_isolate_close(m);
    }
    if (f.id && !privileged && (f.requests & JIM_MODFILE_ASKS_PRIVILEGED)) {
        ask(f.id, f.name, f.crc); /* loaded isolated (or refused): the owner may grant it */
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

JIM_COLD int jim_os_module_load_privileged(const void *file, uint32_t bytes, const char *origin, char *why,
                                          uint32_t max)
{
    mods.push_privileged = 1;
    return jim_os_module_load(file, bytes, origin, why, max);
}

JIM_COLD int jim_os_module_load(const void *file, uint32_t bytes, const char *origin, char *why, uint32_t max)
{
    return load_from(file, bytes, origin, 0, why, max) == 0 ? 0 : -1;
}

JIM_COLD int jim_os_module_add(const jim_module *m, const char *origin, void *handle, void (*release)(void *handle),
                               char *why, uint32_t max)
{
    char reason[80] = "";
    const int privileged = m && jim_privilege_granted_id(m->id); /* a host library has no file: its id's grant */
    const char *w = 0;
    if (m && !privileged && jim_isolate_open(m, 0, 0, &w) != 0) {
        set_why(why, max, w);
        say(JIM_LOG_WARN, m->id ? m->id : "a module", " refused: ", w);
        return -1;
    }
    if (!m || enter(m, 0, handle, release, origin, 0, 0, privileged, reason, sizeof reason) != 0) {
        if (m && !privileged) {
            jim_isolate_close(m);
        }
        set_why(why, max, m ? reason : "no module");
        say(JIM_LOG_WARN, m && m->id ? m->id : "a module", " refused: ", m ? reason : "none");
        return -1;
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

/* ---- the default set: the image's payload (tools/mkseed.py) ---- */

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
    const uint32_t count = get32(p + 8);
    if (get32(p) != SEED_MAGIC || get32(p + 4) != 1u || get32(p + 12) != bytes || count > SEED_MAX) {
        jim_hal_log(JIM_LOG_ERROR, "module", "the image's default modules are damaged: none used");
        return;
    }
    uint32_t at = SEED_HEAD;
    for (uint32_t i = 0; i < count; i++) {
        jim_modfile_info f;
        const uint32_t n = at + 12u <= bytes ? get32(p + at + 8u) : 0u;
        const char *no = n && n <= bytes - at ? jim_modfile_check(p + at, n, &f) : "cut short";
        if (no) {
            say(JIM_LOG_ERROR, "the image's default modules: ", no, ": none used");
            return;
        }
        pay.at[i] = at;
        at += (n + 3u) & ~3u;
    }
    pay.data = p;
    pay.count = count;
    pay.key = get32(p + 16);
}

static const uint8_t *pay_file(unsigned i)
{
    return pay.data + pay.at[i];
}

static uint32_t pay_bytes(unsigned i)
{
    return get32(pay_file(i) + 8);
}

static uint32_t pay_crc(unsigned i)
{
    return get32(pay_file(i) + 12);
}

static uint32_t pay_version(unsigned i)
{
    return get32(pay_file(i) + 48);
}

static const char *pay_id(unsigned i)
{
    const uint8_t *f = pay_file(i);
    return (const char *)f + get32(f + 88) + get32(f + 96);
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
    if (jim_hal_store_read(path, 0, head, sizeof head) != (int32_t)sizeof head || get32(head) != JIM_MODFILE_MAGIC) {
        return -1;
    }
    const uint32_t bytes = get32(head + 8), crc = get32(head + 12);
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

static uint32_t number_at(const char **s)
{
    uint32_t v = 0;
    for (; **s >= '0' && **s <= '9'; (*s)++) {
        v = v * 10u + (uint32_t)(**s - '0');
    }
    return v;
}

/* "1.2.3" as the header's version (a byte each, major from bit 16). */
static uint32_t version_at(const char **s)
{
    for (; **s == ' '; (*s)++) {
    }
    uint32_t v = number_at(s) << 16;
    if (**s == '.') {
        (*s)++;
        v |= (number_at(s) & 255u) << 8;
    }
    if (**s == '.') {
        (*s)++;
        v |= number_at(s) & 255u;
    }
    return v;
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
            rec.e[rec.count].version = version_at(&s);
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

JIM_COLD static void record_write(void)
{
    char *t = record_text;
    const int max = (int)RECORD_MAX;
    jim_str_copy(t, max, "# JimOS: the default modules its versions have written into modules/ (ADR 0018): id, "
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

/* ADR 0019: the default set ships granted, each seeded file's grant bound to its CRC (a file the owner replaces has
 * none until granted again). */
JIM_COLD static void seed_grant(const char *id, uint32_t crc)
{
    (void)jim_os_module_grant(id, crc);
}

static void seed_say(const char *path, const char *what)
{
    char line[160];
    jim_str_copy(line, (int)sizeof line, path);
    jim_str_append(line, (int)sizeof line, what);
    jim_hal_log(JIM_LOG_INFO, "seed", line);
}

/* The seed rules (ADR 0018, "The default set"), once a start, before the modules folder is read: a payload whose key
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
        const uint32_t file_crc = n == (int32_t)sizeof head && get32(head) == JIM_MODFILE_MAGIC ? get32(head + 12) : 0u;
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
        if (write || file_crc == crc) {
            seed_grant(pay_id(i), crc);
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

/* The fixed places filled once the modules folder has been read, before the saved setup comes back (which replaces
 * them). The OS names no module (the owner, 2026-12-09; ADR 0018, "The fixed places"): each place takes the first
 * installed module of its kind, in the order the modules were read (the folder's, or the image's payload); a channel's
 * source the first instrument of that channel (a JIM_FLAG_DRUM_ENV synth is the drum channel's, any other the
 * synth's: audio.c's jim_os_instrument_add). The chains (effects, modulators, note effects) start empty. The
 * multitrack first, so the mixer finds its tracks. After each later reading, and after a module pushed into RAM, an
 * empty place is filled so too (a synth installed into an empty JimOS plays at once); a place that has a module is
 * never touched, so a choice the owner made stays. The input (E265) is the inputs list's first row (os.c's
 * use_source(0)): on the unit the OS starts before the folder is read, so its own first choice finds none. */
JIM_COLD static void apply_defaults(int first)
{
    static const struct {
        jim_unit unit;
        uint32_t kind;
        const char *name;
    } places[] = {
        { JIM_UNIT_TAPE, JIM_MODULE_TAPE, "the tape" },       { JIM_UNIT_MIXER, JIM_MODULE_MIXER, "the mixer" },
        { JIM_UNIT_SYNTH, JIM_MODULE_SYNTH, "the synth" },    { JIM_UNIT_DRUM, JIM_MODULE_SYNTH, "the drum" },
        { JIM_UNIT_CLOCK, JIM_MODULE_CLOCK, "the clock" },    { JIM_UNIT_RECORDER, JIM_MODULE_RECORDER, "the album" },
        { JIM_UNIT_INPUT, JIM_MODULE_INPUT, "the input" },
    };
    mods.arrived = 0;
    for (unsigned i = 0; i < sizeof places / sizeof places[0]; i++) {
        const jim_unit unit = places[i].unit;
        if (jim_os_slot_module(unit, 0)) {
            continue;
        }
        const int source = unit == JIM_UNIT_SYNTH || unit == JIM_UNIT_DRUM;
        const jim_module *m = 0;
        if (source) {
            const jim_module *const *list;
            m = jim_os_instruments(unit, &list) ? list[0] : 0;
        } else {
            const jim_module *list[1];
            m = jim_audio_catalogue_of(places[i].kind, list, 1u) ? list[0] : 0;
        }
        if (!m) {
            if (first) {
                say(JIM_LOG_INFO, "none installed for ", places[i].name, ": left empty");
            }
        } else if (unit == JIM_UNIT_INPUT) {
            jim_audio_post(JIM_ACTION_HOST_INPUT_ROUTE, JIM_ROUTE_NONE); /* its init asks for its own (E212) */
            if (jim_os_put(unit, 0, m)) {
                say(JIM_LOG_WARN, m->id, " refused at its place", "");
            } else {
                jim_audio_post(JIM_ACTION_HOST_INPUT_SOURCE, 0); /* the list's first row */
                char line[48]; /* not say(): `last` stays what the load said, for the developer's tools */
                jim_str_copy(line, (int)sizeof line, "input: ");
                jim_str_append(line, (int)sizeof line, m->name);
                jim_hal_log(JIM_LOG_INFO, "module", line);
            }
        } else if (source ? jim_os_set_source(unit, m, 0, 0, 0, 0, 0) : jim_os_put(unit, 0, m)) {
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
        seed_grant(pay_id(i), get32((const uint8_t *)pay_file(i) + 12)); /* the default set: granted, as seeded */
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
 * modules first, in the payload's order (the order the lists show them in, whatever the folder's order); phase 1 the
 * kinds' folders, every other file. */
JIM_COLD static uint32_t next_file(void)
{
    while (mods.phase == 0 && mods.next_payload < pay.count) {
        const unsigned i = mods.next_payload++;
        pay_path(i, mods.path);
        uint8_t head[12];
        if (jim_hal_store_read(mods.path, 0, head, sizeof head) == (int32_t)sizeof head &&
            get32(head) == JIM_MODFILE_MAGIC && get32(head + 8)) {
            mods.claimed[i] = 1;
            return get32(head + 8);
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

/* ADR 0019: the grants read again; a module file whose privileges they changed loads again (its file read anew), and
 * the files refused are tried again (one may have been refused for wanting privileges). */
__attribute__((noinline)) JIM_COLD static void privileges_again(void)
{
    jim_privilege_read();
    if (!jim_privilege_changed()) {
        return;
    }
    for (unsigned i = 0; i < mods.count; i++) {
        loaded_t *l = &mods.loaded[i];
        const int now = l->block ? jim_os_module_granted(l->m->id, l->crc) : jim_privilege_granted_id(l->m->id);
        if ((now != l->privileged && !l->pushed_grant) || caps_changed(l)) { /* E269: or what it was granted */
            if (l->disk) {
                l->crc = 0; /* not the same file to the scan: read and loaded again */
            } else {
                say(JIM_LOG_INFO, l->m->id, ": its grants changed: ", "push it again for them to apply");
            }
        }
    }
    for (unsigned i = 0; i < REFUSED; i++) {
        mods.refused[i].path[0] = 0;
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
            remember_refused(mods.path, mods.bytes >= 16u ? get32(mods.buffer + 12) : 0u);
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
    const uint32_t crc = get32(head + 12);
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
    const int host = get32(head) == JIM_MODFILE_MAGIC && (head[46] | head[47] << 8) == JIM_MODFILE_MACHINE_HOST;
    if (bytes > (host ? JIM_MODFILE_HOST_MAX : JIM_MODFILE_MAX)) {
        say(JIM_LOG_WARN, mods.path, " refused: ", "too big for a module file");
        remember_refused(mods.path, crc);
        return;
    }
    for (unsigned i = 0; i < pay.count; i++) {
        if (pay_crc(i) == crc && pay_bytes(i) == bytes && get32(head) == JIM_MODFILE_MAGIC) {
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
    jim_privilege_tick(); /* ADR 0019: the grants written once changed */
    if (!mods.scanning && (!mods.ready || info.changes != mods.changes || mods.rescan)) {
        privileges_again();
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
