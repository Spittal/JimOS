/*
 * The stack's screen (ADR 0015) in the Blackfin simulator, as the unit draws it: draw() written down as a list, then
 * played into 20-row strips of the 320 x 160 screen. Two pictures: every tower landed and still (the field at rest,
 * the most it draws), and a tower's blocks falling onto it. 23 modules installed, as the unit has today, with the
 * kinds and memory of the real ones (made up here: the bench links no engine but the stack).
 *
 * Simulator cycles are an instruction-level estimate with no cache, SDRAM or stall model (docs/architecture.md); on
 * the unit, drawing has run 4-5x these figures (E151).
 */
#include "jim/engines/stack.h"
#include "jim/gfx.h"
#include "jim/platform/sim.h"
#include "jim/ui.h"

#define W 320
#define H 160
#define STRIP 20
#define FRAMES 4u

static jim_rgb565 strip[W * STRIP] __attribute__((aligned(4)));
static uint16_t words[32768];
static uint64_t state[4096 / 8];

#define M(n, k, f, bytes)                                                                                          \
    { .abi_version = JIM_MODULE_ABI_VERSION, .kind = (k), .name = (n), .flags = (f), .state_size = (bytes) }
static const jim_module mods[] = {
    M("gears", JIM_MODULE_SYNTH, 0, 1500),     M("sine", JIM_MODULE_SYNTH, 0, 400),
    M("sampler", JIM_MODULE_SYNTH, 0, 2200),   M("belt", JIM_MODULE_SYNTH, 0, 3000),
    M("toad", JIM_MODULE_SYNTH, 0, 1532),      M("collage", JIM_MODULE_SYNTH, 0, 2600),
    M("fabric", JIM_MODULE_SYNTH, 0, 9000),    M("drumsynth", JIM_MODULE_SYNTH, JIM_FLAG_DRUM_ENV, 1800),
    M("drumsampler", JIM_MODULE_SYNTH, JIM_FLAG_DRUM_ENV, 2400), M("tape", JIM_MODULE_TAPE, 0, 6000),
    M("mixer", JIM_MODULE_MIXER, 0, 500),      M("recorder", JIM_MODULE_RECORDER, 0, 300),
    M("endless", JIM_MODULE_NOTE, 0, 900),     M("arp", JIM_MODULE_NOTE, 0, 300),
    M("drive", JIM_MODULE_EFFECT, 0, 100),     M("eq", JIM_MODULE_EFFECT, 0, 4000),
    M("delay", JIM_MODULE_EFFECT, 0, 200),     M("reverb", JIM_MODULE_EFFECT, 0, 1200),
    M("lfo", JIM_MODULE_MODULATOR, 0, 100),    M("library", JIM_MODULE_INPUT, 0, 700),
    M("tempo", JIM_MODULE_CLOCK, 0, 300),      M("safe area", JIM_MODULE_UTILITY, 0, 16),
    M("stack", JIM_MODULE_UTILITY, 0, 856),
};
#define COUNT (sizeof mods / sizeof mods[0])

static uint32_t frame(const jim_module *m, uint32_t *record, uint32_t *used)
{
    m->idle(state);
    const uint32_t t0 = jim_cycles();
    jim_list list;
    const jim_canvas rec = jim_list_canvas(&list, words, sizeof words / sizeof words[0], W, H);
    m->draw(state, &rec);
    const uint32_t t1 = jim_cycles();
    for (int y = 0; y < H; y += STRIP) {
        const jim_canvas c = { strip, W, STRIP, W, 0, y, 0 };
        jim_list_play(&list, &c);
    }
    *record += t1 - t0;
    *used = list.overflow ? 0xFFFFFFFFu : list.used;
    return jim_cycles() - t0;
}

static void report(const char *what, uint32_t total, uint32_t record, uint32_t used)
{
    jim_sim_puts("stack screen | ");
    jim_sim_puts(what);
    jim_sim_puts(" | cycles ");
    jim_sim_put_u32(total / FRAMES);
    jim_sim_puts(" | of it the list written ");
    jim_sim_put_u32(record / FRAMES);
    jim_sim_puts(" | list words ");
    jim_sim_put_u32(used);
    jim_sim_puts("\n");
}

int main(void)
{
    static const jim_module *installed[COUNT];
    for (unsigned i = 0; i < COUNT; i++) {
        installed[i] = &mods[i];
    }
    const jim_module *m = &jim_engine_stack;
    static jim_system_status status = { .os_version = "0.0.0", .abi = JIM_MODULE_ABI_VERSION };
    const jim_system_service system = { &status, "org.jimos.stack", 0, installed, COUNT, 0, 0 };
    const jim_module_config config = { .system = &system };
    uint32_t ms = 1000;
    jim_ui_set_time(ms);
    m->init(state, &config);
    const jim_event all = { .type = JIM_EVENT_TURN, .param = 0, .value = (q15)(COUNT + 1) };
    m->handle_event(state, &all);
    for (int f = 0; f < 200; f++) { /* 5 s: every block down, the camera settled */
        ms += 25;
        jim_ui_set_time(ms);
        m->idle(state);
    }
    uint32_t total = 0, record = 0, used = 0;
    for (uint32_t f = 0; f < FRAMES; f++) {
        ms += 24;
        jim_ui_set_time(ms);
        total += frame(m, &record, &used);
    }
    report("every tower, still", total, record, used);
    const jim_event back = { .type = JIM_EVENT_TURN, .param = 0, .value = -1 };
    const jim_event on = { .type = JIM_EVENT_TURN, .param = 0, .value = 1 };
    m->handle_event(state, &back);
    ms += 1000;
    jim_ui_set_time(ms);
    m->handle_event(state, &on); /* the last tower again: its blocks falling */
    total = record = 0;
    for (uint32_t f = 0; f < FRAMES; f++) {
        ms += 60;
        jim_ui_set_time(ms);
        total += frame(m, &record, &used);
    }
    report("a tower falling, the field turning", total, record, used);
    return 0;
}
