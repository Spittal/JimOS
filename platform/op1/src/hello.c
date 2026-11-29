/*
 * jimos-emu-hello: the first JimOS image (experiment E14). EMULATOR ONLY
 * until the emulator gate exists (SAFETY.md S5): never flash it.
 *
 * Powers up and initialises the panel as TE-BOOT does (op1_panel.h, M2.1);
 * if the panel script stopped, sends no frame and stops. Otherwise draws
 * colour bars and "JIMOS" at the panel's size, shows them, then renders the
 * sub engine's chords scenario through the runner and shows the output hash
 * (it must equal tests/test_engine_sub.c's GOLDEN_CHORDS) and the cycles it
 * took per 32-frame block.
 */
#include <stddef.h>
#include <stdint.h>

#include "jim/engines/sub.h"
#include "jim/platform/op1_display.h"
#include "jim/platform/op1_panel.h"
#include "jim/runtime/runner.h"
#include "jim/scenarios.h"

#define BLOCK 32u

static jim_rgb565 frame[JIM_OP1_DISPLAY_MAX_PIXELS] __attribute__((section(".sdram"), aligned(32)));
static jim_op1_screen screen;
static uint64_t state[2048 / 8];

/* 5x7 glyphs, one byte per row, bit 4 the leftmost column. */
static const struct { char c; uint8_t rows[7]; } font[] = {
    { '0', { 0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E } }, { '1', { 0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E } },
    { '2', { 0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F } }, { '3', { 0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E } },
    { '4', { 0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02 } }, { '5', { 0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E } },
    { '6', { 0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E } }, { '7', { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08 } },
    { '8', { 0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E } }, { '9', { 0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C } },
    { 'A', { 0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11 } }, { 'B', { 0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E } },
    { 'C', { 0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E } }, { 'D', { 0x1C, 0x12, 0x11, 0x11, 0x11, 0x12, 0x1C } },
    { 'E', { 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F } }, { 'F', { 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10 } },
    { 'J', { 0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C } }, { 'I', { 0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E } },
    { 'M', { 0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11 } }, { 'O', { 0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E } },
    { 'S', { 0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E } }, { 'X', { 0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11 } },
};

static void fill(int x0, int y0, int x1, int y1, jim_rgb565 colour)
{
    for (int x = x0; x < x1; x++) {
        for (int y = y0; y < y1; y++) {
            *jim_op1_display_pixel(frame, screen, x, y) = colour;
        }
    }
}

static void text(int x, int y, int scale, const char *s, jim_rgb565 colour)
{
    for (; *s; s++, x += 6 * scale) {
        for (size_t g = 0; g < sizeof font / sizeof font[0]; g++) {
            if (font[g].c != *s) {
                continue;
            }
            for (int row = 0; row < 7; row++) {
                for (int col = 0; col < 5; col++) {
                    if (font[g].rows[row] & (0x10 >> col)) {
                        fill(x + col * scale, y + row * scale, x + (col + 1) * scale, y + (row + 1) * scale, colour);
                    }
                }
            }
        }
    }
}

static void hex(char *out, uint32_t value)
{
    for (int i = 7; i >= 0; i--, value >>= 4) {
        out[i] = "0123456789ABCDEF"[value & 15u];
    }
    out[8] = 0;
}

static void decimal(char *out, uint32_t value)
{
    char digits[11];
    int n = 0;
    do {
        digits[n++] = (char)('0' + value % 10u);
        value /= 10u;
    } while (value);
    for (int i = 0; i < n; i++) {
        out[i] = digits[n - 1 - i];
    }
    out[n] = 0;
}

static inline uint32_t cycles(void)
{
    uint32_t value;
    __asm__ volatile("%0 = CYCLES;" : "=d"(value));
    return value;
}

int main(void)
{
    static const jim_rgb565 bars[8] = { 0xFFFF, 0xFFE0, 0x07FF, 0x07E0, 0xF81F, 0xF800, 0x001F, 0x0000 };
    static jim_op1_panel_result panel;
    if (jim_op1_panel_init(&panel) != 0) {
        return 2; /* the panel is not set up: no frame may be sent to it (SAFETY.md S8) */
    }
    screen = jim_op1_display_screen(panel.script);
    const int W = screen.width, H = screen.height;
    const int row2 = H * 2 / 5, row3 = H * 14 / 25, bars_top = H * 3 / 4;
    if (W == 0) {
        return 2;
    }
    fill(0, 0, W, H, 0x0000);
    for (int i = 0; i < 8; i++) {
        fill(i * W / 8, bars_top, (i + 1) * W / 8, H, bars[i]);
    }
    fill(0, 0, W, 2, 0xFFFF);
    fill(0, 0, 2, bars_top, 0xFFFF);
    fill(W - 2, 0, W, bars_top, 0xFFFF);
    text(20, 16, 6, "JIMOS", 0xFFFF);
    text(W - 20 - 6 * 3, 16, 3, panel.script == 'A' ? "A" : "D", 0x07FF); /* the panel script played */
    jim_op1_display_show(frame, screen);

    /* The sub engine, the same render as tests/test_engine_sub.c's golden. */
    jim_runner runner;
    const jim_scenario *scenario = &jim_scenario_chords;
    if (jim_runner_init(&runner, &jim_engine_sub, state, sizeof state, BLOCK, scenario->events,
                        scenario->event_count) != JIM_RUNNER_OK) {
        text(20, row2, 3, "E", 0xF800);
        jim_op1_display_show(frame, screen);
        return 1;
    }
    q31 left[BLOCK], right[BLOCK];
    uint32_t hash = 2166136261u, blocks = 0, spent = 0;
    for (uint32_t done = 0; done < scenario->frames; done += BLOCK, blocks++) {
        uint32_t frames = scenario->frames - done < BLOCK ? scenario->frames - done : BLOCK;
        uint32_t start = cycles();
        jim_runner_render(&runner, left, right, frames);
        spent += cycles() - start;
        for (uint32_t n = 0; n < frames; n++) {
            uint32_t samples[2] = { (uint32_t)left[n], (uint32_t)right[n] };
            for (int c = 0; c < 2; c++) {
                for (int byte = 0; byte < 4; byte++) {
                    hash ^= (samples[c] >> (8 * byte)) & 0xFFu;
                    hash *= 16777619u;
                }
            }
        }
    }
    char line[12];
    hex(line, hash);
    text(20, row2, 3, line, hash == 0x327F3EA7u ? 0x07E0 : 0xF800); /* green: the golden hash */
    decimal(line, spent / blocks);
    text(20, row3, 3, line, 0x07FF);
    jim_op1_display_show(frame, screen);
    return 0;
}
