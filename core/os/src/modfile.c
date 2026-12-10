/* Module files: checked and linked (jim/modfile.h, ADR 0018). Main loop only. */
#include "jim/modfile.h"

#include <stddef.h>


/* mkjmod.py reads the descriptor's fields at these offsets (on a 32-bit target); the build fails here first if
 * the layout ever moves. */
#if UINTPTR_MAX == 0xFFFFFFFFu
_Static_assert(offsetof(jim_module, abi_version) == 0 && offsetof(jim_module, kind) == 4 &&
                   offsetof(jim_module, id) == 8 && offsetof(jim_module, name) == 12 &&
                   offsetof(jim_module, state_size) == 16 && offsetof(jim_module, state_align) == 20 &&
                   offsetof(jim_module, bulk_size) == 24 && offsetof(jim_module, tracks) == 156 &&
                   offsetof(jim_module, state_version) == 158 && sizeof(jim_module) == JIM_MODFILE_DESCRIPTOR,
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

#if defined(__bfin__)
#define MAIN_LOOP_DATA __attribute__((section(".sdram"))) /* cleared at each use */
#else
#define MAIN_LOOP_DATA
#endif

static char refusal[96] MAIN_LOOP_DATA; /* jim_modfile_refusal's words */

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
                                           "modulator", "mixer", "recorder", "clock", "utility",
                                           "drum",      "synth-play-style", "drum-play-style",
                                           "master-secondary" };
    return kind < sizeof folders / sizeof folders[0] ? folders[kind] : 0;
}

/* E331: each callback's stack within what it runs on: a privileged module's (`core` 1: the core's stack) within
 * JIM_MODFILE_STACKS, an isolated one's within its own user stack (the audio path's or the main loop's). */
JIM_COLD int jim_modfile_stack_fits(const uint8_t *file, const jim_modfile_info *f, int core)
{
    static const uint16_t limits[JIM_MODFILE_FIELDS] = JIM_MODFILE_STACKS;
    for (uint32_t i = 0; i < JIM_MODFILE_FIELDS; i++) {
        const uint32_t own = (JIM_MODFILE_AUDIO_FIELDS >> i) & 1u ? JIM_MODFILE_STACK_ISOLATED_AUDIO
                                                                   : JIM_MODFILE_STACK_ISOLATED_MAIN;
        if (get16(file + f->stacks + 2u * i) > (core ? limits[i] : own - JIM_MODFILE_CALL_FRAME)) {
            return 0;
        }
    }
    return 1;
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
    static const uint8_t at[] = { 8, 16, 20, 24, 28, 32, 36, 48, 52, 56, 60, 64, 68, 72, 76, 80, 84, 88, 92,
                                  104, 108, 112, 116 };
    uint32_t *const to[] = { &f->file_bytes, &f->abi, &f->kind, &f->state_size, &f->state_align, &f->bulk_size,
                             &f->bulk_min, &f->version, &f->image, &f->image_bytes, &f->block_bytes,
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
        !inside(f->descriptor, JIM_MODFILE_DESCRIPTOR, f->image_bytes) || (f->descriptor & 3u) ||
        f->reloc_count > bytes / JIM_MODFILE_RELOC || !inside(f->relocs, f->reloc_count * JIM_MODFILE_RELOC, bytes) ||
        f->import_count > bytes / 4u || !inside(f->imports, f->import_count * 4u, bytes) ||
        !inside(f->strings, f->strings_bytes, bytes)) {
        return "the file's layout is broken";
    }
    if (!inside(f->stacks, 2u * JIM_MODFILE_FIELDS, bytes)) {
        return "the file's layout is broken";
    }
    if (!jim_modfile_stack_fits(file, f, (f->requests & JIM_MODFILE_PRIVILEGED) != 0)) {
        return "it needs more stack than a module may have";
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
    if ((f->requests & JIM_MODFILE_DATA_APART) && (f->data_at & 31u)) {
        return "its data can't be placed apart as its header says"; /* E254 */
    }
    uint32_t where = 0; /* E250: its code and what its relocations patch */
    const char *bad = jim_modfile_scan(file, f, &where);
    return bad ? jim_modfile_refusal(bad, where) : 0;
}

JIM_COLD const char *jim_modfile_refusal(const char *what, uint32_t at)
{
    static const char digits[] = "0123456789abcdef";
    uint32_t n = 0;
    for (const char *p = "its code: "; *p; p++) {
        refusal[n++] = *p;
    }
    for (; *what && n < sizeof refusal - 16u; what++) {
        refusal[n++] = *what;
    }
    for (const char *p = " at +0x"; *p; p++) {
        refusal[n++] = *p;
    }
    int shown = 0;
    for (int shift = 20; shift >= 0; shift -= 4) {
        const uint32_t d = (at >> shift) & 15u;
        if (d || shown || !shift) {
            refusal[n++] = digits[d];
            shown = 1;
        }
    }
    refusal[n] = 0;
    return refusal;
}

/* ---- the code's check ----
 *
 * A module file's code and relocations, checked before it loads (jim_modfile_scan; E250, ADR 0019). A
 * first line in front of isolation, never the protection by itself: a file can still reach any instruction through a
 * computed jump, and what stops it then is user mode (SAFETY.md S10). What this catches is the honest mistake and the
 * lazy attack, with the instruction's name and place in the log, before any of the file's code runs. tools/mkjmod.py
 * makes the same check when the file is built (keep the two alike; tools/test_modcheck.py runs both over the same bad
 * files).
 *
 * The opcodes are the manual's: Blackfin Processor Programming Reference rev 2.2 (PRM), Appendix C.
 * - An instruction is 16 bits when its first word is below 0xC000, else 32 (every 32-bit opcode of Appendix C, listed
 *   by code from p. C-141, begins 0xC000 or above; p. C-11: the length is in the first word). 0xC800-0xCFFF opens a
 *   parallel issue: two 16-bit instructions follow it (p. C-102's MNOP; p. C-104: "add 0x0800 0000"). mkjmod checks
 *   this rule against the disassembler's boundaries at every build.
 * - Refused:
 *     RTI, RTX, RTN, RTE (0x0011-0x0014, Table C-9, p. C-14): protected (Table 3-3, p. 3-4);
 *     IDLE, CSYNC, SSYNC, EMUEXCPT, ABORT (0x0020, 0x0023-0x0025, 0x002F), CLI, STI (0x0030-0x0037, 0x0040-0x0047),
 *     RAISE, EXCPT (0x0090-0x00AF), TESTSET (0x00B0-0x00B7): Table C-18, pp. C-101, C-102. CLI, STI, RAISE and IDLE are
 *       protected; a module returns by RTS and has no exception to raise (the call's way back is the core's own EXCPT,
 *       isolate_entry.S); the rest it has no use for (it writes no register that needs a sync);
 *     FLUSH, FLUSHINV, IFLUSH, with [Preg] or [Preg++] (0x0248-0x025F, 0x0268-0x027F, Table C-19, p. C-103): the caches
 *       are the core's, and IFLUSH at a loop's end stalls the processor for ever (anomaly 05000443);
 *     a move, push or pop of USP, SEQSTAT, SYSCFG, RETI, RETX, RETN, RETE or EMUDAT (register group 7, Table C-4,
 *       p. C-8; moves 0x3000-0x3FFF, Table C-11, p. C-29; push and pop 0x0100-0x017F, Table C-12, p. C-38): none is
 *       accessible in user mode (Table 3-2, p. 3-4);
 *     a pointer, index or base register's high half loaded with 0xFFC0 or more (reg_hi = uimm16, 0xE140-0xE15F, Table
 *       C-10, p. C-16): an address in the processor's registers (p. 3-4);
 *     a jump, call or loop set-up (0x1000-0x2FFF, 0xE200-0xE3FF, 0xE080-0xE0FF, Table C-9, pp. C-13 to C-15) to
 *       anywhere but the start of an instruction of the module's own (a call of the core goes by a relocation against
 *       an export: the loader's);
 *     a relocation that patches anything but the instruction field or the data word its kind is for, or names an
 *       address outside the module, or far from the export it is against;
 *     sections that don't fit together.
 * Main loop only.
 */
/* A bit for each 16 bits of the biggest file's code: set where an instruction starts. */
static uint8_t marks[JIM_MODFILE_MAX / 16u] MAIN_LOOP_DATA;

static int32_t sext(uint32_t v, uint32_t bits)
{
    return (int32_t)(v & (1u << (bits - 1u)) ? v | ~((1u << bits) - 1u) : v);
}

JIM_COLD static const char *forbidden(uint32_t w0, uint32_t w1, int relocated)
{
    if (w0 < 0xC000u) {
        static const struct {
            uint16_t mask, value;
            const char *what;
        } list[] = {
            { 0xFFFF, 0x0011, "RTI" },      { 0xFFFF, 0x0012, "RTX" },      { 0xFFFF, 0x0013, "RTN" },
            { 0xFFFF, 0x0014, "RTE" },      { 0xFFFF, 0x0020, "IDLE" },     { 0xFFFF, 0x0023, "CSYNC" },
            { 0xFFFF, 0x0024, "SSYNC" },    { 0xFFFF, 0x0025, "EMUEXCPT" }, { 0xFFFF, 0x002F, "ABORT" },
            { 0xFFF8, 0x0030, "CLI" },      { 0xFFF8, 0x0040, "STI" },      { 0xFFF0, 0x0090, "RAISE" },
            { 0xFFF0, 0x00A0, "EXCPT" },    { 0xFFF8, 0x00B0, "TESTSET" },  { 0xFFD8, 0x0248, "FLUSHINV" },
            { 0xFFD8, 0x0250, "FLUSH" },    { 0xFFD8, 0x0258, "IFLUSH" },
        };
        if (w0 < 0x0300u) { /* all of them are down here */
            for (unsigned i = 0; i < sizeof list / sizeof list[0]; i++) {
                if ((w0 & list[i].mask) == list[i].value) {
                    return list[i].what;
                }
            }
            if ((w0 & 0xFF80u) == 0x0100u && ((w0 >> 3) & 7u) == 7u) {
                return "a push or pop of a system register";
            }
        } else if ((w0 & 0xF000u) == 0x3000u && (((w0 >> 9) & 7u) == 7u || ((w0 >> 6) & 7u) == 7u)) {
            return "a move of a system register";
        }
        return 0;
    }
    if ((w0 & 0xFFE0u) == 0xE140u && !relocated && w1 >= 0xFFC0u) {
        const uint32_t group = (w0 >> 3) & 3u, reg = w0 & 7u;
        if (group == 1u || (group >= 2u && reg < 4u)) { /* P0-P5, SP, FP; I0-I3; B0-B3 */
            return "an address in the processor's registers";
        }
    }
    return 0;
}

/* Where a PC-relative jump, call or loop set-up at `pc` goes: how many targets (0-2), in t[]. */
static unsigned targets(uint32_t pc, uint32_t w0, uint32_t w1, int32_t t[2])
{
    if ((w0 & 0xF000u) == 0x1000u) { /* IF CC JUMP pcrel11m2 */
        t[0] = (int32_t)pc + 2 * sext(w0 & 0x3FFu, 10);
        return 1;
    }
    if ((w0 & 0xF000u) == 0x2000u) { /* JUMP.S pcrel13m2 */
        t[0] = (int32_t)pc + 2 * sext(w0 & 0xFFFu, 12);
        return 1;
    }
    if ((w0 & 0xFE00u) == 0xE200u) { /* JUMP.L, CALL pcrel25m2 */
        t[0] = (int32_t)pc + 2 * sext((w0 & 0xFFu) << 16 | w1, 24);
        return 1;
    }
    if ((w0 & 0xFF80u) == 0xE080u) { /* LSETUP (pcrel5m2, pcrel11m2) */
        t[0] = (int32_t)(pc + 2u * (w0 & 0xFu));
        t[1] = (int32_t)(pc + 2u * (w1 & 0x3FFu));
        return 2;
    }
    return 0;
}

/* The relocation at index `i`: where, type, target, addend. */
typedef struct {
    uint32_t where, type, target;
    int32_t addend;
} reloc_t;

static reloc_t reloc_at(const uint8_t *file, const jim_modfile_info *f, uint32_t i)
{
    const uint8_t *r = file + f->relocs + JIM_MODFILE_RELOC * i;
    return (reloc_t){ get32(r), r[4], get16(r + 6), (int32_t)get32(r + 8) };
}

JIM_COLD const char *jim_modfile_scan(const uint8_t *file, const jim_modfile_info *f, uint32_t *at)
{
    const uint8_t *code = file + f->image;
    const uint32_t end = f->code_bytes;
    *at = 0;
    if ((end & 1u) || end > f->rodata_at || f->rodata_at > f->data_at || f->data_at > f->image_bytes ||
        f->image_bytes > f->bss_at || f->bss_at > f->block_bytes || f->descriptor < f->rodata_at) {
        return "sections that don't fit together";
    }
    /* The relocations: in order, none over another; each kind where it belongs and to an address of the module's or
     * of the export it names. */
    uint32_t last_end = 0;
    for (uint32_t i = 0; i < f->reloc_count; i++) {
        const reloc_t r = reloc_at(file, f, i);
        const uint32_t width = r.type == JIM_RELOC_ABS32 || r.type == JIM_RELOC_PCREL24 ? 4u : 2u;
        *at = r.where;
        if (r.where < last_end || (r.where & 1u) || r.where > f->image_bytes || width > f->image_bytes - r.where) {
            return "a relocation out of order or out of the file";
        }
        last_end = r.where + width;
        if (r.type == JIM_RELOC_PCREL24) {
            if (r.target == JIM_RELOC_BASE || r.addend != 0) {
                return "a call's relocation that isn't a core function's";
            }
        } else if (r.target == JIM_RELOC_BASE) {
            if (r.addend < 0 || (uint32_t)r.addend > f->block_bytes) {
                return "a relocation to an address outside the module";
            }
        } else if (r.addend < 0 || (uint32_t)r.addend >= JIM_MODCHECK_IMPORT_ADDEND) {
            return "a relocation far outside the export it names";
        }
        if (r.type == JIM_RELOC_ABS32) {
            if (r.where < f->rodata_at || (r.where & 3u)) {
                return "a data relocation in the code";
            }
        } else if (r.where >= end) {
            return "a code relocation in the data";
        }
    }
    for (uint32_t i = 0; i < (end + 15u) / 16u; i++) {
        marks[i] = 0;
    }
    /* Pass 1: every instruction, its relocations on its own fields; where each starts. */
    uint32_t next = 0; /* the next relocation in the code */
    uint32_t parallel = 0;
    for (uint32_t pc = 0; pc < end;) {
        const uint32_t w0 = get16(code + pc);
        const uint32_t n = w0 < 0xC000u ? 2u : 4u;
        *at = pc;
        if (n == 4u && pc + 4u > end) {
            return "an instruction cut short";
        }
        if (parallel && n != 2u) {
            return "a parallel instruction's part that isn't 16 bits";
        }
        const uint32_t w1 = n == 4u ? get16(code + pc + 2u) : 0u;
        int imm = 0;
        while (next < f->reloc_count) {
            const reloc_t r = reloc_at(file, f, next);
            if (r.where >= pc + n) {
                break;
            }
            if (n == 2u) {
                return "a relocation that isn't on an instruction's field";
            }
            if (r.where == pc) {
                if (r.type != JIM_RELOC_PCREL24 || (w0 & 0xFE00u) != 0xE200u) {
                    return "a relocation that isn't on a call or a jump";
                }
            } else {
                if (!((r.type == JIM_RELOC_HI16 && (w0 & 0xFFE0u) == 0xE140u) ||
                      (r.type == JIM_RELOC_LO16 && (w0 & 0xFFE0u) == 0xE100u))) {
                    return "a relocation that isn't on a register's half";
                }
                imm = 1;
            }
            next++;
        }
        const char *what = forbidden(w0, w1, imm);
        if (what) {
            return what;
        }
        if (!parallel) {
            marks[pc >> 4] |= (uint8_t)(1u << ((pc >> 1) & 7u));
        }
        parallel = n == 4u && (w0 & 0xF800u) == 0xC800u ? 2u : parallel ? parallel - 1u : 0u;
        pc += n;
    }
    if (parallel) {
        *at = end;
        return "a parallel instruction cut short";
    }
    /* Pass 2: every jump, call and loop inside the module lands on an instruction of its own. */
    next = 0;
    for (uint32_t pc = 0; pc < end;) {
        const uint32_t w0 = get16(code + pc);
        const uint32_t n = w0 < 0xC000u ? 2u : 4u;
        const uint32_t w1 = n == 4u ? get16(code + pc + 2u) : 0u;
        int relocated = 0;
        while (next < f->reloc_count && reloc_at(file, f, next).where < pc + n) {
            relocated |= reloc_at(file, f, next).where == pc; /* a call of the core: the loader's to resolve */
            next++;
        }
        int32_t t[2];
        const unsigned count = relocated ? 0u : targets(pc, w0, w1, t);
        for (unsigned k = 0; k < count; k++) {
            const uint32_t to = (uint32_t)t[k];
            if (t[k] < 0 || to >= end || !(marks[to >> 4] & (1u << ((to >> 1) & 7u)))) {
                *at = pc;
                return "a jump, call or loop to outside its code or into an instruction";
            }
        }
        pc += n;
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

/* E254: where the block's offset `at` is: in the block, or, its data placed apart, in `data` from data_at on. */
static uint8_t *placed(const jim_modfile_info *f, uint8_t *b, uint8_t *data, uint32_t at)
{
    return data && at >= f->data_at ? data + (at - f->data_at) : b + at;
}

JIM_COLD const char *jim_modfile_link(const uint8_t *file, const jim_modfile_info *f, void *block,
                                      const jim_export *exports, uint32_t count, const jim_module **module)
{
    return jim_modfile_link_apart(file, f, block, 0, exports, count, module);
}

JIM_COLD const char *jim_modfile_link_apart(const uint8_t *file, const jim_modfile_info *f, void *block, void *apart,
                                            const jim_export *exports, uint32_t count, const jim_module **module)
{
    uint8_t *b = block;
    uint8_t *data = apart;
    if (!b || ((uintptr_t)b & (f->block_align - 1u))) {
        return "no memory for its code";
    }
    if (data && (!(f->requests & JIM_MODFILE_DATA_APART) || ((uintptr_t)data & 31u))) {
        return "its data can't be placed apart";
    }
    for (uint32_t i = 0; i < f->import_count; i++) { /* every import found before anything is written */
        const char *name = string_at(file, f, get32(file + f->imports + 4u * i), JIM_MODFILE_ID_MAX);
        if (!find(exports, count, name)) {
            return "it calls something the core doesn't give modules";
        }
    }
    for (uint32_t i = 0; i < f->image_bytes; i++) {
        *placed(f, b, data, i) = file[f->image + i];
    }
    for (uint32_t i = f->image_bytes; i < f->block_bytes; i++) {
        *placed(f, b, data, i) = 0;
    }
    for (uint32_t i = 0; i < f->reloc_count; i++) {
        const uint8_t *r = file + f->relocs + JIM_MODFILE_RELOC * i;
        const uint32_t where = get32(r), type = r[4], target = get16(r + 6), addend = get32(r + 8);
        const uint32_t value =
            target == JIM_RELOC_BASE
                ? (uint32_t)(uintptr_t)placed(f, b, data, addend) /* the module's own: its side by its offset (E254) */
                : (uint32_t)(uintptr_t)find(exports, count,
                                            string_at(file, f, get32(file + f->imports + 4u * target),
                                                      JIM_MODFILE_ID_MAX)) +
                      addend;
        uint8_t *p = placed(f, b, data, where);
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
    const jim_module *m = (const jim_module *)(const void *)placed(f, b, data, f->descriptor);
    if (m->abi_version != f->abi || m->kind != f->kind || m->state_size != f->state_size ||
        m->state_align != f->state_align || m->bulk_size != f->bulk_size ||
        m->state_version != f->state_version || !m->id || !same(m->id, f->id)) {
        return "its descriptor doesn't match its header";
    }
    *module = m;
    return 0;
}
