/*
 * Module files (ADR 0018): the loader's checks and refusals on any host; in the Blackfin simulator, a real .jmod (the
 * core's test effect, tests/modules/gain.c, made by tools/mkjmod.py against the image) loaded, linked against the
 * core's export table and run beside the same code linked in: the same sound, bit for bit, and the same cycles (the
 * simulator's figure: no cache).
 */
#include "jim/modfile.h"

#include "support/test.h"

static uint8_t file[JIM_MODFILE_MAX] __attribute__((aligned(4)));

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static uint32_t crc32(const uint8_t *p, uint32_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++) {
            c = c & 1u ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        }
    }
    return ~c;
}

static void seal(uint32_t bytes)
{
    put32(file + 12, crc32(file + 16, bytes - 16u));
}

/* A minimal well-formed file: no code, an image a descriptor long, the strings "a.b", "ab". */
static uint32_t minimal(void)
{
    for (uint32_t i = 0; i < 1024u; i++) {
        file[i] = 0;
    }
    const uint32_t image = 128u, image_bytes = ((uint32_t)sizeof(jim_module) + 7u) & ~7u, strings = image + image_bytes, stacks = strings + 8u;
    const uint32_t bytes = stacks + 2u * JIM_MODFILE_FIELDS;
    put32(file, JIM_MODFILE_MAGIC);
    file[4] = JIM_MODFILE_VERSION;
    file[6] = JIM_MODFILE_HEADER;
    put32(file + 8, bytes);
    put32(file + 16, JIM_MODULE_ABI_VERSION);
    put32(file + 20, JIM_MODULE_EFFECT);
    put32(file + 28, 4);
    put32(file + 52, image);
    put32(file + 56, image_bytes);
    put32(file + 60, image_bytes);
    put32(file + 64, 32);
    put32(file + 68, 0);
    put32(file + 72, bytes);
    put32(file + 80, bytes);
    put32(file + 88, strings);
    put32(file + 92, 7);
    put32(file + 96, 0);
    put32(file + 100, 4);
    put32(file + 112, image_bytes); /* no code, no data: the descriptor is the read-only data */
    put32(file + 116, image_bytes);
    put32(file + 120, stacks);
    file[strings + 0] = 'a';
    file[strings + 1] = '.';
    file[strings + 2] = 'b';
    file[strings + 4] = 'a';
    file[strings + 5] = 'b';
    seal(bytes);
    return bytes;
}

static int says(const char *why, const char *text)
{
    unsigned i = 0;
    while (why[i] && why[i] == text[i]) {
        i++;
    }
    return why[i] == text[i];
}

static void checks_and_refusals(void)
{
    jim_modfile_info f;
    uint32_t n = minimal();
    CHECK(jim_modfile_check(file, n, &f) == 0);
    CHECK(f.kind == JIM_MODULE_EFFECT && f.id[0] == 'a' && f.name[1] == 'b');
    CHECK(jim_modfile_check(file, n - 1u, &f) != 0); /* cut short */
    file[300] ^= 1u;                                 /* a bit flipped: the CRC */
    CHECK(jim_modfile_check(file, n, &f) != 0);
    n = minimal();
    put32(file + 16, JIM_MODULE_ABI_VERSION + 1u); /* another ABI: built for another JimOS, refused with the reason */
    seal(n);
    {
        const char *why = jim_modfile_check(file, n, &f);
        CHECK(why != 0 && why[0] == 'b' && why[10] == 'a'); /* "built for another JimOS..." */
    }
    /* one format, number 1: a file of another number is refused for that, sealed or not, before the CRC is looked at */
    CHECK_EQ_I(JIM_MODFILE_VERSION, 1);
    for (unsigned other = 0; other <= 2u; other += 2u) {
        n = minimal();
        file[4] = (uint8_t)other;
        seal(n);
        const char *why = jim_modfile_check(file, n, &f);
        CHECK(why != 0 && says(why, "a module file of another format version"));
        file[300] ^= 1u; /* and a bad CRC behind it changes nothing: the format's number is read first */
        why = jim_modfile_check(file, n, &f);
        CHECK(why != 0 && says(why, "a module file of another format version"));
    }
    n = minimal();
    put32(file + 20, 77); /* an unknown kind */
    seal(n);
    CHECK(jim_modfile_check(file, n, &f) != 0);
    n = minimal();
    put32(file + 56, 100000); /* the image past the file */
    seal(n);
    CHECK(jim_modfile_check(file, n, &f) != 0);
    n = minimal();
    file[n - 2u * JIM_MODFILE_FIELDS + 4u] = 0xFF; /* process: a stack over its limit */
    file[n - 2u * JIM_MODFILE_FIELDS + 5u] = 0x7F;
    seal(n);
    CHECK(jim_modfile_check(file, n, &f) != 0);
    /* E331: an isolated module's callbacks have its own stacks; a privileged one's, JIM_MODFILE_STACKS */
    {
        const uint32_t process = n - 2u * JIM_MODFILE_FIELDS + 4u, draw = n - 2u * JIM_MODFILE_FIELDS + 6u;
        const uint32_t audio = JIM_MODFILE_STACK_ISOLATED_AUDIO - JIM_MODFILE_CALL_FRAME;
        n = minimal();
        file[process] = (uint8_t)audio, file[process + 1u] = (uint8_t)(audio >> 8); /* its whole audio stack */
        file[draw] = 0xFF, file[draw + 1u] = 0xFF;                                   /* 65535: far over 1288 */
        seal(n);
        CHECK(jim_modfile_check(file, n, &f) == 0); /* isolated: within its own */
        CHECK(!jim_modfile_stack_fits(file, &f, 1)); /* on the core's stack (no isolation) it wouldn't be */
        put32(file + 40, JIM_MODFILE_PRIVILEGED); /* privileged: on the core's stack */
        seal(n);
        CHECK(jim_modfile_check(file, n, &f) != 0);
        n = minimal();
        file[process] = (uint8_t)(audio + 1u), file[process + 1u] = (uint8_t)((audio + 1u) >> 8); /* one byte over */
        seal(n);
        CHECK(jim_modfile_check(file, n, &f) != 0);
    }
    n = minimal();
    put32(file + 100, 3); /* the name an empty string */
    seal(n);
    CHECK(jim_modfile_check(file, n, &f) != 0);
    n = minimal();
    put32(file + 20, 0); /* no kind, and one past the last */
    seal(n);
    CHECK(jim_modfile_check(file, n, &f) != 0);
    n = minimal();
    put32(file + 20, JIM_MODULE_MASTER + 1u);
    seal(n);
    CHECK(jim_modfile_check(file, n, &f) != 0);
}

/* ---- E250: the code's check (jim_modfile_scan), on files made here: the opcodes are the manual's (PRM rev 2.2,
 * Appendix C; modfile.c cites each). tools/test_modcheck.py does the same with objects the assembler made. ---- */

typedef struct {
    uint32_t where, type, target;
    int32_t addend;
} test_reloc;

/* A file whose code is `words` (16 bits each), then a descriptor; `relocs` against the block (JIM_RELOC_BASE) or its
 * one import, "x". */
static uint32_t coded(const uint16_t *words, uint32_t count, const test_reloc *relocs, uint32_t reloc_count)
{
    for (uint32_t i = 0; i < 2048u; i++) {
        file[i] = 0;
    }
    const uint32_t image = 128u, code = 2u * count, rodata = (code + 3u) & ~3u;
    const uint32_t image_bytes = rodata + (((uint32_t)sizeof(jim_module) + 7u) & ~7u);
    const uint32_t relocs_at = image + image_bytes, imports = relocs_at + JIM_MODFILE_RELOC * reloc_count;
    const uint32_t strings = imports + 4u, stacks = strings + 10u, bytes = stacks + 2u * JIM_MODFILE_FIELDS;
    put32(file, JIM_MODFILE_MAGIC);
    file[4] = JIM_MODFILE_VERSION;
    file[6] = JIM_MODFILE_HEADER;
    put32(file + 8, bytes);
    put32(file + 16, JIM_MODULE_ABI_VERSION);
    put32(file + 20, JIM_MODULE_EFFECT);
    put32(file + 28, 4);
    put32(file + 52, image);
    put32(file + 56, image_bytes);
    put32(file + 60, image_bytes);
    put32(file + 64, 32);
    put32(file + 68, rodata);
    put32(file + 72, relocs_at);
    put32(file + 76, reloc_count);
    put32(file + 80, imports);
    put32(file + 84, 1);
    put32(file + 88, strings);
    put32(file + 92, 9);
    put32(file + 96, 0);
    put32(file + 100, 4);
    put32(file + 104, code);
    put32(file + 108, rodata);
    put32(file + 112, image_bytes);
    put32(file + 116, image_bytes);
    put32(file + 120, stacks);
    for (uint32_t i = 0; i < count; i++) {
        file[image + 2u * i] = (uint8_t)words[i];
        file[image + 2u * i + 1u] = (uint8_t)(words[i] >> 8);
    }
    for (uint32_t i = 0; i < reloc_count; i++) {
        uint8_t *r = file + relocs_at + JIM_MODFILE_RELOC * i;
        put32(r, relocs[i].where);
        r[4] = (uint8_t)relocs[i].type;
        r[6] = (uint8_t)relocs[i].target;
        r[7] = (uint8_t)(relocs[i].target >> 8);
        put32(r + 8, (uint32_t)relocs[i].addend);
    }
    put32(file + imports, 7);
    static const char text[9] = { 'a', '.', 'b', 0, 'a', 'b', 0, 'x', 0 };
    for (uint32_t i = 0; i < 9u; i++) {
        file[strings + i] = (uint8_t)text[i];
    }
    seal(bytes);
    return bytes;
}

static int contains(const char *text, const char *part)
{
    for (; text && *text; text++) {
        uint32_t i = 0;
        while (part[i] && text[i] == part[i]) {
            i++;
        }
        if (!part[i]) {
            return 1;
        }
    }
    return 0;
}

/* The check's answer for `words` and `relocs`: null (it passes), or its words. */
static const char *scanned(const uint16_t *words, uint32_t count, const test_reloc *relocs, uint32_t reloc_count)
{
    jim_modfile_info f;
    return jim_modfile_check(file, coded(words, count, relocs, reloc_count), &f);
}

#define WORDS(...) (const uint16_t[]){ __VA_ARGS__ }, sizeof((const uint16_t[]){ __VA_ARGS__ }) / 2u
#define PASSES(...) CHECK(scanned(WORDS(__VA_ARGS__), 0, 0) == 0)
#define REFUSED(what, ...) CHECK(contains(scanned(WORDS(__VA_ARGS__), 0, 0), what))
#define NOP 0x0000
#define RTS 0x0010

static void code_instructions(void)
{
    PASSES(NOP, RTS);
    PASSES(0x3001, 0x0167, 0x0127, 0x0240, 0x0260, RTS); /* R0 = R1; [--SP] = RETS; RETS = [SP++]; PREFETCH */
    REFUSED("RTI at +0x2", NOP, 0x0011, RTS);
    REFUSED("RTX", 0x0012);
    REFUSED("RTN", 0x0013);
    REFUSED("RTE", 0x0014);
    REFUSED("IDLE", 0x0020);
    REFUSED("CSYNC", 0x0023);
    REFUSED("SSYNC", 0x0024);
    REFUSED("EMUEXCPT", 0x0025);
    REFUSED("ABORT", 0x002F);
    REFUSED("CLI", 0x0033);
    REFUSED("STI", 0x0041);
    REFUSED("RAISE", 0x0095);
    REFUSED("EXCPT", 0x00A0);
    REFUSED("EXCPT", 0x00AF);
    REFUSED("TESTSET", 0x00B1);
    REFUSED("FLUSHINV", 0x0248);
    REFUSED("FLUSH at", 0x0272); /* FLUSH [P2++] */
    REFUSED("IFLUSH", 0x0259);
    REFUSED("IFLUSH", 0x0279);
    REFUSED("a move of a system register", 0x3E10); /* SYSCFG = R0 */
    REFUSED("a move of a system register", 0x31C3); /* R0 = RETI */
    REFUSED("a move of a system register", 0x3E08); /* SEQSTAT = R0 */
    REFUSED("a push or pop of a system register", 0x017B); /* [--SP] = RETI */
    REFUSED("a push or pop of a system register", 0x013C); /* RETX = [SP++] */
    REFUSED("an address in the processor's registers at +0x2", NOP, 0xE148, 0xFFC0, RTS); /* P0.H = 0xFFC0 */
    REFUSED("an address in the processor's registers", 0xE150, 0xFFE0); /* I0.H */
    REFUSED("an address in the processor's registers", 0xE158, 0xFFFF); /* B0.H */
    REFUSED("an address in the processor's registers", 0xE14E, 0xFFC0); /* SP.H */
    PASSES(0xE148, 0xFFBF, 0xE140, 0xFFC0, 0xE154, 0xFFC0, 0xE15C, 0xFFC0, RTS); /* below; R0.H; M0.H; L0.H */
    PASSES(0xE108, 0xFFC0, RTS); /* P0.L: a low half says nothing */
    REFUSED("an instruction cut short", NOP, 0xE148);
    /* the same words as a 32-bit instruction's second half are an immediate, not an instruction */
    PASSES(0xE100, 0x0011, 0xE120, 0x0020, RTS);
}

static void code_jumps(void)
{
    PASSES(0x2001, RTS); /* JUMP.S to the next instruction */
    PASSES(0x1802, NOP, RTS, 0x2FFD); /* IF CC JUMP +4; JUMP.S -6: to the start */
    REFUSED("a jump, call or loop", 0x2100, RTS); /* JUMP.S past the code */
    REFUSED("a jump, call or loop", 0x2FFF, RTS); /* before it */
    REFUSED("a jump, call or loop to outside its code or into an instruction at +0x0", 0x2002, 0xE100, 0x1234,
            RTS); /* into an instruction's second half */
    REFUSED("a jump, call or loop", 0x2002, RTS); /* to the code's very end */
    REFUSED("a jump, call or loop", 0xE3FF, 0xFFFE, RTS); /* CALL -4: before the code (no relocation: not the core's) */
    REFUSED("a jump, call or loop", 0xE200, 0x4000, RTS); /* JUMP.L far out */
    PASSES(0xE300, 0x0002, RTS); /* CALL +4: its own RTS */
    PASSES(0xE082, 0x0003, NOP, NOP, RTS); /* LSETUP (+4, +6) LC0 */
    REFUSED("a jump, call or loop", 0xE082, 0x0030, NOP, NOP, RTS); /* its end outside */
    REFUSED("a jump, call or loop", 0xE0A1, 0x1003, NOP, NOP, RTS); /* LC0 = P1: its start inside itself */
    PASSES(0xC803, 0x1800, NOP, NOP, RTS); /* MNOP || NOP || NOP */
    REFUSED("a parallel instruction's part", 0xC803, 0x1800, 0xE100, 0x0000, RTS);
    REFUSED("a parallel instruction cut short", 0xC803, 0x1800, NOP);
    REFUSED("a jump, call or loop", 0x2003, 0xC803, 0x1800, NOP, NOP, RTS); /* into a parallel issue */
    REFUSED("RTI", 0xC803, 0x1800, NOP, 0x0011, RTS); /* a parallel part is checked too */
}

#define RELOCS(...) (const test_reloc[]){ __VA_ARGS__ }, sizeof((const test_reloc[]){ __VA_ARGS__ }) / sizeof(test_reloc)

static void code_relocations(void)
{
    /* CALL x; P0.H = block + 8; P0.L = block + 8; R0.L = x; RTS; and a pointer in the descriptor (its id's field) */
    const uint16_t good[] = { 0xE300, 0, 0xE148, 0, 0xE108, 0, 0xE100, 0, RTS, NOP };
    CHECK(scanned(good, 10, RELOCS({ 0, JIM_RELOC_PCREL24, 0, 0 }, { 6, JIM_RELOC_HI16, JIM_RELOC_BASE, 8 },
                                   { 10, JIM_RELOC_LO16, JIM_RELOC_BASE, 8 }, { 14, JIM_RELOC_LO16, 0, 4 },
                                   { 28, JIM_RELOC_ABS32, JIM_RELOC_BASE, 20 })) == 0);
    CHECK(contains(scanned(good, 10, RELOCS({ 6, JIM_RELOC_HI16, JIM_RELOC_BASE, 8 }, { 0, JIM_RELOC_PCREL24, 0, 0 })),
                   "a relocation out of order"));
    CHECK(contains(scanned(good, 10, RELOCS({ 0, JIM_RELOC_PCREL24, JIM_RELOC_BASE, 16 })),
                   "a call's relocation that isn't a core function's"));
    CHECK(contains(scanned(good, 10, RELOCS({ 0, JIM_RELOC_PCREL24, 0, 2 })),
                   "a call's relocation that isn't a core function's"));
    CHECK(contains(scanned(good, 10, RELOCS({ 4, JIM_RELOC_PCREL24, 0, 0 })), "a relocation that isn't on a call"));
    CHECK(contains(scanned(good, 10, RELOCS({ 2, JIM_RELOC_HI16, JIM_RELOC_BASE, 8 })),
                   "a relocation that isn't on a register's half")); /* over the CALL's own offset */
    CHECK(contains(scanned(good, 10, RELOCS({ 6, JIM_RELOC_LO16, JIM_RELOC_BASE, 8 })),
                   "a relocation that isn't on a register's half")); /* a low half's on a high half's instruction */
    CHECK(contains(scanned(good, 10, RELOCS({ 16, JIM_RELOC_LO16, JIM_RELOC_BASE, 8 })),
                   "a relocation that isn't on an instruction's field")); /* on the RTS: it would make an opcode */
    CHECK(contains(scanned(good, 10, RELOCS({ 6, JIM_RELOC_HI16, JIM_RELOC_BASE, 100000 })),
                   "a relocation to an address outside the module"));
    CHECK(contains(scanned(good, 10, RELOCS({ 6, JIM_RELOC_HI16, JIM_RELOC_BASE, -4 })),
                   "a relocation to an address outside the module"));
    CHECK(contains(scanned(good, 10, RELOCS({ 14, JIM_RELOC_LO16, 0, 0x10000 })),
                   "a relocation far outside the export it names"));
    CHECK(contains(scanned(good, 10, RELOCS({ 4, JIM_RELOC_ABS32, JIM_RELOC_BASE, 8 })), "a data relocation in the code"));
    CHECK(contains(scanned(good, 10, RELOCS({ 28, JIM_RELOC_HI16, JIM_RELOC_BASE, 8 })), "a code relocation in the data"));
    /* a relocated high half is the module's or an export's address: not judged by what the file holds there */
    CHECK(scanned(WORDS(0xE148, 0xFFFF, RTS), RELOCS({ 2, JIM_RELOC_HI16, 0, 0 })) == 0);
    CHECK(contains(scanned(WORDS(0xE148, 0xFFFF, RTS), 0, 0), "an address in the processor's registers"));
    { /* the sections' order and sizes */
        jim_modfile_info f;
        uint32_t n = coded(good, 10, 0, 0);
        put32(file + 104, 19); /* an odd code size */
        seal(n);
        CHECK(contains(jim_modfile_check(file, n, &f), "sections that don't fit together"));
        n = coded(good, 10, 0, 0);
        put32(file + 108, 4); /* read-only data inside the code */
        seal(n);
        CHECK(contains(jim_modfile_check(file, n, &f), "sections that don't fit together"));
        n = coded(good, 10, 0, 0);
        put32(file + 68, 0); /* the descriptor in the code */
        seal(n);
        CHECK(contains(jim_modfile_check(file, n, &f), "sections that don't fit together"));
    }
}

#if defined(__bfin__)
#include "modules.h"      /* tests/modules: jim_test_gain */
#include "modfile_gain.h" /* gain_jmod[], gain_jmod_bytes: its .jmod (tests/CMakeLists.txt) */

static uint8_t block[16384] __attribute__((aligned(32)));
static uint64_t state_a[128], state_b[128];

static uint32_t cycles(void)
{
    uint32_t c;
    __asm__ volatile("%0 = CYCLES;" : "=d"(c));
    return c;
}

/* Linked in and loaded side by side: noise through a sweep of its gain and its mix, 64 frames a block. */
static void loaded_equals_built_in(void)
{
    jim_modfile_info f;
    const jim_module *m = 0;
    for (uint32_t i = 0; i < gain_jmod_bytes; i++) {
        file[i] = gain_jmod[i];
    }
    CHECK(jim_modfile_check(file, gain_jmod_bytes, &f) == 0);
    CHECK(f.block_bytes <= sizeof block);
    CHECK(jim_modfile_link(file, &f, block, jim_exports, jim_export_count, &m) == 0);
    CHECK(m != 0 && m != &jim_test_gain && m->state_size == jim_test_gain.state_size);
    if (!m) {
        return;
    }
    const jim_module_config config = { .max_frames = 64 };
    m->init(state_a, &config);
    jim_test_gain.init(state_b, &config);
    q31 la[64], ra[64], lb[64], rb[64];
    uint32_t ha = TEST_HASH_START, hb = TEST_HASH_START, ca = 0, cb = 0, x = 12345u;
    for (uint32_t blockno = 0; blockno < 400u; blockno++) {
        if (blockno % 50u == 0) {
            const jim_event e = { .type = JIM_EVENT_PARAM, .param = (uint8_t)(blockno / 50u),
                                  .value = (q15)(4000 + 3000 * (blockno / 50u)) };
            m->handle_event(state_a, &e);
            jim_test_gain.handle_event(state_b, &e);
        }
        for (uint32_t i = 0; i < 64u; i++) {
            x = x * 1664525u + 1013904223u;
            la[i] = lb[i] = (q31)(x & 0xFFFFFF00u) >> 2;
            ra[i] = rb[i] = (q31)(x << 8) >> 3;
        }
        uint32_t t = cycles();
        m->process(state_a, la, ra, la, ra, 64);
        ca += cycles() - t;
        t = cycles();
        jim_test_gain.process(state_b, lb, rb, lb, rb, 64);
        cb += cycles() - t;
        ha = test_hash_stereo(ha, la, ra, 64);
        hb = test_hash_stereo(hb, lb, rb, 64);
    }
    CHECK(ha == hb);
    test_print("    cycles a block, loaded ");
    test_print_int(ca / 400u);
    test_print(", built in ");
    test_print_int(cb / 400u);
    test_print("\n");
    /* the simulator has no cache: the same instructions take the same cycles wherever they are */
    CHECK(ca <= cb + cb / 100u && cb <= ca + ca / 100u);
    char text[16];
    CHECK(m->show(state_a, 0, text, sizeof text) == jim_test_gain.show(state_b, 0, text, sizeof text));
}

static void refuses_an_unknown_import(void)
{
    jim_modfile_info f;
    const jim_module *m = 0;
    for (uint32_t i = 0; i < gain_jmod_bytes; i++) {
        file[i] = gain_jmod[i];
    }
    CHECK(jim_modfile_check(file, gain_jmod_bytes, &f) == 0);
    CHECK(jim_modfile_link(file, &f, block, jim_exports, 3u, &m) != 0); /* a table without its names */
    CHECK(m == 0);
}
#endif

int main(void)
{
    RUN(checks_and_refusals);
    RUN(code_instructions);
    RUN(code_jumps);
    RUN(code_relocations);
#if defined(__bfin__)
    RUN(loaded_equals_built_in);
    RUN(refuses_an_unknown_import);
#endif
    return test_summary();
}
