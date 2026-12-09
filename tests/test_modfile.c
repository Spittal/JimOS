/*
 * Module files (ADR 0018): the loader's checks and refusals on any host; in the Blackfin simulator, chef's real .jmod
 * (tools/mkjmod.py, built with the image) loaded, linked against the core's export table and run beside the built-in
 * chef: the same sound, bit for bit, and the same cycles (the simulator's figure: no cache).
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
    put32(file + 124, stacks);
    file[strings + 0] = 'a';
    file[strings + 1] = '.';
    file[strings + 2] = 'b';
    file[strings + 4] = 'a';
    file[strings + 5] = 'b';
    seal(bytes);
    return bytes;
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
    n = minimal();
    put32(file + 100, 3); /* the name an empty string */
    seal(n);
    CHECK(jim_modfile_check(file, n, &f) != 0);
    CHECK(jim_modfile_folder(JIM_MODULE_SYNTH)[0] == 's' && jim_modfile_folder(JIM_MODULE_EFFECT)[0] == 'e' &&
          jim_modfile_folder(0) == 0 && jim_modfile_folder(11) == 0);
}

#if defined(__bfin__)
#include "jim/engines/chef.h"
#include "modfile_chef.h" /* chef_jmod[], chef_jmod_bytes: the .jmod the image ships (tests/CMakeLists.txt) */

static uint8_t block[16384] __attribute__((aligned(32)));
static uint64_t state_a[128], state_b[128];

static uint32_t cycles(void)
{
    uint32_t c;
    __asm__ volatile("%0 = CYCLES;" : "=d"(c));
    return c;
}

/* Built in and loaded side by side: a sweep through every band and the mix, 64 frames a block. */
static void loaded_equals_built_in(void)
{
    jim_modfile_info f;
    const jim_module *m = 0;
    for (uint32_t i = 0; i < chef_jmod_bytes; i++) {
        file[i] = chef_jmod[i];
    }
    CHECK(jim_modfile_check(file, chef_jmod_bytes, &f) == 0);
    CHECK(f.block_bytes <= sizeof block);
    CHECK(jim_modfile_link(file, &f, block, jim_exports, jim_export_count, &m) == 0);
    CHECK(m != 0 && m != &jim_engine_chef && m->state_size == jim_engine_chef.state_size);
    if (!m) {
        return;
    }
    const jim_module_config config = { .max_frames = 64 };
    m->init(state_a, &config);
    jim_engine_chef.init(state_b, &config);
    q31 la[64], ra[64], lb[64], rb[64];
    uint32_t ha = TEST_HASH_START, hb = TEST_HASH_START, ca = 0, cb = 0, x = 12345u;
    for (uint32_t blockno = 0; blockno < 400u; blockno++) {
        if (blockno % 50u == 0) {
            const jim_event e = { .type = JIM_EVENT_PARAM, .param = (uint8_t)(blockno / 50u),
                                  .value = (q15)(4000 + 3000 * (blockno / 50u)) };
            m->handle_event(state_a, &e);
            jim_engine_chef.handle_event(state_b, &e);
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
        jim_engine_chef.process(state_b, lb, rb, lb, rb, 64);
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
    CHECK(m->show(state_a, 0, text, sizeof text) == jim_engine_chef.show(state_b, 0, text, sizeof text));
}

static void refuses_an_unknown_import(void)
{
    jim_modfile_info f;
    const jim_module *m = 0;
    for (uint32_t i = 0; i < chef_jmod_bytes; i++) {
        file[i] = chef_jmod[i];
    }
    CHECK(jim_modfile_check(file, chef_jmod_bytes, &f) == 0);
    CHECK(jim_modfile_link(file, &f, block, jim_exports, 3u, &m) != 0); /* a table without its names */
    CHECK(m == 0);
}
#endif

int main(void)
{
    RUN(checks_and_refusals);
#if defined(__bfin__)
    RUN(loaded_equals_built_in);
    RUN(refuses_an_unknown_import);
#endif
    return test_summary();
}
