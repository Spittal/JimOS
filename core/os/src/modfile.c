/* Module files: checked and linked (jim/modfile.h, ADR 0018). Main loop only. */
#include "jim/modfile.h"

#include <stddef.h>


/* mkjmod.py reads the descriptor's fields at these offsets (on a 32-bit target); the build fails here first if
 * the layout ever moves. */
#if UINTPTR_MAX == 0xFFFFFFFFu
_Static_assert(offsetof(jim_module, abi_version) == 0 && offsetof(jim_module, kind) == 4 &&
                   offsetof(jim_module, id) == 8 && offsetof(jim_module, name) == 12 &&
                   offsetof(jim_module, state_size) == 16 && offsetof(jim_module, state_align) == 20 &&
                   offsetof(jim_module, bulk_size) == 24 && offsetof(jim_module, flags) == 156 &&
                   offsetof(jim_module, state_version) == 162 && sizeof(jim_module) == 280,
               "the module descriptor's layout changed: tools/mkjmod.py reads these offsets");
#endif

/* CRC-32 (IEEE 802.3, as zlib's), a byte at a time from a table made at first use: a file is checked once, at load
 * (the default set's 431 KB at every start: E226). */
JIM_COLD uint32_t jim_modfile_crc32(const void *data, uint32_t n)
{
    static uint32_t table[256];
    if (!table[1]) {
        for (uint32_t i = 0; i < 256u; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) {
                c = c & 1u ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            }
            table[i] = c;
        }
    }
    const uint8_t *p = data;
    uint32_t c = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < n; i++) {
        c = table[(c ^ p[i]) & 0xFFu] ^ (c >> 8);
    }
    return ~c;
}

static uint32_t crc32(const uint8_t *p, uint32_t n)
{
    return jim_modfile_crc32(p, n);
}

static uint32_t get16(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8;
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void put16(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void put32(uint8_t *p, uint32_t v)
{
    put16(p, v);
    put16(p + 2, v >> 16);
}

/* [at, at + n) inside [0, size) without overflow */
static int inside(uint32_t at, uint32_t n, uint32_t size)
{
    return at <= size && n <= size - at;
}

/* A 0-terminated string of at most `max` characters at `at` of the strings. */
static const char *string_at(const uint8_t *file, const jim_modfile_info *f, uint32_t at, uint32_t max)
{
    if (at >= f->strings_bytes) {
        return 0;
    }
    const char *s = (const char *)file + f->strings + at;
    for (uint32_t n = 0; at + n < f->strings_bytes && n <= max; n++) {
        if (!s[n]) {
            return n ? s : 0;
        }
    }
    return 0;
}

JIM_COLD const char *jim_modfile_folder(uint32_t kind)
{
    static const char *const folders[] = { 0,          "synth", "effect", "input",    "tape",  "note",
                                           "modulator", "mixer", "recorder", "clock", "utility" };
    return kind < sizeof folders / sizeof folders[0] ? folders[kind] : 0;
}

JIM_COLD const char *jim_modfile_check(const uint8_t *file, uint32_t bytes, jim_modfile_info *f)
{
    if (!file || bytes < JIM_MODFILE_HEADER || get32(file) != JIM_MODFILE_MAGIC) {
        return "not a module file";
    }
    if (get16(file + 4) != JIM_MODFILE_VERSION || get16(file + 6) != JIM_MODFILE_HEADER) {
        return "a module file of another format version";
    }
    f->machine = (uint16_t)get16(file + 46);
    if (get32(file + 8) != bytes ||
        bytes > (f->machine == JIM_MODFILE_MACHINE_HOST ? JIM_MODFILE_HOST_MAX : JIM_MODFILE_MAX)) {
        return "the file is cut short or too big";
    }
    if (f->machine > JIM_MODFILE_MACHINE_HOST) {
        return "built for a machine this JimOS doesn't know";
    }
    f->crc = get32(file + 12);
    if (crc32(file + 16, bytes - 16u) != f->crc) {
        return "the file is damaged (its CRC doesn't match)";
    }
    static const uint8_t at[] = { 8, 16, 20, 24, 28, 32, 36, 40, 48, 52, 56, 60, 64, 68, 72, 76, 80, 84, 88, 92,
                                  104, 108, 112, 116 };
    uint32_t *const to[] = { &f->file_bytes, &f->abi, &f->kind, &f->state_size, &f->state_align, &f->bulk_size,
                             &f->bulk_min, &f->flags, &f->version, &f->image, &f->image_bytes, &f->block_bytes,
                             &f->block_align, &f->descriptor, &f->relocs, &f->reloc_count, &f->imports,
                             &f->import_count, &f->strings, &f->strings_bytes, &f->code_bytes, &f->rodata_at,
                             &f->data_at, &f->bss_at };
    for (unsigned i = 0; i < sizeof at; i++) {
        *to[i] = get32(file + at[i]);
    }
    f->state_version = (uint16_t)get16(file + 44);
    f->requests = get32(file + 120);
    f->stacks = get32(file + 124);
    if (f->abi != JIM_MODULE_ABI_VERSION) {
        return "built for another JimOS (its module ABI): rebuild it"; /* ADR 0007, "Until 1.0.0" */
    }
    if (!jim_modfile_folder(f->kind)) {
        return "a kind of module this JimOS doesn't know";
    }
    if (f->machine == JIM_MODFILE_MACHINE_HOST) { /* the simulator's: a host library, its strings */
        f->id = inside(f->strings, f->strings_bytes, bytes) ? string_at(file, f, get32(file + 96), JIM_MODFILE_ID_MAX)
                                                            : 0;
        f->name = f->id ? string_at(file, f, get32(file + 100), JIM_NAME_MAX) : 0;
        return !inside(f->image, f->image_bytes, bytes) ? "the file's layout is broken"
               : !f->id || !f->name                    ? "no id, or no name"
                                                       : 0;
    }
    if (!inside(f->image, f->image_bytes, bytes) || f->image_bytes > f->block_bytes || !f->block_align ||
        (f->block_align & (f->block_align - 1u)) || f->block_align > 32u ||
        !inside(f->descriptor, (uint32_t)sizeof(jim_module), f->image_bytes) || (f->descriptor & 3u) ||
        f->reloc_count > bytes / JIM_MODFILE_RELOC || !inside(f->relocs, f->reloc_count * JIM_MODFILE_RELOC, bytes) ||
        f->import_count > bytes / 4u || !inside(f->imports, f->import_count * 4u, bytes) ||
        !inside(f->strings, f->strings_bytes, bytes)) {
        return "the file's layout is broken";
    }
    if (!inside(f->stacks, 2u * JIM_MODFILE_FIELDS, bytes)) {
        return "the file's layout is broken";
    }
    static const uint16_t limits[JIM_MODFILE_FIELDS] = JIM_MODFILE_STACKS;
    for (uint32_t i = 0; i < JIM_MODFILE_FIELDS; i++) {
        if (get16(file + f->stacks + 2u * i) > limits[i]) {
            return "it needs more stack than a module may have";
        }
    }
    f->id = string_at(file, f, get32(file + 96), JIM_MODFILE_ID_MAX);
    f->name = string_at(file, f, get32(file + 100), JIM_NAME_MAX);
    if (!f->id || !f->name) {
        return "no id, or no name";
    }
    for (uint32_t i = 0; i < f->import_count; i++) {
        if (!string_at(file, f, get32(file + f->imports + 4u * i), JIM_MODFILE_ID_MAX)) {
            return "an import's name is broken";
        }
    }
    for (uint32_t i = 0; i < f->reloc_count; i++) {
        const uint8_t *r = file + f->relocs + JIM_MODFILE_RELOC * i;
        const uint32_t where = get32(r), type = r[4], target = get16(r + 6);
        const uint32_t width = type == JIM_RELOC_ABS32 || type == JIM_RELOC_PCREL24 ? 4u : 2u;
        if (type < JIM_RELOC_ABS32 || type > JIM_RELOC_PCREL24 || !inside(where, width, f->image_bytes) ||
            (where & 1u) || (target != JIM_RELOC_BASE && target >= f->import_count)) {
            return "a relocation is broken";
        }
    }
    return 0;
}

static int same(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

static int compare(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return (int)(uint8_t)*a - (int)(uint8_t)*b;
}

static const void *find(const jim_export *exports, uint32_t count, const char *name)
{
    uint32_t lo = 0, hi = count;
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2u;
        const int c = compare(exports[mid].name, name);
        if (c == 0) {
            return exports[mid].address;
        }
        if (c < 0) {
            lo = mid + 1u;
        } else {
            hi = mid;
        }
    }
    return 0;
}

JIM_COLD const char *jim_modfile_link(const uint8_t *file, const jim_modfile_info *f, void *block,
                                      const jim_export *exports, uint32_t count, const jim_module **module)
{
    uint8_t *b = block;
    if (!b || ((uintptr_t)b & (f->block_align - 1u))) {
        return "no memory for its code";
    }
    for (uint32_t i = 0; i < f->import_count; i++) { /* every import found before anything is written */
        const char *name = string_at(file, f, get32(file + f->imports + 4u * i), JIM_MODFILE_ID_MAX);
        if (!find(exports, count, name)) {
            return "it calls something the core doesn't give modules";
        }
    }
    for (uint32_t i = 0; i < f->image_bytes; i++) {
        b[i] = file[f->image + i];
    }
    for (uint32_t i = f->image_bytes; i < f->block_bytes; i++) {
        b[i] = 0;
    }
    for (uint32_t i = 0; i < f->reloc_count; i++) {
        const uint8_t *r = file + f->relocs + JIM_MODFILE_RELOC * i;
        const uint32_t where = get32(r), type = r[4], target = get16(r + 6), addend = get32(r + 8);
        const uint32_t s = target == JIM_RELOC_BASE
                               ? (uint32_t)(uintptr_t)b
                               : (uint32_t)(uintptr_t)find(exports, count,
                                                           string_at(file, f, get32(file + f->imports + 4u * target),
                                                                     JIM_MODFILE_ID_MAX));
        const uint32_t value = s + addend;
        uint8_t *p = b + where;
        if (type == JIM_RELOC_ABS32) {
            put32(p, value);
        } else if (type == JIM_RELOC_HI16) {
            put16(p + 0, value >> 16);
        } else if (type == JIM_RELOC_LO16) {
            put16(p + 0, value);
        } else { /* PCREL24: the offset in halfwords from the instruction, its top 8 bits in the first half's low byte */
            const uint32_t d = value - (uint32_t)(uintptr_t)p;
            if ((d & 1u) || ((d & 0xFF000000u) != 0 && (d & 0xFF000000u) != 0xFF000000u)) {
                return "a call it makes can't reach the core from where it would load";
            }
            put16(p, (get16(p) & 0xFF00u) | ((d >> 17) & 0xFFu));
            put16(p + 2, d >> 1);
        }
    }
    const jim_module *m = (const jim_module *)(const void *)(b + f->descriptor);
    if (m->abi_version != f->abi || m->kind != f->kind || m->state_size != f->state_size ||
        m->state_align != f->state_align || m->bulk_size != f->bulk_size || m->flags != f->flags ||
        m->state_version != f->state_version || !m->id || !same(m->id, f->id)) {
        return "its descriptor doesn't match its header";
    }
    *module = m;
    return 0;
}
