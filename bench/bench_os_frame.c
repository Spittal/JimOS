/*
 * A page's frame drawn the unit's way (docs/further-reading/plans/display.md; platform/op1/src/hal_op1.c), against the same frame
 * drawn once into a whole-screen canvas, the yardstick (E160). The unit's way: the scene written down once as a list
 * of its drawing calls (jim_list, jim/gfx.h; E164), one of two lists; a list word for word the one shown isn't played
 * (E199); otherwise its calls are indexed by strip, and a strip whose calls are the shown frame's, which were the
 * frame before it's, isn't played either (E201); the rest are played into the 20-row strip from the index (E389).
 * The panel's two frames, drawn into in turn, are modelled (not timed) and each checked against the scene drawn whole,
 * pixel for pixel. A line a page:
 *   os frame | PAGE | whole N | E201 strips kept N (strips kept A of B, frames not played C, a frame played D, of it
 *   indexed and compared E (indexed F), panel pixels differing 0)
 * Each row says what its page's record must read (the bar's crumbs, "synth / tone"; the reel's word) and whether it
 * moves: a page not reached fails the program, so a row can't go on measuring some other page.
 *
 * The pages are the core's test modules' (tests/modules: the kit's blocks, with and without a picture, still and
 * moving) and the core's own (a list): what is measured is the core's frame, the bar, the blocks and the strips, with
 * next to nothing of a module's own drawing in it, so no module's page can move these figures. What a module's own
 * screen costs is `jimos module bench` (E404).
 *
 * Simulator cycles are an instruction-level estimate with no cache, SDRAM or stall model (docs/architecture.md): the
 * whole-screen canvas would be in cached SDRAM on the unit, the strip is in L1.
 */
#include "jim/gfx.h"
#include "jim/hal.h"
#include "jim/input.h"
#include "jim/os.h"
#include "jim/platform/sim.h"
#include "jim/ui.h"
#include "modules.h" /* tests/modules */

#define W 320
#define H 160
#define STRIP 20
#define FRAMES 4u

static jim_rgb565 strip[W * STRIP] __attribute__((aligned(4)));
static jim_rgb565 screen[W * H] __attribute__((aligned(4)));
static int whole; /* 1: one canvas, the whole screen; 0: the unit's way */
static uint32_t frame_cycles, frames_drawn;
static uint16_t pair_words[2][32768];
static jim_list pair[2];
static int pair_at, pair_shown;
static jim_rgb565 panel[2][W * H];
static int panel_back;
static uint8_t strip_kept[H / STRIP];
static jim_list_bands pair_bands[2];
static uint32_t frames_same, strips_kept, panel_differ, index_cycles, make_cycles; /* the strips indexed and compared */
static uint32_t moved_cycles, moved_frames; /* the frames played (moving), alone */

static uint32_t draw_frame(void)
{
    const uint32_t f0 = jim_cycles();
    if (whole) {
        const jim_canvas c = { screen, W, H, W, 0, 0, 0 };
        jim_os_draw(&c);
        frame_cycles += jim_cycles() - f0;
        frames_drawn++;
        return 0;
    }
    jim_list *const now = &pair[pair_at], *const shown = &pair[pair_at ^ 1];
    const jim_canvas rec = jim_list_canvas(now, pair_words[pair_at], 32768u, W, H);
    jim_os_draw(&rec);
    int same = pair_shown && jim_list_same(now, shown);
    const uint32_t i0 = jim_cycles();
    if (!same) {
        jim_list_bands_make(now, &pair_bands[pair_at], STRIP, H / STRIP);
    }
    index_cycles += jim_cycles() - i0;
    make_cycles += jim_cycles() - i0;
    uint8_t kept_now[H / STRIP] = { 0 };
    int played_strips = 0;
    uint32_t untimed = 0;
    for (int s = 0; s < H / STRIP && !same; s++) {
        const uint32_t c0 = jim_cycles();
        kept_now[s] = (uint8_t)(pair_shown && jim_list_band_same(now, &pair_bands[pair_at], shown,
                                                                &pair_bands[pair_at ^ 1], s));
        index_cycles += jim_cycles() - c0;
        if (kept_now[s] && strip_kept[s]) {
            strips_kept++;
            continue;
        }
        played_strips++;
        const jim_canvas c = { strip, W, STRIP, W, 0, s * STRIP, 0 };
        jim_list_play_band(now, &pair_bands[pair_at], s, &c); /* E389: as the unit, from the index */
        const uint32_t t = jim_cycles(); /* not timed: the strip into the panel's frame */
        for (int i = 0; i < W * STRIP; i++) {
            panel[panel_back][s * STRIP * W + i] = strip[i];
        }
        untimed += jim_cycles() - t;
    }
    same |= !played_strips;
    frames_same += (uint32_t)same;
    if (!same) {
        pair_shown = !now->overflow;
        pair_at ^= 1;
        for (int s = 0; s < H / STRIP; s++) {
            strip_kept[s] = (uint8_t)(pair_shown && kept_now[s]);
        }
        const uint32_t t = jim_cycles(); /* not timed: the frame shown is the scene, pixel for pixel */
        const jim_canvas b = { screen, W, H, W, 0, 0, 0 };
        jim_os_draw(&b);
        for (int i = 0; i < W * H; i++) {
            panel_differ += panel[panel_back][i] != screen[i];
        }
        panel_back ^= 1;
        untimed += jim_cycles() - t;
    }
    const uint32_t d = jim_cycles() - f0 - untimed;
    frame_cycles += d;
    moved_cycles += same ? 0u : d;
    moved_frames += (uint32_t)!same;
    frames_drawn++;
    return 0;
}

/* ---- the HAL: what this program needs of it (the rest: tests/support/hal_none.c) ---- */

uint32_t jim_hal_present(void)
{
    return draw_frame();
}

uint32_t jim_hal_cycles(void)
{
    return jim_cycles(); /* as the unit: the CPU meters read the core's counter */
}

uint32_t jim_hal_cycles_hz(void)
{
    return 400000000u;
}

static void key(const char *name, int down)
{
    const jim_input e = { down ? JIM_INPUT_KEY_DOWN : JIM_INPUT_KEY_UP, (uint8_t)jim_key_from_name(name), 0 };
    jim_os_input(&e, 0);
}

static q31 l[128], r[128];

static void press(const char *name, uint32_t *now)
{
    key(name, 1);
    *now += 40u;
    jim_os_audio(l, r, 128);
    jim_os_tick(*now);
    key(name, 0);
    *now += 40u;
    jim_os_audio(l, r, 128);
    jim_os_tick(*now);
}

/* Time passing: audio blocks and the shell's ticks, 40 ms a step. */
static void run(uint32_t *now, unsigned steps)
{
    for (unsigned i = 0; i < steps; i++) {
        for (int b = 0; b < 14; b++) {
            jim_os_audio(l, r, 128);
        }
        *now += 40u;
        jim_os_tick(*now);
    }
}

static int failed;

/* 1 when the frame's record has `name` and its value starts with `value`. */
static int shows(const char *name, const char *value)
{
    const jim_ui_item *at = jim_ui_find(name);
    const char *a = at ? at->value : "";
    while (*value && *a == *value) {
        a++;
        value++;
    }
    if (*value) {
        jim_sim_puts("os frame: the page isn't the row's: ");
        jim_sim_puts(name);
        jim_sim_puts(" is \"");
        jim_sim_puts(at ? at->value : "(not there)");
        jim_sim_puts("\"\n");
    }
    return !*value;
}

/* FRAMES frames of what is on screen, each a full redraw, time moving between: whole, then the unit's way. The page
 * must be the row's: the bar's crumbs start with `crumbs`, and (if given) the record's `name` with `value`, read from
 * the frames drawn whole; a `moving` page must have a frame played. If not, the program says so and fails. */
static void page(const char *label, const char *crumbs, const char *name, const char *value, int moving,
                 uint32_t *now)
{
    whole = 1;
    frame_cycles = frames_drawn = 0;
    for (uint32_t f = 0; f < FRAMES; f++) {
        run(now, 1);
        jim_hal_present(); /* drawn, whether or not the shell thought it changed */
    }
    const uint32_t whole_cycles = frame_cycles / frames_drawn;
    if (!shows("bar.crumbs", crumbs) || (name && !shows(name, value))) {
        jim_sim_puts("os frame: \"");
        jim_sim_puts(label);
        jim_sim_puts("\" not measured\n");
        failed = 1;
        return;
    }
    whole = 0;
    pair_shown = 0;
    for (int f = 0; f < 3; f++) { /* not counted: the two frames before a strip can be kept */
        run(now, 1);
        jim_hal_present();
    }
    frames_same = strips_kept = panel_differ = index_cycles = make_cycles = 0;
    frame_cycles = frames_drawn = moved_cycles = moved_frames = 0;
    for (uint32_t f = 0; f < FRAMES; f++) {
        run(now, 1);
        jim_hal_present();
    }
    jim_sim_puts("os frame | ");
    jim_sim_puts(label);
    jim_sim_puts(" | whole ");
    jim_sim_put_u32(whole_cycles);
    jim_sim_puts(" | E201 strips kept ");
    jim_sim_put_u32(frame_cycles / frames_drawn);
    jim_sim_puts(" (strips kept ");
    jim_sim_put_u32(strips_kept);
    jim_sim_puts(" of ");
    jim_sim_put_u32(frames_drawn * (H / STRIP));
    jim_sim_puts(", frames not played ");
    jim_sim_put_u32(frames_same);
    jim_sim_puts(", a frame played ");
    jim_sim_put_u32(moved_frames ? moved_cycles / moved_frames : 0u);
    jim_sim_puts(", of it indexed and compared ");
    jim_sim_put_u32(moved_frames ? index_cycles / moved_frames : 0u);
    jim_sim_puts(" (indexed ");
    jim_sim_put_u32(moved_frames ? make_cycles / moved_frames : 0u);
    jim_sim_puts("), panel pixels differing ");
    jim_sim_put_u32(panel_differ);
    jim_sim_puts(")\n");
    if (panel_differ || (moving && !moved_frames)) {
        jim_sim_puts(panel_differ ? "os frame: the panel isn't the scene\n" : "os frame: nothing moved on a moving page\n");
        failed = 1;
    }
}

int main(void)
{
    static uint64_t fast[16384 / 8], slow[(8u << 20) / 8];
    jim_os_memory(fast, sizeof fast, slow, sizeof slow);
    jim_os_instrument_add(JIM_UNIT_SYNTH, &jim_test_tone);
    jim_os_instrument_add(JIM_UNIT_DRUM, &jim_test_hit);
    jim_os_catalogue_add(&jim_test_reel);
    jim_os_catalogue_add(&jim_test_gain); /* the only effect: the effects list's first */
    jim_os_set_source(JIM_UNIT_SYNTH, &jim_test_tone, 0, 0, 0, 0, 0);
    jim_os_put(JIM_UNIT_TAPE, 0, &jim_test_reel);
    jim_os_put(JIM_UNIT_MIXER, 0, &jim_test_desk);
    jim_os_set_source(JIM_UNIT_DRUM, &jim_test_hit, 0, 0, 0, 0, 0);
    jim_os_start(W, H, (jim_rect){ 0, 0, 317, 147 }, 0);
    uint32_t now = 0;
    run(&now, 8);
    press("synth", &now); /* the shell starts on the tape */
    page("blocks and a picture, at rest", "synth / tone", "tone.shape", "square", 0, &now);
    static const char *const keys[] = { "c4", "d4", "e4", "f4#", "g4", "a4", "b4", "c5" };
    for (unsigned k = 0; k < 8; k++) {
        key(keys[k], 1);
    }
    run(&now, 2);
    page("blocks and a picture, eight keys held", "synth / tone", 0, 0, 0, &now);
    for (unsigned k = 0; k < 8; k++) {
        key(keys[k], 0);
    }
    press("tape", &now);
    run(&now, 40);
    page("a multitrack's page, stopped", "multitrack / reel", "reel.state", "stopped", 0, &now);
    press("play", &now); /* the transport runs: the reel's mark moves */
    run(&now, 4);
    page("a multitrack's page, rolling (moving)", "multitrack / reel", "reel.state", "rolling", 1, &now);
    press("stop", &now);
    press("mixer", &now);
    page("blocks alone (a mixer's page)", "master / desk", 0, 0, 0, &now);
    press("drum", &now);
    key("c4", 1);
    key("e4", 1);
    run(&now, 1);
    page("blocks alone, two keys held (a drum's page)", "drum / hit", 0, 0, 0, &now);
    key("c4", 0);
    key("e4", 0);
    /* the core's own pages: the effects list with what can be added beside it, then an effect's page */
    press("synth", &now);
    key("shift", 1);
    press("t3", &now);
    key("shift", 0);
    page("a list (the effects list)", "synth / effects", 0, 0, 0, &now);
    press("enc4", &now); /* into the effects to add */
    press("enc4", &now); /* the gain */
    key("c4", 1);
    key("e4", 1);
    key("g4", 1);
    run(&now, 30);
    page("an effect's page, a chord held", "synth / 1/1 gain", 0, 0, 0, &now);
    return failed;
}
