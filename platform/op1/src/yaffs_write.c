/* The stock storage area's YAFFS2, written (yaffs_write.h). Portable C: no hardware, flash through callbacks. */
#include "yaffs_write.h"

#include "jim/module.h"

#define PAGE 2048u
#define SPARE 64u
#define PAGES 64u
#define SUMMARY_OBJECT 0x10u
#define HEADER_FLAG 0x80000000u
#define SHRINK_FLAG 0x40000000u
#define DELETED_DIR 4u
#define FIRST_ID 0x101u

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

JIM_COLD static unsigned parity(unsigned v)
{
    v ^= v >> 4;
    v ^= v >> 2;
    v ^= v >> 1;
    return v & 1u;
}

JIM_COLD void jim_yaffs_tags_ecc(const uint8_t tags[16], uint8_t out[12])
{
    unsigned columns = 0;
    uint32_t line = 0, line_prime = 0;
    for (uint32_t i = 0; i < 16u; i++) {
        columns ^= tags[i];
        if (parity(tags[i])) {
            line ^= i;
            line_prime ^= ~i;
        }
    }
    static const uint8_t masks[6] = { 0x55, 0xAA, 0x33, 0xCC, 0x0F, 0xF0 };
    unsigned col = 0;
    for (unsigned b = 0; b < 6u; b++) {
        col |= parity(columns & masks[b]) << b;
    }
    out[0] = (uint8_t)col;
    out[1] = out[2] = out[3] = 0xFF;
    put32(out + 4, line);
    put32(out + 8, line_prime);
}

void jim_yaffs_writer_init(jim_yaffs_writer *w, jim_yaffs *fs, jim_yaffs_flash flash)
{
    w->fs = fs;
    w->flash = flash;
    w->block = 0;
    w->page = 0;
    w->sequence = 0;
    w->checkpoint_gone = 0;
    w->collect_next = JIM_YAFFS_FIRST_BLOCK;
}

JIM_COLD uint32_t jim_yaffs_free_blocks(const jim_yaffs *fs)
{
    uint32_t n = 0;
    for (uint32_t i = 0; i < sizeof fs->free_map; i++) {
        for (unsigned v = fs->free_map[i]; v; v &= v - 1u) {
            n++;
        }
    }
    return n;
}

/* TE's checkpoint erased, once, before anything else is written. */
JIM_COLD static int drop_checkpoint(jim_yaffs_writer *w)
{
    jim_yaffs *fs = w->fs;
    if (w->checkpoint_gone) {
        return 0;
    }
    if (fs->blocks_checkpoint > sizeof fs->checkpoint / sizeof fs->checkpoint[0]) {
        return -1; /* more than we kept the places of: leave the filesystem alone */
    }
    if (fs->blocks_checkpoint) { /* a block a call (ready_step: an erase a pass); no write until all are gone */
        const uint32_t b = fs->checkpoint[fs->blocks_checkpoint - 1u];
        if (b < JIM_YAFFS_FIRST_BLOCK || w->flash.erase(w->flash.ctx, b)) {
            return -1;
        }
        const uint32_t k = b - JIM_YAFFS_FIRST_BLOCK;
        fs->free_map[k >> 3] |= (uint8_t)(1u << (k & 7u));
        fs->blocks_free++;
        fs->blocks_checkpoint--;
        return 0;
    }
    w->checkpoint_gone = 1;
    return 0;
}

/* A page's spare: the tags, their ECC, the data's Hamming ECC. */
JIM_COLD static void make_spare(jim_yaffs_writer *w, uint32_t obj, uint32_t chunk, uint32_t bytes)
{
    uint8_t *s = w->spare;
    for (uint32_t i = 0; i < SPARE; i++) {
        s[i] = 0xFFu;
    }
    s[1] = JIM_YAFFS_MARK_1; /* JimOS's mark (E124): byte 0, the bad-block mark, stays 0xFF */
    s[2] = JIM_YAFFS_MARK_2;
    s[3] = JIM_YAFFS_MARK_3;
    put32(s + 4, w->sequence);
    put32(s + 8, obj);
    put32(s + 12, chunk);
    put32(s + 16, bytes);
    jim_yaffs_tags_ecc(s + 4, s + 20);
    for (uint32_t k = 0; k < 8u; k++) {
        uint16_t e0, e1;
        jim_yaffs_hamming(w->data + 256u * k, &e0, &e1);
        s[32u + 4u * k] = (uint8_t)e0;
        s[33u + 4u * k] = (uint8_t)(e0 >> 8);
        s[34u + 4u * k] = (uint8_t)e1;
        s[35u + 4u * k] = (uint8_t)(e1 >> 8);
    }
}

/* w->data as the next page, with these tags: a new block when needed (the full one closed with its summary). */
/* One of the steps before a page can be written, if one is due: TE's checkpoint dropped, the full block's summary
 * written, or a new block erased. 1 if it did one (a NAND operation: a main-loop pass's worth), 0 if none was due, -1
 * on a failure. jim_yaffs_ready_step lets a caller take them a pass each (E132: all at once, 14 ms). */
JIM_COLD static int ready_step(jim_yaffs_writer *w)
{
    jim_yaffs *fs = w->fs;
    if (!w->checkpoint_gone) {
        if (drop_checkpoint(w)) {
            return -1;
        }
        if (!w->checkpoint_gone) {
            return 1; /* a block erased */
        }
    }
    if (w->block && w->page == PAGES - 1u) { /* the block's last page: its summary */
        uint8_t *keep = w->keep;
        for (uint32_t i = 0; i < PAGE; i++) {
            keep[i] = w->data[i];
            w->data[i] = i < sizeof w->summary ? w->summary[i] : 0xFFu;
        }
        make_spare(w, SUMMARY_OBJECT, 1, sizeof w->summary);
        const int failed = w->flash.program(w->flash.ctx, w->block, w->page, w->data, w->spare);
        for (uint32_t i = 0; i < PAGE; i++) {
            w->data[i] = keep[i];
        }
        if (failed) {
            return -1;
        }
        w->block = 0;
        return 1;
    }
    if (!w->block) {
        if (jim_yaffs_free_blocks(fs) <= JIM_YAFFS_RESERVE) {
            return -1; /* the rest is TE's, for its garbage collection */
        }
        uint32_t k = 0;
        while (!(fs->free_map[k >> 3] >> (k & 7u) & 1u)) {
            k++;
        }
        const uint32_t b = JIM_YAFFS_FIRST_BLOCK + k;
        fs->free_map[k >> 3] &= (uint8_t)~(1u << (k & 7u));
        fs->blocks_free--;
        if (w->flash.erase(w->flash.ctx, b)) {
            return -1;
        }
        w->block = b;
        w->page = 0;
        w->sequence = ++fs->max_sequence;
        fs->marked[k >> 3] |= (uint8_t)(1u << (k & 7u)); /* JimOS's: its pages carry the mark (E129's index) */
        fs->blocks_used++;
        for (uint32_t i = 0; i < sizeof w->summary; i++) {
            w->summary[i] = 0;
        }
        return 1;
    }
    return 0;
}

JIM_COLD int jim_yaffs_ready_step(jim_yaffs_writer *w)
{
    return ready_step(w);
}

JIM_COLD static int put_page(jim_yaffs_writer *w, uint32_t obj, uint32_t chunk, uint32_t bytes)
{
    jim_yaffs *fs = w->fs;
    for (int r; (r = ready_step(w)) != 0;) { /* whatever is still due, at once */
        if (r < 0) {
            return -1;
        }
    }
    make_spare(w, obj, chunk, bytes);
    if (w->flash.program(w->flash.ctx, w->block, w->page, w->data, w->spare)) {
        return -1;
    }
    put32(w->summary + 12u * w->page, obj);
    put32(w->summary + 12u * w->page + 4u, chunk);
    put32(w->summary + 12u * w->page + 8u, bytes);
    if (jim_yaffs_note_chunk(fs, w->block, w->page, obj, chunk, bytes)) {
        return -1;
    }
    w->page++;
    return 0;
}

/* A header in TE's layout (E121): type, parent, name, mode, size; the fields TE leaves unset as it does. */
JIM_COLD static int put_header(jim_yaffs_writer *w, uint32_t id, uint32_t type, uint32_t parent, const char *name,
                               uint32_t size, int shrink)
{
    uint8_t *h = w->data;
    for (uint32_t i = 0; i < PAGE; i++) {
        h[i] = 0xFFu;
    }
    put32(h, type);
    put32(h + 4, parent);
    uint32_t n = 0;
    for (; name[n] && n < JIM_YAFFS_NAME_MAX; n++) {
        h[10u + n] = (uint8_t)name[n];
    }
    for (; n < 256u; n++) {
        h[10u + n] = 0;
    }
    put32(h + 268, type == JIM_YAFFS_DIR ? 0x4180u : 0x180u); /* mode */
    for (uint32_t i = 272; i < 292u; i++) {
        h[i] = 0; /* uid, gid, the times */
    }
    put32(h + 292, type == JIM_YAFFS_FILE ? size : 0xFFFFFFFFu);
    put32(h + 460, 0);  /* rdev */
    put32(h + 488, 0);  /* the shadowed object (inband) */
    put32(h + 504, 0);  /* shadows */
    put32(h + 508, (uint32_t)shrink);
    const uint32_t chunk = HEADER_FLAG | (shrink ? SHRINK_FLAG : 0u) | parent;
    if (put_page(w, type << 28 | id, chunk, type == JIM_YAFFS_FILE ? size : 0)) {
        return -1;
    }
    return jim_yaffs_note_header(w->fs, id, type, parent, name, size);
}

JIM_COLD static int name_ok(const char *name)
{
    unsigned n = 0;
    for (; name[n]; n++) {
        if (name[n] == '/' || n >= JIM_YAFFS_NAME_MAX) {
            return 0;
        }
    }
    return n > 0 && !(n == 1 && name[0] == '.') && !(n == 2 && name[0] == '.' && name[1] == '.');
}

/* The parent for a new entry, or 0 (no such directory, the name invalid, or taken unless `duplicate_ok`). */
JIM_COLD static uint32_t parent_for(const jim_yaffs *fs, const char *dir, const char *name, int duplicate_ok)
{
    const uint32_t parent = jim_yaffs_lookup(fs, dir);
    const jim_yaffs_object *p = jim_yaffs_object_of(fs, parent);
    if (!p || p->type != JIM_YAFFS_DIR || !name_ok(name)) {
        return 0;
    }
    for (uint32_t i = 0; !duplicate_ok; i++) {
        const uint32_t e = jim_yaffs_entry(fs, parent, i);
        if (!e) {
            break;
        }
        const char *other = jim_yaffs_name(fs, jim_yaffs_object_of(fs, e));
        unsigned k = 0;
        while (other[k] && other[k] == name[k]) {
            k++;
        }
        if (other[k] == name[k]) {
            return 0;
        }
    }
    return parent;
}

JIM_COLD static uint32_t new_id(jim_yaffs *fs)
{
    fs->max_object = fs->max_object < FIRST_ID ? FIRST_ID : fs->max_object + 1u;
    return fs->max_object <= 0x3FFFFu ? fs->max_object : 0; /* the tags hold 18 bits of parent */
}

JIM_COLD uint32_t jim_yaffs_open_new(jim_yaffs_writer *w, const char *dir, const char *name, int duplicate_ok)
{
    const uint32_t parent = parent_for(w->fs, dir, name, duplicate_ok);
    const uint32_t id = parent ? new_id(w->fs) : 0;
    return id && !put_header(w, id, JIM_YAFFS_FILE, parent, name, 0, 0) ? id : 0;
}

JIM_COLD int jim_yaffs_append(jim_yaffs_writer *w, uint32_t id, uint32_t chunk, const void *data, uint32_t bytes)
{
    if (!id || chunk == 0 || bytes == 0 || bytes > PAGE) {
        return -1;
    }
    const uint8_t *in = data;
    for (uint32_t i = 0; i < PAGE; i++) {
        w->data[i] = i < bytes ? in[i] : 0xFFu;
    }
    return put_page(w, id, chunk, bytes);
}

JIM_COLD int jim_yaffs_close_new(jim_yaffs_writer *w, uint32_t id, uint32_t bytes)
{
    const jim_yaffs_object *o = jim_yaffs_object_of(w->fs, id);
    if (!o || o->type != JIM_YAFFS_FILE) {
        return -1;
    }
    char *name = w->name;
    const char *from = jim_yaffs_name(w->fs, o);
    unsigned n = 0;
    for (; from[n] && n < JIM_YAFFS_NAME_MAX; n++) {
        name[n] = from[n];
    }
    name[n] = 0;
    return put_header(w, id, JIM_YAFFS_FILE, o->parent, name, bytes, 0);
}

JIM_COLD uint32_t jim_yaffs_create(jim_yaffs_writer *w, const char *dir, const char *name, const void *data,
                                   uint32_t bytes)
{
    const uint32_t id = jim_yaffs_open_new(w, dir, name, 0);
    const uint8_t *in = data;
    if (!id) {
        return 0;
    }
    for (uint32_t at = 0, chunk = 1; at < bytes; at += PAGE, chunk++) {
        if (jim_yaffs_append(w, id, chunk, in + at, bytes - at < PAGE ? bytes - at : PAGE)) {
            return 0;
        }
    }
    return jim_yaffs_close_new(w, id, bytes) ? 0 : id;
}

JIM_COLD uint32_t jim_yaffs_mkdir(jim_yaffs_writer *w, const char *dir, const char *name)
{
    const uint32_t parent = parent_for(w->fs, dir, name, 0);
    const uint32_t id = parent ? new_id(w->fs) : 0;
    return id && !put_header(w, id, JIM_YAFFS_DIR, parent, name, 0, 0) ? id : 0;
}

JIM_COLD int jim_yaffs_remove(jim_yaffs_writer *w, const char *path)
{
    return jim_yaffs_remove_id(w, jim_yaffs_lookup(w->fs, path));
}

JIM_COLD int jim_yaffs_remove_id(jim_yaffs_writer *w, uint32_t id)
{
    const jim_yaffs_object *o = jim_yaffs_object_of(w->fs, id);
    if (!o || id == JIM_YAFFS_ROOT || o->id <= SUMMARY_OBJECT ||
        (o->type == JIM_YAFFS_DIR && jim_yaffs_entry(w->fs, id, 0))) {
        return -1;
    }
    return put_header(w, id, o->type, DELETED_DIR, "deleted", 0, 1);
}

JIM_COLD int jim_yaffs_collect(jim_yaffs_writer *w)
{
    jim_yaffs *fs = w->fs;
    uint32_t b = 0;
    for (uint32_t tries = 0; tries < JIM_YAFFS_BLOCKS - JIM_YAFFS_FIRST_BLOCK && !b; tries++) {
        const uint32_t c = w->collect_next, k = c - JIM_YAFFS_FIRST_BLOCK;
        w->collect_next = c + 1u < JIM_YAFFS_BLOCKS ? c + 1u : JIM_YAFFS_FIRST_BLOCK;
        if (!(fs->free_map[k >> 3] >> (k & 7u) & 1u) && c != w->block) {
            b = c; /* used (or retired, or a checkpoint's: the reading below says) */
        }
    }
    if (!b) {
        return 0;
    }
    for (uint32_t p = 0; p < PAGES; p++) {
        uint8_t *s = w->spares[p];
        if (fs->read(fs->ctx, b, p, PAGE, s, SPARE)) {
            return -1;
        }
        const int erased = s[4] == 0xFFu && s[5] == 0xFFu && s[6] == 0xFFu && s[7] == 0xFFu && s[8] == 0xFFu;
        if (s[0] != 0xFFu || (!erased && !(s[1] == JIM_YAFFS_MARK_1 && s[2] == JIM_YAFFS_MARK_2 &&
                                            s[3] == JIM_YAFFS_MARK_3))) {
            return 0; /* retired, or a page not JimOS's: TE's block */
        }
        if (p == 0 && erased) {
            return 0;
        }
    }
    if (!jim_yaffs_block_dead(fs, b, (const uint8_t(*)[64])w->spares)) {
        return 0;
    }
    if (w->flash.erase(w->flash.ctx, b)) {
        return -1;
    }
    jim_yaffs_forget_block(fs, b, (const uint8_t(*)[64])w->spares);
    const uint32_t k = b - JIM_YAFFS_FIRST_BLOCK;
    fs->free_map[k >> 3] |= (uint8_t)(1u << (k & 7u));
    fs->blocks_free++;
    fs->blocks_used--;
    return 1;
}

JIM_COLD int jim_yaffs_touch(jim_yaffs_writer *w, uint32_t id)
{
    const jim_yaffs_object *o = jim_yaffs_object_of(w->fs, id);
    if (!o || id == JIM_YAFFS_ROOT) {
        return -1;
    }
    const char *from = jim_yaffs_name(w->fs, o);
    unsigned n = 0;
    for (; from[n] && n < JIM_YAFFS_NAME_MAX; n++) {
        w->name[n] = from[n];
    }
    w->name[n] = 0;
    return put_header(w, id, o->type, o->parent, w->name, o->size, 0);
}
