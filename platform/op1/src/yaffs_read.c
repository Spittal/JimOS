/* The stock storage area's YAFFS2, read only (yaffs_read.h). Portable C: no hardware, pages through a callback. */
#include "yaffs_read.h"

#include "jim/module.h"

#define PAGE 2048u
#define SPARE 64u
#define PAGES 64u
#define SUMMARY_OBJECT 0x10u
#define SUMMARY_BYTES (63u * 12u)
#define CHECKPOINT_SEQUENCE 0x21u
#define HEADER_FLAG 0x80000000u
#define UNLINKED_DIR 3u
#define DELETED_DIR 4u
#define NO_OBJECT 0xFFFFFFFFu

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* ---- the NFC's Hamming code (HRM 20-10): bit n = byte * 8 + bit; Pk over the bits with n & k set, Pk' the rest ---- */

JIM_COLD static unsigned parity8(unsigned v)
{
    v ^= v >> 4;
    v ^= v >> 2;
    v ^= v >> 1;
    return v & 1u;
}

JIM_COLD void jim_yaffs_hamming(const uint8_t *data, uint16_t *ecc0, uint16_t *ecc1)
{
    unsigned columns = 0, p = 0, q = 0;
    for (unsigned i = 0; i < 256u; i++) {
        columns ^= data[i];
        if (parity8(data[i])) { /* the byte's bits all share its index's bits 3-10 */
            p ^= i << 3;
            q ^= ~i << 3;
        }
    }
    for (unsigned k = 0; k < 3u; k++) { /* P1, P2, P4: by the bit's place in its byte */
        unsigned set = 0, clear = 0;
        for (unsigned bit = 0; bit < 8u; bit++) {
            if (columns >> bit & 1u) {
                if (bit >> k & 1u) {
                    set ^= 1u;
                } else {
                    clear ^= 1u;
                }
            }
        }
        p |= set << k;
        q |= clear << k;
    }
    *ecc0 = (uint16_t)(p & 0x7FFu);
    *ecc1 = (uint16_t)(q & 0x7FFu);
}

JIM_COLD int jim_yaffs_correct(uint8_t *data, uint16_t ecc0, uint16_t ecc1)
{
    uint16_t c0, c1;
    jim_yaffs_hamming(data, &c0, &c1);
    const unsigned d0 = (c0 ^ ecc0) & 0x7FFu, d1 = (c1 ^ ecc1) & 0x7FFu;
    if (!d0 && !d1) {
        return 0;
    }
    if ((d0 ^ d1) == 0x7FFu) { /* one data bit: it flips Pk where its index has k, Pk' where not */
        data[d0 >> 3] ^= (uint8_t)(1u << (d0 & 7u));
        return 1;
    }
    unsigned bits = 0;
    for (unsigned v = d0 | d1 << 11; v; v &= v - 1u) {
        bits++;
    }
    return bits == 1u ? 1 : -1; /* one bit of the stored ECC itself: the data is right */
}

/* The first `parts` 256-byte parts of a page (8: all of it) and its spare into fs->page, the data corrected. 0, or -1
 * (a read failed or an uncorrectable error). */
JIM_COLD static int read_parts(jim_yaffs *fs, uint32_t block, uint32_t page, unsigned parts)
{
    if (fs->read(fs->ctx, block, page, 0, fs->page, 256u * parts) ||
        fs->read(fs->ctx, block, page, PAGE, fs->page + PAGE, SPARE)) {
        return -1;
    }
    const uint8_t *spare = fs->page + PAGE;
    for (unsigned k = 0; k < parts; k++) {
        const uint16_t e0 = (uint16_t)(spare[32u + 4u * k] | spare[33u + 4u * k] << 8);
        const uint16_t e1 = (uint16_t)(spare[34u + 4u * k] | spare[35u + 4u * k] << 8);
        if (e0 == 0xFFFFu && e1 == 0xFFFFu) {
            continue; /* no ECC stored (a real one is 11 bits): op1emu's provisioning writes none */
        }
        const int r = jim_yaffs_correct(fs->page + 256u * k, e0, e1);
        if (r < 0) {
            fs->ecc_failed++;
            return -1;
        }
        fs->ecc_fixed += (uint32_t)r;
    }
    return 0;
}

JIM_COLD static int read_page(jim_yaffs *fs, uint32_t block, uint32_t page)
{
    return read_parts(fs, block, page, 8u);
}

/* ---- the index ---- */

JIM_COLD static jim_yaffs_object *find(const jim_yaffs *fs, uint32_t id)
{
    for (uint32_t s = (id * 2654435761u) & fs->object_index_mask;; s = (s + 1u) & fs->object_index_mask) {
        const uint32_t i = fs->object_index[s];
        if (i == 0) {
            return 0;
        }
        if (fs->objects[i - 1u].id == id) {
            return &fs->objects[i - 1u];
        }
    }
}

/* A new object (no header seen yet), or null if the table is full. */
JIM_COLD static jim_yaffs_object *add_object(jim_yaffs *fs, uint32_t id)
{
    if (fs->object_count >= fs->object_max) {
        return 0;
    }
    jim_yaffs_object *o = &fs->objects[fs->object_count++];
    *o = (jim_yaffs_object){ 0 };
    o->id = id;
    uint32_t s = (id * 2654435761u) & fs->object_index_mask;
    while (fs->object_index[s]) {
        s = (s + 1u) & fs->object_index_mask;
    }
    fs->object_index[s] = (uint16_t)fs->object_count;
    return o;
}

JIM_COLD static uint32_t slot_of(const jim_yaffs *fs, uint32_t obj, uint32_t chunk)
{
    return (obj * 2654435761u ^ chunk * 40503u) & fs->slot_mask;
}

/* One page's tags, in the order written: a header remembered as the object's newest, a data chunk as the newest
 * copy of that chunk. 0, or -1 (out of memory). */
JIM_COLD static int take(jim_yaffs *fs, uint32_t block, uint32_t page, uint32_t obj, uint32_t chunk, uint32_t bytes)
{
    if (obj == NO_OBJECT || obj == 0 || obj == SUMMARY_OBJECT) {
        return 0;
    }
    const uint32_t where = block << 6 | page;
    if ((obj & 0x0FFFFFFFu) > fs->max_object) {
        fs->max_object = obj & 0x0FFFFFFFu;
    }
    if (chunk == 0 || (chunk & HEADER_FLAG)) {
        const uint32_t id = obj & 0x0FFFFFFFu; /* with extra information, the type is in the top bits */
        jim_yaffs_object *o = find(fs, id);
        if (!o && !(o = add_object(fs, id))) {
            return -1;
        }
        o->header = where;
        o->pages++;
        return 0;
    }
    if (bytes > PAGE) {
        return 0;
    }
    const uint32_t k = block - JIM_YAFFS_FIRST_BLOCK;
    if (fs->skip_te_data && !(fs->marked[k >> 3] >> (k & 7u) & 1u)) {
        return 0; /* TE's data: not the store's business (E129) */
    }
    jim_yaffs_object *owner = find(fs, obj);
    if (!owner && !(owner = add_object(fs, obj))) {
        return -1;
    }
    owner->pages++;
    uint32_t s = slot_of(fs, obj, chunk);
    for (uint32_t tries = 0; tries <= fs->slot_mask; tries++, s = (s + 1u) & fs->slot_mask) {
        jim_yaffs_slot *slot = &fs->slots[s];
        if (slot->key_obj == 0) {
            if (fs->chunks * 8u >= (fs->slot_mask + 1u) * 7u) {
                return -1; /* keep the table below 7/8 full */
            }
            slot->key_obj = obj;
            slot->key_chunk = chunk;
            fs->chunks++;
        }
        if (slot->key_obj == obj && slot->key_chunk == chunk) {
            slot->where = where | bytes << 18;
            return 0;
        }
    }
    return -1;
}

JIM_COLD static const jim_yaffs_slot *chunk_at(const jim_yaffs *fs, uint32_t obj, uint32_t chunk)
{
    uint32_t s = slot_of(fs, obj, chunk);
    for (uint32_t tries = 0; tries <= fs->slot_mask; tries++, s = (s + 1u) & fs->slot_mask) {
        const jim_yaffs_slot *slot = &fs->slots[s];
        if (slot->key_obj == 0) {
            return 0;
        }
        if (slot->key_obj == obj && slot->key_chunk == chunk) {
            return slot;
        }
    }
    return 0;
}

/* A block's pages, in order: from its summary if it has a good one, else page by page until an erased one. */
JIM_COLD static int scan_block(jim_yaffs *fs, uint32_t block, uint32_t sequence)
{
    uint8_t spare[SPARE];
    if (fs->read(fs->ctx, block, PAGES - 1u, PAGE, spare, SPARE)) {
        return -1;
    }
    if (le32(spare + 4) == sequence && le32(spare + 8) == SUMMARY_OBJECT && le32(spare + 16) == SUMMARY_BYTES &&
        read_parts(fs, block, PAGES - 1u, 3u) == 0) { /* 756 bytes: the first three parts */
        fs->summaries++;
        uint8_t entries[SUMMARY_BYTES];
        for (uint32_t i = 0; i < SUMMARY_BYTES; i++) {
            entries[i] = fs->page[i];
        }
        for (uint32_t p = 0; p < PAGES - 1u; p++) {
            const uint8_t *e = entries + 12u * p;
            uint32_t obj = le32(e), chunk = le32(e + 4), bytes = le32(e + 8);
            if (obj == 0) { /* unknown to the summary (E120: pages written before a remount are zeros): the tags */
                if (fs->read(fs->ctx, block, p, PAGE, spare, SPARE)) {
                    return -1;
                }
                fs->summary_gaps++;
                if (le32(spare + 4) != sequence) {
                    continue;
                }
                obj = le32(spare + 8);
                chunk = le32(spare + 12);
                bytes = le32(spare + 16);
            }
            if (take(fs, block, p, obj, chunk, bytes)) {
                return -1;
            }
        }
        return 0;
    }
    for (uint32_t p = 0; p < PAGES; p++) {
        if (fs->read(fs->ctx, block, p, PAGE, spare, SPARE)) {
            return -1;
        }
        if (le32(spare + 4) != sequence) {
            break; /* erased (all 0xFF), or not this block's writing */
        }
        if (take(fs, block, p, le32(spare + 8), le32(spare + 12), le32(spare + 16))) {
            return -1;
        }
    }
    return 0;
}

/* Carves `bytes` (aligned to 4) off the memory, or null. */
JIM_COLD static void *carve(uint8_t **at, uint32_t *left, uint32_t bytes)
{
    bytes = (bytes + 3u) & ~3u;
    if (bytes > *left) {
        return 0;
    }
    void *p = *at;
    *at += bytes;
    *left -= bytes;
    return p;
}

JIM_COLD int jim_yaffs_begin(jim_yaffs *fs, jim_yaffs_page_fn read, void *ctx, void *memory, uint32_t bytes)
{
    uint8_t *at = (uint8_t *)(((uintptr_t)memory + 3u) & ~(uintptr_t)3u);
    uint32_t left = bytes - (uint32_t)(at - (uint8_t *)memory);
    *fs = (jim_yaffs){ 0 };
    fs->read = read;
    fs->ctx = ctx;
    fs->page = carve(&at, &left, PAGE + SPARE);
    fs->order = carve(&at, &left, (JIM_YAFFS_BLOCKS - JIM_YAFFS_FIRST_BLOCK) * 8u); /* (sequence, block) pairs */
    fs->object_max = left / 16u / sizeof(jim_yaffs_object);
    fs->object_max = fs->object_max > 8192u ? 8192u : fs->object_max;
    fs->objects = carve(&at, &left, fs->object_max * (uint32_t)sizeof(jim_yaffs_object));
    fs->object_index_mask = 1u;
    while (fs->object_index_mask + 1u < 2u * fs->object_max) {
        fs->object_index_mask = fs->object_index_mask * 2u + 1u;
    }
    fs->object_index = carve(&at, &left, (fs->object_index_mask + 1u) * 2u);
    fs->names_max = left / 8u > 262144u ? 262144u : left / 8u;
    fs->names = carve(&at, &left, fs->names_max);
    uint32_t slots = 1;
    while ((slots * 2u) * (uint32_t)sizeof(jim_yaffs_slot) <= left) {
        slots *= 2u;
    }
    fs->slots = carve(&at, &left, slots * (uint32_t)sizeof(jim_yaffs_slot));
    if (!fs->page || !fs->order || !fs->objects || !fs->object_index || !fs->names || !fs->slots || slots < 64u) {
        fs->phase = -1;
        return -1;
    }
    fs->slot_mask = slots - 1u;
    for (uint32_t i = 0; i <= fs->object_index_mask; i++) {
        fs->object_index[i] = 0;
    }
    fs->phase = 1;
    fs->next = JIM_YAFFS_FIRST_BLOCK;
    return 0;
}

/* Shell sort of the used blocks by sequence number, oldest first: a later copy replaces an earlier one. */
JIM_COLD static void sort_blocks(jim_yaffs *fs)
{
    uint32_t *order = fs->order;
    const uint32_t used = fs->order_count;
    for (uint32_t gap = used / 2u; gap; gap /= 2u) {
        for (uint32_t i = gap; i < used; i++) {
            const uint32_t s = order[2u * i], b = order[2u * i + 1u];
            uint32_t j = i;
            for (; j >= gap && order[2u * (j - gap)] > s; j -= gap) {
                order[2u * j] = order[2u * (j - gap)];
                order[2u * j + 1u] = order[2u * (j - gap) + 1u];
            }
            order[2u * j] = s;
            order[2u * j + 1u] = b;
        }
    }
}

/* An object's newest header: its type, parent, size and name. */
JIM_COLD static int load_header(jim_yaffs *fs, jim_yaffs_object *o)
{
    o->live = 0;
    if (o->header == 0) {
        return 0; /* data seen, no header: not an object anyone can open */
    }
    if (read_parts(fs, o->header >> 6, o->header & 63u, 2u)) { /* type, parent, name, size: the first 296 bytes */
        return 0; /* unreadable: left out */
    }
    const uint8_t *h = fs->page;
    o->type = (uint8_t)le32(h);
    o->parent = le32(h + 4);
    o->size = o->type == JIM_YAFFS_FILE ? le32(h + 292) : 0;
    unsigned n = 0;
    while (n < JIM_YAFFS_NAME_MAX && h[10u + n]) {
        n++;
    }
    if (fs->names_used + n + 1u > fs->names_max) {
        return -1;
    }
    o->name = fs->names_used;
    for (unsigned k = 0; k < n; k++) {
        fs->names[fs->names_used++] = (char)h[10u + k];
    }
    fs->names[fs->names_used++] = 0;
    o->live = o->type >= JIM_YAFFS_FILE && o->type <= JIM_YAFFS_SPECIAL && o->parent != UNLINKED_DIR &&
              o->parent != DELETED_DIR;
    return 0;
}

JIM_COLD int jim_yaffs_step(jim_yaffs *fs)
{
    if (fs->phase == 1) { /* a slice of the table, then 16 blocks' first page */
        if (fs->next == JIM_YAFFS_FIRST_BLOCK && fs->cleared <= fs->slot_mask) {
            for (uint32_t n = 0; n < 4096u && fs->cleared <= fs->slot_mask; n++) {
                fs->slots[fs->cleared++].key_obj = 0;
            }
            return 1;
        }
        for (uint32_t n = 0; n < 16u && fs->next < JIM_YAFFS_BLOCKS; n++, fs->next++) {
            uint8_t spare[8]; /* the mark bytes and the sequence: all this phase needs, and an eighth of a spare */
            if (fs->read(fs->ctx, fs->next, 0, PAGE, spare, sizeof spare)) {
                return fs->phase = -1;
            }
            const uint32_t sequence = le32(spare + 4);
            const uint32_t i = fs->next - JIM_YAFFS_FIRST_BLOCK;
            if (spare[0] != 0xFFu) {
                fs->blocks_retired++;
            } else if (sequence == 0xFFFFFFFFu) {
                fs->blocks_free++;
                fs->free_map[i >> 3] |= (uint8_t)(1u << (i & 7u));
            } else if (sequence == CHECKPOINT_SEQUENCE) {
                if (fs->blocks_checkpoint < sizeof fs->checkpoint / sizeof fs->checkpoint[0]) {
                    fs->checkpoint[fs->blocks_checkpoint] = (uint16_t)fs->next;
                }
                fs->blocks_checkpoint++;
            } else {
                const int jimos = spare[1] == 'J' && spare[2] == 'I' && spare[3] == 'M';
                if (jimos) {
                    fs->marked[i >> 3] |= (uint8_t)(1u << (i & 7u));
                }
                fs->max_sequence = sequence > fs->max_sequence ? sequence : fs->max_sequence;
                if (!jimos && sequence > fs->te_max_sequence) {
                    fs->te_max_sequence = sequence;
                }
                if (jimos || !fs->jimos_only) {
                    fs->order[2u * fs->order_count] = sequence;
                    fs->order[2u * fs->order_count + 1u] = fs->next;
                    fs->order_count++;
                }
                fs->blocks_used++;
            }
        }
        if (fs->next == JIM_YAFFS_BLOCKS) {
            sort_blocks(fs);
            fs->phase = 2;
            fs->next = 0;
        }
        return 1;
    }
    if (fs->phase == 2) { /* a block a step */
        if (fs->next < fs->order_count) {
            if (scan_block(fs, fs->order[2u * fs->next + 1u], fs->order[2u * fs->next])) {
                return fs->phase = -1;
            }
            fs->next++;
            return 1;
        }
        fs->phase = 3;
        fs->next = 0;
        return 1;
    }
    if (fs->phase == 3) { /* a header a step */
        if (fs->next < fs->object_count) {
            if (load_header(fs, &fs->objects[fs->next])) {
                return fs->phase = -1;
            }
            fs->next++;
            return 1;
        }
        fs->phase = 0;
    }
    return fs->phase;
}

JIM_COLD int jim_yaffs_mount(jim_yaffs *fs, jim_yaffs_page_fn read, void *ctx, void *memory, uint32_t bytes)
{
    if (jim_yaffs_begin(fs, read, ctx, memory, bytes)) {
        return -1;
    }
    int r;
    while ((r = jim_yaffs_step(fs)) > 0) {
    }
    return r;
}

/* ---- for the writer ---- */

JIM_COLD int jim_yaffs_note_chunk(jim_yaffs *fs, uint32_t block, uint32_t page, uint32_t obj, uint32_t chunk,
                                  uint32_t bytes)
{
    return take(fs, block, page, obj, chunk, bytes);
}

JIM_COLD int jim_yaffs_note_header(jim_yaffs *fs, uint32_t id, uint32_t type, uint32_t parent, const char *name,
                                   uint32_t size)
{
    jim_yaffs_object *o = find(fs, id);
    unsigned n = 0;
    while (name[n]) {
        n++;
    }
    if (!o || fs->names_used + n + 1u > fs->names_max) {
        return -1;
    }
    o->type = (uint8_t)type;
    o->parent = parent;
    o->size = type == JIM_YAFFS_FILE ? size : 0;
    o->name = fs->names_used;
    for (unsigned k = 0; k <= n; k++) {
        fs->names[fs->names_used++] = name[k];
    }
    o->live = parent != UNLINKED_DIR && parent != DELETED_DIR;
    return 0;
}

JIM_COLD int jim_yaffs_block_dead(const jim_yaffs *fs, uint32_t block, const uint8_t spares[64][64])
{
    for (uint32_t p = 0; p < PAGES; p++) {
        const uint8_t *t = spares[p];
        const uint32_t obj = le32(t + 8), chunk = le32(t + 12), where = block << 6 | p;
        if (obj == NO_OBJECT || obj == SUMMARY_OBJECT) {
            continue; /* erased, or the block's summary */
        }
        if (chunk == 0 || (chunk & HEADER_FLAG)) {
            const uint32_t id = obj & 0x0FFFFFFFu;
            const jim_yaffs_object *o = find(fs, id);
            if (!o || o->header != where) {
                continue; /* superseded */
            }
            if (o->live) {
                return 0;
            }
            uint32_t here = 0; /* a deleted object's newest header: needed while pages of it remain elsewhere */
            for (uint32_t q = 0; q < PAGES; q++) {
                here += (le32(spares[q] + 8) & 0x0FFFFFFFu) == id && le32(spares[q] + 8) != NO_OBJECT;
            }
            if (o->pages > here) {
                return 0;
            }
            continue;
        }
        const jim_yaffs_object *o = find(fs, obj);
        const jim_yaffs_slot *slot = chunk_at(fs, obj, chunk);
        if (o && o->live && o->type == JIM_YAFFS_FILE && slot && (slot->where & 0x3FFFFu) == where &&
            (chunk - 1u) * PAGE < o->size) {
            return 0; /* a live file's newest copy of this chunk */
        }
    }
    return 1;
}

JIM_COLD void jim_yaffs_forget_block(jim_yaffs *fs, uint32_t block, const uint8_t spares[64][64])
{
    (void)block;
    for (uint32_t p = 0; p < PAGES; p++) {
        const uint32_t obj = le32(spares[p] + 8);
        if (obj == NO_OBJECT || obj == SUMMARY_OBJECT) {
            continue;
        }
        jim_yaffs_object *o = find(fs, obj & 0x0FFFFFFFu);
        if (o && o->pages) {
            o->pages--;
        }
    }
}

/* ---- lookups and reads ---- */

static const jim_yaffs_object root = { .id = JIM_YAFFS_ROOT, .parent = JIM_YAFFS_ROOT, .type = JIM_YAFFS_DIR, .live = 1 };

JIM_COLD const jim_yaffs_object *jim_yaffs_object_of(const jim_yaffs *fs, uint32_t id)
{
    const jim_yaffs_object *o = find(fs, id);
    return o && o->live ? o : id == JIM_YAFFS_ROOT ? &root : 0; /* the root has no header on a fresh filesystem */
}

JIM_COLD const char *jim_yaffs_name(const jim_yaffs *fs, const jim_yaffs_object *o)
{
    return o == &root ? "" : fs->names + o->name;
}

JIM_COLD uint32_t jim_yaffs_entry(const jim_yaffs *fs, uint32_t dir, uint32_t index)
{
    for (uint32_t i = 0; i < fs->object_count; i++) {
        const jim_yaffs_object *o = &fs->objects[i];
        if (o->live && o->parent == dir && o->id != dir && index-- == 0) {
            return o->id;
        }
    }
    return 0;
}

JIM_COLD uint32_t jim_yaffs_lookup(const jim_yaffs *fs, const char *path)
{
    uint32_t at = JIM_YAFFS_ROOT;
    while (*path == '/') {
        path++;
    }
    while (*path) {
        unsigned n = 0;
        while (path[n] && path[n] != '/') {
            n++;
        }
        uint32_t next = 0;
        for (uint32_t i = 0; i < fs->object_count && !next; i++) {
            const jim_yaffs_object *o = &fs->objects[i];
            if (!o->live || o->parent != at || o->id == at) {
                continue;
            }
            const char *name = fs->names + o->name;
            unsigned k = 0;
            while (k < n && name[k] == path[k]) {
                k++;
            }
            next = k == n && name[n] == 0 ? o->id : 0;
        }
        if (!next) {
            return 0;
        }
        at = next;
        path += n;
        while (*path == '/') {
            path++;
        }
    }
    return at;
}

JIM_COLD int32_t jim_yaffs_read(jim_yaffs *fs, uint32_t id, uint32_t offset, void *buf, uint32_t n)
{
    const jim_yaffs_object *o = jim_yaffs_object_of(fs, id);
    if (!o || o->type != JIM_YAFFS_FILE) {
        return -1;
    }
    uint8_t *out = buf;
    uint32_t done = 0;
    while (done < n && offset + done < o->size) {
        const uint32_t at = offset + done, chunk = at / PAGE + 1u, within = at % PAGE;
        uint32_t take_n = PAGE - within;
        take_n = take_n > n - done ? n - done : take_n;
        take_n = take_n > o->size - at ? o->size - at : take_n;
        const jim_yaffs_slot *s = chunk_at(fs, id, chunk);
        if (!s) {
            for (uint32_t k = 0; k < take_n; k++) {
                out[done + k] = 0; /* a hole */
            }
        } else {
            const uint32_t where = s->where & 0x3FFFFu, bytes = s->where >> 18;
            if (read_page(fs, where >> 6, where & 63u) || le32(fs->page + PAGE + 8) != id ||
                le32(fs->page + PAGE + 12) != chunk) {
                return -1; /* unreadable, or not the chunk the index says: never return the wrong data */
            }
            for (uint32_t k = 0; k < take_n; k++) {
                out[done + k] = within + k < bytes ? fs->page[within + k] : 0;
            }
        }
        done += take_n;
    }
    return (int32_t)done;
}
