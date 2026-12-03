/*
 * jimos-emu-nandstore (M6 stage 3, E114): the RAM store's snapshots on the NAND, proved in op1emu, never on a unit.
 * A line a check, green when it holds:
 *   EMPTY   a fresh region loads nothing (1);
 *   SAVE    two files written, the store quiet: a snapshot saved (sequence 1);
 *   LOAD    the RAM store emptied and loaded from the NAND: both files back, byte for byte;
 *   OTHER   a third file: the next snapshot (2) goes to the other area; loading it brings all three;
 *   CUT     a fourth file, its save stopped half way (as a power cut would): loading brings snapshot 2 (three
 *           files, not the fourth).
 * scripts/emu-nand-write.sh runs it (the NAND diffed: nothing outside blocks 80-131; then TE-BOOT installs over it).
 */
#include "bch.h"
#include "jim/hal.h"
#include "jim/platform/op1_clocks.h"
#include "jim/platform/op1_display.h"
#include "jim/platform/op1_panel.h"
#include "jim/platform/op1_usb.h"
#include "nand_read.h"
#include "nand_store.h"
#include "screen_text.h"
#include "store_ram.h"

static jim_rgb565 frame[JIM_OP1_DISPLAY_MAX_PIXELS] __attribute__((section(".sdram"), aligned(32)));
static uint8_t memory[512u * 1024u] __attribute__((section(".sdram"), aligned(32)));
static uint8_t big[200u * 1024u] __attribute__((section(".sdram")));
static uint8_t back[200u * 1024u] __attribute__((section(".sdram")));
static uint32_t now;

void jim_hal_log(jim_log_level level, const char *module, const char *text)
{
    (void)level, (void)module, (void)text;
}

void jim_hal_clear(void *p, uint32_t bytes)
{
    uint8_t *b = p;
    for (uint32_t i = 0; i < bytes; i++) {
        b[i] = 0;
    }
}

static void line(const jim_op1_canvas *c, int y, const char *name, int ok)
{
    char text[24];
    jim_str_copy(text, sizeof text, name);
    jim_str_append(text, sizeof text, ok ? " OK" : " FAIL");
    jim_op1_text(c, 8, y, 2, text, ok ? JIM_GREEN : JIM_RED);
}

/* Ticks until the store is saved (or `steps` ticks, 0: no limit), the clock moving 50 ms a tick. */
static void run(unsigned steps)
{
    for (unsigned i = 0; i < 20000u && (!steps || i < steps); i++) {
        now += 50u;
        jim_op1_nand_store_tick(now);
        if (!steps && !jim_op1_nand_store_saving() && i > 60u) {
            break;
        }
    }
}

static int has(const char *path, const uint8_t *want, uint32_t n)
{
    if (jim_hal_store_read(path, 0, back, sizeof back) != (int32_t)n) {
        return 0;
    }
    int same = 1;
    for (uint32_t i = 0; i < n; i++) {
        same &= back[i] == want[i];
    }
    return same;
}

static void reload(void)
{
    jim_op1_store_init(memory, sizeof memory);
    jim_op1_nand_store_load();
}

int main(void)
{
    static jim_op1_clocks clocks;
    jim_op1_clocks_as_te_boot(&clocks);
    static jim_op1_panel_result panel;
    if (jim_op1_panel_init(&panel, 0, frame) != 0) {
        return 2;
    }
    const jim_op1_canvas c = { frame, jim_op1_display_screen(panel.script) };
    if (c.screen.width == 0) {
        return 2;
    }
    jim_op1_fill(&c, 0, 0, c.screen.width, c.screen.height, JIM_BLACK);
    jim_bch_init();
    jim_nand_reset();
    for (uint32_t i = 0; i < sizeof big; i++) {
        big[i] = (uint8_t)(i * 31u + (i >> 9));
    }
    static const uint8_t small[] = "a preset, say";

    jim_op1_store_init(memory, sizeof memory);
    line(&c, 4, "EMPTY", jim_op1_nand_store_load() == 1);

    jim_hal_store_write("sounds/synth/a.jsnd", small, sizeof small, 0, 0);
    jim_hal_store_write("samples/b.wav", big, sizeof big, 0, 0); /* 200 KiB: two blocks' worth of pages */
    run(0);
    line(&c, 22, "SAVE", jim_op1_nand_store_sequence() == 1u);

    reload();
    line(&c, 40, "LOAD", has("sounds/synth/a.jsnd", small, sizeof small) && has("samples/b.wav", big, sizeof big));

    jim_hal_store_write("settings/x", small, 4, 0, 0);
    run(0);
    reload();
    line(&c, 58, "OTHER", jim_op1_nand_store_sequence() == 2u && has("settings/x", small, 4) &&
                              has("samples/b.wav", big, sizeof big));

    jim_hal_store_write("settings/y", small, 5, 0, 0);
    run(60u); /* quiet for 2 s, then a few steps of the save: erased, some pages, no header */
    const int was_saving = jim_op1_nand_store_saving();
    reload();
    line(&c, 76, "CUT", was_saving && jim_op1_nand_store_sequence() == 2u && has("settings/x", small, 4) &&
                            jim_hal_store_read("settings/y", 0, back, 8) < 0);

    jim_op1_display_show(frame, c.screen);
    jim_op1_usb_start();
    for (;;) {
        jim_op1_usb_service();
        if (panel.script == 'S') {
            jim_op1_panel_video_service();
        }
    }
}
