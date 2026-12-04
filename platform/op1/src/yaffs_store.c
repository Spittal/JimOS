/* The RAM store kept in the stock storage area (yaffs_store.h). */
#include "yaffs_store.h"

#include "jim/gfx.h"
#include "jim/hal.h"
#include "jim/module.h"
#include "store_ram.h"

#define PAGE 2048u
#define HEADER 32u
#define MAGIC 0x3153594Au /* "JYS1" */
#define QUIET_MS 2000u
#define DIR "/jimos"
#define NAME "store"
#define TABLE_MAX 16384u

#if defined(__bfin__)
#define IN_SDRAM __attribute__((section(".sdram")))
#else
#define IN_SDRAM
#endif

enum { IDLE, SAVE_PAGES, SAVE_REMOVE, SWEEP };

static struct {
    jim_yaffs fs;
    jim_yaffs_writer w;
    int (*retire)(void);
    jim_yaffs_page_fn page_read;
    void *memory;
    uint32_t memory_bytes;
    int state, job, retired, full; /* full: the mount scans everything (else only JimOS's blocks: E127) */
    /* loading */
    uint32_t candidate, rejected[8], rejected_count, size, read, table_bytes, data_bytes;
    uint32_t data_sum, table_sum, loaded, adopted_at, expect_gen, begin_gen;
    int merged; /* a file saved since start was kept: the merged store wants saving */
    uint8_t *staging; /* the store's free memory, where the snapshot's data is read */
    /* saving */
    uint32_t saved_gen, seen_gen, changed_at, gen, id, chunk, total, saves, sweep_left, failures;
    uint32_t sum_at, sum_table, sum_data; /* the snapshot's sums, SUM_SLICE bytes a pass (E132: 81 KB took 26 ms) */
    uint8_t header[HEADER];
    jim_yaffs_flash flash;
    int touched;
    /* M7 (ADR 0010): a big file written while it grows, at /jimos/files/<path> */
    int stream_open;
    uint32_t stream_id, stream_dir, stream_head, stream_chunks; /* chunks written, the first with the header's room */
    uint32_t stream_fill, stream_total;                         /* bytes in stream_page; bytes taken in all */
    int stream_phase;                                           /* ending: 0 the last part, 1 the header, 2 the older */
    char stream_name[64];
    int resave; /* the snapshot loaded doesn't record this filesystem's state: save once, for a fast next start */
    int want_full; /* the stock firmware's items aren't known: saves make the next start read everything */
} st IN_SDRAM;
#define SUM_SLICE 8192u /* bytes summed a main-loop pass: about 2.6 ms on the unit (E132) */
/* The stock firmware's top-level items (jim_op1_yaffs_store_item); count -1: not known */
static struct {
    int count;
    uint32_t id[JIM_STORAGE_ITEMS_MAX], bytes[JIM_STORAGE_ITEMS_MAX];
    char name[JIM_STORAGE_ITEMS_MAX][JIM_STORAGE_ITEM_NAME];
} items IN_SDRAM;
static uint8_t table[TABLE_MAX] IN_SDRAM;
static uint8_t page[PAGE] IN_SDRAM;
static uint8_t stream_page[PAGE] IN_SDRAM, stream_first[PAGE] IN_SDRAM; /* the chunk filling; the first, kept */

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static uint32_t fnv(uint32_t h, const uint8_t *p, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        h = (h ^ p[i]) * 0x01000193u;
    }
    return h;
}

JIM_COLD static int same(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

/* The newest /jimos/store not yet rejected, or 0. */
JIM_COLD static uint32_t newest_store(void)
{
    const uint32_t dir = jim_yaffs_lookup(&st.fs, DIR);
    uint32_t best = 0;
    for (uint32_t i = 0; dir; i++) {
        const uint32_t e = jim_yaffs_entry(&st.fs, dir, i);
        if (!e) {
            break;
        }
        const jim_yaffs_object *o = jim_yaffs_object_of(&st.fs, e);
        int rejected = 0;
        for (uint32_t k = 0; k < st.rejected_count; k++) {
            rejected |= st.rejected[k] == e;
        }
        if (o->type == JIM_YAFFS_FILE && same(jim_yaffs_name(&st.fs, o), NAME) && !rejected && e > best) {
            best = e;
        }
    }
    return best;
}

/* A mount from the start: fast (only JimOS's blocks) or full. */
JIM_COLD static int mount(int full)
{
    st.full = full;
    st.state = JIM_YAFFS_STORE_MOUNTING;
    items.count = -1;
    st.rejected_count = 0;
    if (jim_yaffs_begin(&st.fs, st.page_read, 0, st.memory, st.memory_bytes)) {
        st.state = JIM_YAFFS_STORE_FAILED;
        return -1;
    }
    st.fs.jimos_only = !full;
    st.fs.skip_te_data = 1; /* E129: the index holds JimOS's files' chunks only */
    jim_yaffs_writer_init(&st.w, &st.fs, st.flash);
    return 0;
}

JIM_COLD int jim_op1_yaffs_store_begin(jim_yaffs_page_fn read, jim_yaffs_flash flash, void *memory, uint32_t bytes,
                                       int (*retire)(void))
{
    st.retire = retire;
    st.state = JIM_YAFFS_STORE_MOUNTING;
    st.job = IDLE;
    st.retired = 0;
    st.rejected_count = 0;
    st.loaded = 0;
    st.saves = 0;
    st.saved_gen = st.seen_gen = st.begin_gen = jim_op1_store_generation();
    st.resave = 0;
    st.want_full = 0;
    st.touched = 0;
    st.page_read = read;
    st.memory = memory;
    st.memory_bytes = bytes;
    st.flash = flash;
    return mount(0);
}

JIM_COLD static void items_ready(void);

/* The next snapshot to try, or none: ready (saving what the store holds if there was no snapshot to load). */
JIM_COLD static void choose(void)
{
    st.candidate = newest_store();
    if (!st.candidate && !st.full) {
        (void)mount(1); /* nothing JimOS's found the fast way (or /jimos isn't in a marked block yet): all of it */
        return;
    }
    if (!st.candidate) {
        st.state = JIM_YAFFS_STORE_READY;
        st.saved_gen = jim_op1_store_generation() - 1u; /* save what's there (region A's): the migration */
        items_ready();
        return;
    }
    st.state = JIM_YAFFS_STORE_LOADING;
    st.read = 0;
    st.size = jim_yaffs_object_of(&st.fs, st.candidate)->size;
}

JIM_COLD static void reject(void)
{
    if (st.rejected_count < sizeof st.rejected / sizeof st.rejected[0]) {
        st.rejected[st.rejected_count++] = st.candidate;
        choose();
    } else if (!st.full) {
        (void)mount(1);
    } else {
        st.state = JIM_YAFFS_STORE_FAILED;
    }
}

/* A step of loading: the header and table, then the data into the store's free memory, a page a step; checked; then
 * the files adopted in the order of their place in the data (most often where they already are: no copy). */
JIM_COLD static void load_step(void)
{
    if (st.read && jim_op1_store_generation() != st.expect_gen) {
        st.read = 0; /* the store was written meanwhile, over the staging: start again */
        return;
    }
    if (st.read == 0) {
        uint8_t *table_part;
        uint32_t used, table_size;
        uint8_t *memory;
        jim_op1_store_parts(&table_part, &table_size, &memory, &used);
        uint32_t free_bytes;
        jim_op1_store_free(&st.staging, &free_bytes);
        if (jim_yaffs_read(&st.fs, st.candidate, 0, st.header, HEADER) != (int32_t)HEADER ||
            le32(st.header) != MAGIC || le32(st.header + 4) != table_size || table_size > TABLE_MAX ||
            le32(st.header + 8) > free_bytes || st.size != HEADER + le32(st.header + 4) + le32(st.header + 8) ||
            le32(st.header + 20) != fnv(0x811C9DC5u, st.header, 20)) {
            reject();
            return;
        }
        if (le32(st.header + 24) != st.fs.te_max_sequence) { /* TE's code wrote since that save */
            if (!st.full) {
                (void)mount(1); /* the fast mount can't be trusted: all of it */
                return;
            }
            st.resave = 1; /* record this filesystem's state, for a fast next start */
        } else if (!st.full && le32(st.header + 28) > st.fs.max_object) {
            st.fs.max_object = le32(st.header + 28); /* TE's objects too: new ids above them all */
        }
        st.table_bytes = le32(st.header + 4);
        st.data_bytes = le32(st.header + 8);
        st.read = HEADER;
        st.expect_gen = jim_op1_store_generation();
        st.merged = 0;
        st.table_sum = st.data_sum = 0x811C9DC5u;
        st.adopted_at = 0;
        return;
    }
    if (st.read < st.size) { /* a page: table bytes to `table`, data bytes to the staging */
        const uint32_t n = st.size - st.read < PAGE ? st.size - st.read : PAGE;
        if (jim_yaffs_read(&st.fs, st.candidate, st.read, page, n) != (int32_t)n) {
            reject();
            return;
        }
        for (uint32_t i = 0; i < n; i++) { /* summed as it comes, a page a pass (E132: at once, 26 ms) */
            const uint32_t at = st.read + i - HEADER;
            if (at < st.table_bytes) {
                table[at] = page[i];
                st.table_sum = (st.table_sum ^ page[i]) * 0x01000193u;
            } else {
                st.staging[at - st.table_bytes] = page[i];
                st.data_sum = (st.data_sum ^ page[i]) * 0x01000193u;
            }
        }
        st.read += n;
        if (st.read == st.size) {
            if (st.table_sum != le32(st.header + 12) || st.data_sum != le32(st.header + 16)) {
                reject();
            }
        }
        return;
    }
    /* adopt: the file at the lowest place not yet adopted */
    uint32_t best = 0xFFFFFFFFu, best_at = 0xFFFFFFFFu, best_size = 0;
    const char *best_path = 0;
    for (unsigned i = 0;; i++) {
        const char *path;
        uint32_t at, size;
        const int r = jim_op1_store_table_entry(table, st.table_bytes, i, &path, &at, &size);
        if (r < 0 && i >= JIM_OP1_STORE_FILES) {
            break;
        }
        if (r == 0 && at >= st.adopted_at && at < best_at && at + size <= st.data_bytes) {
            best = i, best_at = at, best_size = size, best_path = path;
        }
    }
    if (best == 0xFFFFFFFFu) {
        st.state = JIM_YAFFS_STORE_READY;
        st.seen_gen = jim_op1_store_generation();
        /* as saved, unless the store holds more than the snapshot: a file kept, or any write since start not ours */
        st.merged |= st.seen_gen - st.begin_gen != st.loaded;
        st.saved_gen = st.merged || st.resave ? st.seen_gen - 1u : st.seen_gen;
        items_ready();
        return;
    }
    st.adopted_at = best_at + (best_size ? best_size : 1u);
    if (jim_hal_store_read(best_path, 0, page, 1) >= 0) {
        st.merged = 1; /* saved since start: kept */
        return;
    }
    if (jim_hal_store_write(best_path, st.staging + best_at, best_size, 0, 0) == 0) {
        st.loaded++;
        st.expect_gen++;
    }
}

/* The snapshot's byte `at` (header, table, memory). */
JIM_COLD static uint8_t snapshot_byte(uint32_t at, const uint8_t *tbl, uint32_t table_bytes, const uint8_t *memory)
{
    return at < HEADER ? st.header[at] : at - HEADER < table_bytes ? tbl[at - HEADER] : memory[at - HEADER - table_bytes];
}

JIM_COLD static void abandon(void)
{
    if (st.id) {
        (void)jim_yaffs_remove_id(&st.w, st.id); /* the partial copy (size 0): gone */
    }
    st.id = 0;
    st.job = IDLE;
}

JIM_COLD static void save_step(void)
{
    uint8_t *tbl, *memory;
    uint32_t table_bytes, used;
    jim_op1_store_parts(&tbl, &table_bytes, &memory, &used);
    if (st.job == SAVE_PAGES) {
        if (jim_op1_store_generation() != st.gen) {
            abandon();
            return;
        }
        if (st.chunk == 0) { /* the header, then the file's first header */
            if (st.sum_at < table_bytes + used) { /* the sums first, a slice a pass */
                const uint32_t end = st.sum_at + SUM_SLICE < table_bytes + used ? st.sum_at + SUM_SLICE : table_bytes + used;
                if (st.sum_at < table_bytes) {
                    const uint32_t to = end < table_bytes ? end : table_bytes;
                    st.sum_table = fnv(st.sum_table, tbl + st.sum_at, to - st.sum_at);
                    st.sum_at = to;
                }
                if (st.sum_at >= table_bytes && end > st.sum_at) {
                    st.sum_data = fnv(st.sum_data, memory + (st.sum_at - table_bytes), end - st.sum_at);
                    st.sum_at = end;
                }
                if (st.sum_at < table_bytes + used) {
                    return;
                }
            }
            const int ready = jim_yaffs_ready_step(&st.w); /* a NAND operation a pass (E132) */
            if (ready) {
                if (ready < 0) {
                    abandon();
                }
                return;
            }
            put32(st.header, MAGIC);
            put32(st.header + 4, table_bytes);
            put32(st.header + 8, used);
            put32(st.header + 12, st.sum_table);
            put32(st.header + 16, st.sum_data);
            put32(st.header + 20, fnv(0x811C9DC5u, st.header, 20));
            /* E127: the next start's fast mount checks these (not this state while the stock firmware's items
             * aren't known: that start then reads everything, and records them) */
            put32(st.header + 24, st.fs.te_max_sequence ^ (st.want_full ? 1u : 0u));
            put32(st.header + 28, st.fs.max_object);
            st.total = HEADER + table_bytes + used;
            const uint32_t dir = jim_yaffs_lookup(&st.fs, DIR);
            if (dir && !st.touched) { /* /jimos's header into a block carrying JimOS's mark (E127), once a start */
                const jim_yaffs_object *o = jim_yaffs_object_of(&st.fs, dir);
                uint8_t mark[4];
                if (st.page_read(0, o->header >> 6, 0, PAGE, mark, sizeof mark) == 0 &&
                    !(mark[1] == 'J' && mark[2] == 'I' && mark[3] == 'M')) {
                    (void)jim_yaffs_touch(&st.w, dir);
                }
                st.touched = 1;
            }
            st.id = dir || jim_yaffs_mkdir(&st.w, "/", "jimos") ? jim_yaffs_open_new(&st.w, DIR, NAME, 1) : 0;
            st.chunk = 1;
            if (!st.id) {
                st.saved_gen = st.gen; /* no room, or a flash error: not saved; tried again at the next change */
                st.failures++;
                st.job = IDLE;
            }
            return;
        }
        const int ready = jim_yaffs_ready_step(&st.w); /* a NAND operation a pass (E132) */
        if (ready) {
            if (ready < 0) {
                abandon();
            }
            return;
        }
        const uint32_t at = (st.chunk - 1u) * PAGE;
        if (at < st.total) {
            const uint32_t n = st.total - at < PAGE ? st.total - at : PAGE;
            for (uint32_t i = 0; i < n; i++) {
                page[i] = snapshot_byte(at + i, tbl, table_bytes, memory);
            }
            if (jim_yaffs_append(&st.w, st.id, st.chunk, page, n)) {
                abandon();
                return;
            }
            st.chunk++;
            return;
        }
        if (jim_yaffs_close_new(&st.w, st.id, st.total)) {
            abandon();
            return;
        }
        st.saved_gen = st.gen;
        st.saves++;
        st.job = SAVE_REMOVE;
        return;
    }
    if (st.job == SAVE_REMOVE) { /* the older snapshots, one a step; then region A, once */
        if (jim_yaffs_ready_step(&st.w) > 0) {
            return; /* (a failure: the removal below fails too, and is tried again at the next save) */
        }
        const uint32_t dir = jim_yaffs_lookup(&st.fs, DIR);
        for (uint32_t i = 0; dir; i++) {
            const uint32_t e = jim_yaffs_entry(&st.fs, dir, i);
            if (!e) {
                break;
            }
            const jim_yaffs_object *o = jim_yaffs_object_of(&st.fs, e);
            if (e != st.id && o->type == JIM_YAFFS_FILE && same(jim_yaffs_name(&st.fs, o), NAME)) {
                (void)jim_yaffs_remove_id(&st.w, e);
                return;
            }
        }
        if (!st.retired && st.retire && st.retire()) {
            return; /* region A, a block a step */
        }
        st.retired = 1;
        st.id = 0;
        st.job = SWEEP;
        st.sweep_left = JIM_YAFFS_BLOCKS - JIM_YAFFS_FIRST_BLOCK;
        return;
    }
    if (st.job == SWEEP) { /* JimOS's garbage, a block a step, once round */
        if (st.stream_open) {
            return; /* a file being written has size 0 until its end: its pages would look dead */
        }
        if (st.sweep_left == 0 || jim_yaffs_collect(&st.w) < 0) {
            st.job = IDLE;
            return;
        }
        st.sweep_left--;
    }
}

JIM_COLD void jim_op1_yaffs_store_tick(uint32_t now_ms)
{
    if (st.state == JIM_YAFFS_STORE_MOUNTING) {
        const int r = jim_yaffs_step(&st.fs);
        if (r < 0) {
            st.state = JIM_YAFFS_STORE_FAILED;
        } else if (r == 0) {
            choose();
        }
        return;
    }
    if (st.state == JIM_YAFFS_STORE_LOADING) {
        load_step();
        return;
    }
    if (st.state != JIM_YAFFS_STORE_READY) {
        return;
    }
    const uint32_t gen = jim_op1_store_generation();
    if (gen != st.seen_gen) {
        st.seen_gen = gen;
        st.changed_at = now_ms;
    }
    if (st.job == IDLE || st.job == SWEEP) {
        if (gen != st.saved_gen && now_ms - st.changed_at >= QUIET_MS) {
            st.job = SAVE_PAGES; /* a sweep in progress gives way */
            st.gen = gen;
            st.chunk = 0;
            st.sum_at = 0;
            st.sum_table = st.sum_data = 0x811C9DC5u;
            st.id = 0;
            return;
        }
        if (st.job == IDLE) {
            return;
        }
    }
    const uint32_t job = st.job, chunk = st.chunk, t0 = jim_hal_cycles();
    save_step();
    const uint32_t hz = jim_hal_cycles_hz(), us = hz >= 1000000u ? (jim_hal_cycles() - t0) / (hz / 1000000u) : 0u;
    if (us >= 8000u) { /* a main-loop pass this long shows (the UI's smoothness): which step it was */
        char line[64], n[12];
        static const char *const jobs[] = { "idle", "pages", "remove", "sweep" };
        jim_str_copy(line, sizeof line, "slow step: ");
        jim_str_append(line, sizeof line, job < 4u ? jobs[job] : "?");
        jim_str_append(line, sizeof line, " chunk ");
        jim_decimal(n, (int32_t)chunk);
        jim_str_append(line, sizeof line, n);
        jim_str_append(line, sizeof line, ", us ");
        jim_decimal(n, (int32_t)us);
        jim_str_append(line, sizeof line, n);
        jim_hal_log(JIM_LOG_INFO, "store", line);
    }
}

int jim_op1_yaffs_store_state(void)
{
    return st.state;
}

int jim_op1_yaffs_store_saving(void)
{
    return st.job == SAVE_PAGES || st.job == SAVE_REMOVE;
}

uint32_t jim_op1_yaffs_store_loaded(void)
{
    return st.loaded;
}

uint32_t jim_op1_yaffs_store_saves(void)
{
    return st.saves;
}

const jim_yaffs *jim_op1_yaffs_store_fs(void)
{
    return &st.fs;
}

int jim_op1_yaffs_store_full(void)
{
    return st.full;
}

/* The settings' storage page: from the mount's block counts (every block's first spare is read, in a fast mount
 * too) as the writer keeps them, and the big files' sizes from the index. No NAND access. */
JIM_COLD void jim_op1_yaffs_store_area(jim_storage_info *out)
{
    const jim_yaffs *fs = &st.fs;
    const uint32_t block = 64u * PAGE;
    out->block_bytes = block;
    out->ready = st.state == JIM_YAFFS_STORE_READY || st.state == JIM_YAFFS_STORE_FAILED;
    if (st.state != JIM_YAFFS_STORE_READY) { /* mounting or loading (a fast mount may start again, full), or none */
        out->area_bytes = out->free_bytes = out->reserve_bytes = out->stock_bytes = out->jimos_bytes = 0;
        out->bad_bytes = out->streamed_bytes = 0;
        out->stock_items = -1;
        return;
    }
    uint32_t jimos = 0; /* blocks with the mark still in use (a collected block keeps its bit; it's free now) */
    for (uint32_t i = 0; i < sizeof fs->marked; i++) {
        for (unsigned v = (unsigned)(fs->marked[i] & (uint8_t)~fs->free_map[i]); v; v &= v - 1u) {
            jimos++;
        }
    }
    const uint32_t used = fs->blocks_used + fs->blocks_checkpoint;
    out->area_bytes = (JIM_YAFFS_BLOCKS - JIM_YAFFS_FIRST_BLOCK) * block;
    out->free_bytes = fs->blocks_free * block;
    out->reserve_bytes = JIM_YAFFS_RESERVE * block;
    out->jimos_bytes = jimos * block;
    out->stock_bytes = (used > jimos ? used - jimos : 0u) * block;
    out->bad_bytes = fs->blocks_retired * block;
    /* the files under /jimos/files, walked (a few objects: JimOS's) */
    uint32_t stack[4], at[4], depth = 0, bytes = 0;
    stack[0] = jim_yaffs_lookup(fs, DIR "/files");
    at[0] = 0;
    while (stack[0]) {
        const uint32_t e = jim_yaffs_entry(fs, stack[depth], at[depth]++);
        if (!e) {
            if (!depth) {
                break;
            }
            depth--;
            continue;
        }
        const jim_yaffs_object *o = jim_yaffs_object_of(fs, e);
        if (o && o->type == JIM_YAFFS_FILE && !(st.stream_open && e == st.stream_id)) {
            bytes += o->size;
        } else if (o && o->type == JIM_YAFFS_DIR && depth + 1u < sizeof stack / sizeof stack[0]) {
            stack[++depth] = e;
            at[depth] = 0;
        }
    }
    out->streamed_bytes = bytes;
    out->stock_items = items.count;
}

/* The stock firmware's items from the index: every live file not under /jimos, its size added to its top-level
 * ancestor's (a file at the root is its own item); the top-level directories listed even when empty. Only after a
 * mount that read everything (a fast one indexes JimOS's blocks only). A few hundred objects: one pass, at ready. */
JIM_COLD static void items_from_index(void)
{
    const jim_yaffs *fs = &st.fs;
    const uint32_t mine = jim_yaffs_lookup(fs, DIR);
    items.count = 0;
    for (uint32_t i = 0; i < fs->object_count; i++) {
        const jim_yaffs_object *o = &fs->objects[i];
        if (!o->live || o->id == JIM_YAFFS_ROOT || (o->type != JIM_YAFFS_FILE && o->type != JIM_YAFFS_DIR)) {
            continue;
        }
        const jim_yaffs_object *top = o;
        for (unsigned depth = 0; top && top->parent != JIM_YAFFS_ROOT && depth < 32u; depth++) {
            top = jim_yaffs_object_of(fs, top->parent);
        }
        if (!top || top->parent != JIM_YAFFS_ROOT || !top->live || top->id == mine) {
            continue; /* JimOS's, or not reachable from the root */
        }
        if (o->type == JIM_YAFFS_DIR && o != top) {
            continue; /* a directory inside one: its files count */
        }
        int k = 0;
        while (k < items.count && items.id[k] != top->id) {
            k++;
        }
        if (k == items.count) {
            if (items.count == (int)JIM_STORAGE_ITEMS_MAX) {
                continue; /* more top-level items than kept: rare (a unit's root has five); in the rest */
            }
            items.id[k] = top->id;
            items.bytes[k] = 0;
            const char *name = jim_yaffs_name(fs, top);
            unsigned n = 0;
            for (; name[n] && n + 1u < JIM_STORAGE_ITEM_NAME; n++) {
                items.name[k][n] = name[n];
            }
            items.name[k][n] = 0;
            items.count++;
        }
        if (o->type == JIM_YAFFS_FILE) {
            items.bytes[k] += o->size;
        }
    }
}

/* The items as the store's file keeps them: a count, then each its name (JIM_STORAGE_ITEM_NAME bytes) and bytes. */
#define ITEM_BYTES (JIM_STORAGE_ITEM_NAME + 4u)
#define ITEMS_FILE (4u + JIM_STORAGE_ITEMS_MAX * ITEM_BYTES)

/* At ready: from the index after a full mount (into the store's file if that differs: saved with the store); after a
 * fast one, from the file; with no file, none (and the next start reads everything, once: `want_full`). */
JIM_COLD static void items_ready(void)
{
    static uint8_t file[ITEMS_FILE] IN_SDRAM, old[ITEMS_FILE] IN_SDRAM;
    if (st.full) {
        items_from_index();
        if (!st.fs.te_max_sequence) {
            return; /* nothing of TE's on this NAND (tests, an emulator's): nothing to keep */
        }
        put32(file, (uint32_t)items.count);
        for (int k = 0; k < (int)JIM_STORAGE_ITEMS_MAX; k++) {
            uint8_t *e = file + 4u + (uint32_t)k * ITEM_BYTES;
            for (unsigned n = 0; n < JIM_STORAGE_ITEM_NAME; n++) {
                e[n] = k < items.count ? (uint8_t)items.name[k][n] : 0u;
            }
            put32(e + JIM_STORAGE_ITEM_NAME, k < items.count ? items.bytes[k] : 0u);
        }
        int same = jim_hal_store_read(JIM_OP1_STOCK_ITEMS_PATH, 0, old, ITEMS_FILE) == (int32_t)ITEMS_FILE;
        for (uint32_t i = 0; same && i < ITEMS_FILE; i++) {
            same = old[i] == file[i];
        }
        if (!same) {
            (void)jim_hal_store_write(JIM_OP1_STOCK_ITEMS_PATH, file, ITEMS_FILE, 0, 0);
        }
        return;
    }
    if (jim_hal_store_read(JIM_OP1_STOCK_ITEMS_PATH, 0, file, ITEMS_FILE) == (int32_t)ITEMS_FILE &&
        le32(file) <= JIM_STORAGE_ITEMS_MAX) {
        items.count = (int)le32(file);
        for (int k = 0; k < items.count; k++) {
            const uint8_t *e = file + 4u + (uint32_t)k * ITEM_BYTES;
            for (unsigned n = 0; n < JIM_STORAGE_ITEM_NAME; n++) {
                items.name[k][n] = (char)e[n];
            }
            items.name[k][JIM_STORAGE_ITEM_NAME - 1u] = 0;
            items.bytes[k] = le32(e + JIM_STORAGE_ITEM_NAME);
        }
    } else if (st.fs.te_max_sequence) {
        st.want_full = 1; /* the next save records a state that makes the next start read everything */
        st.saved_gen = st.seen_gen - 1u;
    }
}

JIM_COLD int jim_op1_yaffs_store_item(uint32_t index, char *name, uint32_t name_max, uint32_t *bytes)
{
    if (st.state != JIM_YAFFS_STORE_READY || items.count < 0 || index >= (uint32_t)items.count) {
        return -1;
    }
    unsigned n = 0;
    for (; items.name[index][n] && n + 1u < name_max; n++) {
        name[n] = items.name[index][n];
    }
    name[n] = 0;
    *bytes = items.bytes[index];
    return 0;
}

/* ---- M7 (ADR 0010): big files, written while they grow, read in pieces ---- */

#define FILES "/jimos/files"

/* "/jimos/files/a/b" for "a/b/name": the directory (made if `make`), its object id, and the name; 0 if none. */
JIM_COLD static uint32_t files_dir(const char *path, int make, const char **name)
{
    char dir[160] = FILES;
    if (!jim_yaffs_lookup(&st.fs, "/jimos") && (!make || !jim_yaffs_mkdir(&st.w, "/", "jimos"))) {
        return 0;
    }
    if (!jim_yaffs_lookup(&st.fs, dir) && (!make || !jim_yaffs_mkdir(&st.w, "/jimos", "files"))) {
        return 0;
    }
    const char *at = path;
    for (;;) {
        const char *slash = at;
        while (*slash && *slash != '/') {
            slash++;
        }
        if (!*slash) {
            *name = at;
            return jim_yaffs_lookup(&st.fs, dir);
        }
        char part[64];
        unsigned n = 0;
        for (const char *c = at; c < slash && n + 1u < sizeof part; c++) {
            part[n++] = *c;
        }
        part[n] = 0;
        char sub[160];
        unsigned k = 0;
        for (; dir[k] && k + 1u < sizeof sub; k++) {
            sub[k] = dir[k];
        }
        sub[k++] = '/';
        for (unsigned i = 0; i < n && k + 1u < sizeof sub; i++) {
            sub[k++] = part[i];
        }
        sub[k] = 0;
        if (!jim_yaffs_lookup(&st.fs, sub) && (!make || !jim_yaffs_mkdir(&st.w, dir, part))) {
            return 0;
        }
        for (k = 0; sub[k]; k++) {
            dir[k] = sub[k];
        }
        dir[k] = 0;
        at = slash + 1;
    }
}

/* The newest whole copy of `name` in directory `dir` (size above 0), not `except`; 0 if none. */
JIM_COLD static uint32_t newest_named(uint32_t dir, const char *name, uint32_t except)
{
    uint32_t best = 0;
    for (uint32_t i = 0;; i++) {
        const uint32_t e = jim_yaffs_entry(&st.fs, dir, i);
        if (!e) {
            return best;
        }
        const jim_yaffs_object *o = jim_yaffs_object_of(&st.fs, e);
        if (e != except && o->type == JIM_YAFFS_FILE && o->size && same(jim_yaffs_name(&st.fs, o), name) &&
            e > best) {
            best = e;
        }
    }
}

int jim_op1_yaffs_store_stream_begin(const char *path, uint32_t head_bytes)
{
    const char *name;
    if (st.state != JIM_YAFFS_STORE_READY || st.stream_open || head_bytes >= PAGE) {
        return -1;
    }
    const uint32_t dir = files_dir(path, 1, &name);
    unsigned n = 0;
    while (name && name[n] && n + 1u < sizeof st.stream_name) {
        st.stream_name[n] = name[n];
        n++;
    }
    st.stream_name[n] = 0;
    const jim_yaffs_object *d = dir ? jim_yaffs_object_of(&st.fs, dir) : 0;
    if (!d) {
        return -1;
    }
    /* open_new wants the directory by path: found by walking up (SDRAM: L1 data is full, the stack small) */
    static char full[200] IN_SDRAM;
    {
        static char parts[8][64] IN_SDRAM;
        unsigned depth = 0;
        for (uint32_t at = dir; at != JIM_YAFFS_ROOT && depth < 8u;) {
            const jim_yaffs_object *o = jim_yaffs_object_of(&st.fs, at);
            if (!o) {
                return -1;
            }
            const char *nm = jim_yaffs_name(&st.fs, o);
            unsigned k = 0;
            for (; nm[k] && k + 1u < 64u; k++) {
                parts[depth][k] = nm[k];
            }
            parts[depth][k] = 0;
            depth++;
            at = o->parent;
        }
        unsigned k = 0;
        while (depth--) {
            full[k++] = '/';
            for (const char *c = parts[depth]; *c && k + 1u < sizeof full; c++) {
                full[k++] = *c;
            }
        }
        full[k] = 0;
    }
    st.stream_id = jim_yaffs_open_new(&st.w, full, st.stream_name, 1);
    if (!st.stream_id) {
        return -1;
    }
    st.stream_dir = dir;
    st.stream_head = head_bytes;
    st.stream_chunks = 0;
    st.stream_phase = 0;
    st.stream_total = 0;
    for (uint32_t i = 0; i < head_bytes; i++) {
        stream_page[i] = 0; /* the header's room, filled at the end */
    }
    st.stream_fill = head_bytes;
    st.stream_open = 1;
    return 0;
}

JIM_COLD static void stream_abandon(void)
{
    (void)jim_yaffs_remove_id(&st.w, st.stream_id);
    st.stream_open = 0;
}

/* stream_page as chunk `k` (`n` bytes); the first kept, for its header at the end. */
JIM_COLD static int stream_put(uint32_t k, uint32_t n)
{
    if (k == 1u) {
        for (uint32_t i = 0; i < n; i++) {
            stream_first[i] = stream_page[i];
        }
    }
    return jim_yaffs_append(&st.w, st.stream_id, k, stream_page, n);
}

int32_t jim_op1_yaffs_store_stream(int handle, const void *data, uint32_t bytes)
{
    if (handle != 0 || !st.stream_open) {
        return -1;
    }
    const uint8_t *in = data;
    uint32_t taken = 0, written = 0;
    if (jim_yaffs_free_blocks(&st.fs) <= JIM_YAFFS_RESERVE + 2u) {
        return -1; /* full: two blocks above the reserve kept, so the end can still write its header and close */
    }
    const int ready = jim_yaffs_ready_step(&st.w); /* a block's summary or erase due: that is this pass's (E132) */
    if (ready) {
        return ready < 0 ? -1 : 0;
    }
    while (taken < bytes && written < 2u) { /* two chunks a call at most */
        const uint32_t room = PAGE - st.stream_fill, n = bytes - taken < room ? bytes - taken : room;
        for (uint32_t i = 0; i < n; i++) {
            stream_page[st.stream_fill + i] = in[taken + i];
        }
        st.stream_fill += n;
        taken += n;
        if (st.stream_fill == PAGE) {
            if (stream_put(st.stream_chunks + 1u, PAGE)) { /* no room (or a flash error): kept as far as written, */
                st.stream_fill -= n;                        /* this piece not taken; the end closes it there */
                st.stream_total += taken - n;
                return -1;
            }
            st.stream_chunks++;
            st.stream_fill = 0;
            written++;
        }
    }
    st.stream_total += taken;
    return (int32_t)taken;
}

int jim_op1_yaffs_store_stream_end(int handle, const void *head)
{
    if (handle != 0 || !st.stream_open) {
        return -1;
    }
    const uint32_t total = st.stream_head + st.stream_total;
    if (st.stream_phase == 0) { /* the last part */
        if (st.stream_fill && stream_put(st.stream_chunks + 1u, st.stream_fill)) {
            stream_abandon();
            return -1;
        }
        st.stream_chunks += st.stream_fill ? 1u : 0u;
        st.stream_phase = 1;
        return 1;
    }
    if (st.stream_phase == 1) { /* the first chunk again, with the header: the newer copy wins; then the size */
        const uint32_t first = total < PAGE ? total : PAGE;
        const uint8_t *h = head;
        for (uint32_t i = 0; i < st.stream_head && i < first; i++) {
            stream_first[i] = h[i];
        }
        for (uint32_t i = 0; i < first; i++) {
            stream_page[i] = stream_first[i];
        }
        if (!st.stream_chunks) { /* nothing written yet (an empty body): the header alone */
            st.stream_chunks = 1;
        }
        if (jim_yaffs_append(&st.w, st.stream_id, 1, stream_page, first) ||
            jim_yaffs_close_new(&st.w, st.stream_id, total)) {
            stream_abandon();
            return -1;
        }
        st.stream_phase = 2;
        return 1;
    }
    const uint32_t older = newest_named(st.stream_dir, st.stream_name, st.stream_id);
    if (older) { /* the older copies, one a pass */
        (void)jim_yaffs_remove_id(&st.w, older);
        return 1;
    }
    st.stream_open = 0;
    st.job = st.job == IDLE ? SWEEP : st.job; /* the old copies' blocks back */
    st.sweep_left = JIM_YAFFS_BLOCKS - JIM_YAFFS_FIRST_BLOCK;
    return 0;
}

int32_t jim_op1_yaffs_store_read(const char *path, uint32_t offset, void *buf, uint32_t max)
{
    const char *name;
    if (st.state == JIM_YAFFS_STORE_MOUNTING || st.state == JIM_YAFFS_STORE_LOADING) {
        return -2; /* not yet: ask again */
    }
    if (st.state != JIM_YAFFS_STORE_READY) {
        return -1;
    }
    const uint32_t dir = files_dir(path, 0, &name);
    const uint32_t id = dir ? newest_named(dir, name, st.stream_open ? st.stream_id : 0) : 0;
    if (!id) {
        return -1;
    }
    const uint32_t most = 4u * PAGE; /* a few pages a call: the caller loops (the audio is serviced between) */
    return jim_yaffs_read(&st.fs, id, offset, buf, max < most ? max : most);
}

int jim_op1_yaffs_store_remove(const char *path)
{
    const char *name;
    if (st.state != JIM_YAFFS_STORE_READY) {
        return -1;
    }
    const uint32_t dir = files_dir(path, 0, &name);
    int removed = -1;
    for (uint32_t id; dir && (id = newest_named(dir, name, st.stream_open ? st.stream_id : 0)) != 0;) {
        removed = jim_yaffs_remove_id(&st.w, id);
        if (removed) {
            break;
        }
    }
    return removed;
}
