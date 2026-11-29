/*
 * Display prototype benchmark (experiment E10; not a module yet).
 *
 * What does drawing an OP-1 screen cost the CPU? This measures the kernels a
 * tile-based UI renderer would use, drawing into a 32x32 RGB565 tile (2 KB:
 * fits L1, where the simulator's flat-memory timing is realistic) that would
 * then be sent to the frame buffer or the panel by DMA:
 *   fill     solid rectangle
 *   blend    an 8-bit coverage mask blended in one colour (anti-aliased
 *            glyphs, icons, rasterised shapes)
 *   line     anti-aliased line (Xiaolin Wu), cost per pixel touched
 *   copy     tile to frame buffer by the CPU (what DMA would replace)
 * Each prints cycles per pixel; a frame model at the end combines them.
 * Simulator cycles: instruction-level estimate, no SDRAM, cache or DMA
 * contention (docs/architecture.md).
 */
#include <stddef.h>
#include <stdint.h>

#include "jim/platform/sim.h"

#define TILE 32
#define PANEL_W 320
#define PANEL_H 160

typedef uint16_t rgb565;

static rgb565 tile[TILE * TILE] __attribute__((aligned(4)));
static rgb565 frame[PANEL_W * PANEL_H] __attribute__((aligned(4)));
static uint8_t mask[TILE * TILE];

/* ---- Kernels. ---- */

static void fill(rgb565 *dst, int stride, int w, int h, rgb565 colour)
{
    uint32_t pair = colour | ((uint32_t)colour << 16);
    for (int y = 0; y < h; y++) {
        uint32_t *row = (uint32_t *)(dst + y * stride); /* even x, even w */
        for (int x = 0; x < w / 2; x++) {
            row[x] = pair;
        }
    }
}

/*
 * dst = dst + (colour - dst) * coverage, per channel, with coverage 0..255
 * reduced to 0..32. RGB565 is spread to 0x07E0F81F so the three channels
 * have room to multiply in one 32-bit operation (the classic trick).
 */
static inline rgb565 blend_pixel(rgb565 bg, uint32_t fg_spread, uint32_t alpha32)
{
    uint32_t b = (bg | ((uint32_t)bg << 16)) & 0x07E0F81Fu;
    uint32_t mixed = (b + (((fg_spread - b) * alpha32) >> 5)) & 0x07E0F81Fu;
    return (rgb565)(mixed | (mixed >> 16));
}

static void blend(rgb565 *dst, int stride, const uint8_t *coverage, int w, int h, rgb565 colour)
{
    uint32_t fg = (colour | ((uint32_t)colour << 16)) & 0x07E0F81Fu;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            uint32_t a = (coverage[y * w + x] + 4u) >> 3; /* 0..32 */
            dst[y * stride + x] = blend_pixel(dst[y * stride + x], fg, a);
        }
    }
}

/* Wu's line, x-major, fixed point 16.16, clipped to the tile. Returns pixels touched. */
static int line(rgb565 *dst, int stride, int x0, int y0_16, int x1, int y1_16, rgb565 colour)
{
    uint32_t fg = (colour | ((uint32_t)colour << 16)) & 0x07E0F81Fu;
    int32_t slope = (y1_16 - y0_16) / (x1 - x0 > 0 ? x1 - x0 : 1);
    int32_t y = y0_16;
    int touched = 0;
    for (int x = x0; x <= x1; x++) {
        int row = y >> 16;
        uint32_t frac = ((uint32_t)y >> 11) & 31u; /* 0..31 */
        if (row >= 0 && row + 1 < TILE) {
            rgb565 *p = dst + row * stride + x;
            p[0] = blend_pixel(p[0], fg, 32u - frac);
            p[stride] = blend_pixel(p[stride], fg, frac);
            touched += 2;
        }
        y += slope;
    }
    return touched;
}

static void copy_tile(rgb565 *dst, int stride, const rgb565 *src)
{
    for (int y = 0; y < TILE; y++) {
        const uint32_t *s = (const uint32_t *)(src + y * TILE);
        uint32_t *d = (uint32_t *)(dst + y * stride);
        for (int x = 0; x < TILE / 2; x++) {
            d[x] = s[x];
        }
    }
}

/* ---- Measurement. ---- */

/* Stops the compiler treating repeated passes as dead stores. */
#define BARRIER() __asm__ volatile("" ::: "memory")

static void put_cycles_per_pixel(const char *label, uint32_t cycles, uint32_t pixels)
{
    uint32_t hundredths = (cycles * 100u + pixels - 1u) / pixels;
    jim_sim_puts(label);
    jim_sim_put_u32(hundredths / 100u);
    jim_sim_puts(".");
    jim_sim_put_u32((hundredths / 10u) % 10u);
    jim_sim_put_u32(hundredths % 10u);
    jim_sim_puts(" cycles/pixel\n");
}

static int failures;

static void expect(int ok, const char *what)
{
    if (!ok) {
        jim_sim_puts("FAIL ");
        jim_sim_puts(what);
        jim_sim_puts("\n");
        failures++;
    }
}

int main(void)
{
    jim_sim_puts("display kernels, 32x32 RGB565 tile (simulator estimate)\n");

    /* A disc as coverage: something like a rasterised dial or glyph. */
    for (int y = 0; y < TILE; y++) {
        for (int x = 0; x < TILE; x++) {
            int dx = 2 * x - 31, dy = 2 * y - 31;
            int d = dx * dx + dy * dy;
            mask[y * TILE + x] = d < 784 ? 255 : d < 1024 ? (uint8_t)((1024 - d) * 255 / 240) : 0;
        }
    }

    uint32_t start = jim_cycles();
    for (int i = 0; i < 16; i++) {
        fill(tile, TILE, TILE, TILE, (rgb565)(0x1082u * (unsigned)i));
        BARRIER();
    }
    uint32_t fill_cycles = (jim_cycles() - start) / 16;
    expect(tile[5 * TILE + 7] == (rgb565)(0x1082u * 15u), "fill colour");

    fill(tile, TILE, TILE, TILE, 0x0000);
    start = jim_cycles();
    for (int i = 0; i < 16; i++) {
        blend(tile, TILE, mask, TILE, TILE, 0xFFFF);
        BARRIER();
    }
    uint32_t blend_cycles = (jim_cycles() - start) / 16;
    expect(tile[16 * TILE + 16] == 0xFFFF, "blend full coverage");
    expect(tile[0] == 0x0000, "blend zero coverage");
    /* Half coverage of white over black: each channel halves, rounding down. */
    fill(tile, TILE, TILE, TILE, 0x0000);
    static const uint8_t half = 128;
    blend(tile, TILE, &half, 1, 1, 0xFFFF);
    expect(tile[0] == (rgb565)((15u << 11) | (31u << 5) | 15u), "blend half coverage");

    fill(tile, TILE, TILE, TILE, 0x0000);
    int touched = 0;
    start = jim_cycles();
    for (int i = 0; i < 16; i++) {
        touched = line(tile, TILE, 0, (2 << 16) + i * 4096, 31, (27 << 16) + i * 2048, 0xF800);
        BARRIER();
    }
    uint32_t line_cycles = (jim_cycles() - start) / 16;

    start = jim_cycles();
    for (int ty = 0; ty < PANEL_H / TILE; ty++) {
        for (int tx = 0; tx < PANEL_W / TILE; tx++) {
            copy_tile(frame + ty * TILE * PANEL_W + tx * TILE, PANEL_W, tile);
            BARRIER();
        }
    }
    uint32_t copy_cycles = jim_cycles() - start;

    put_cycles_per_pixel("  fill:  ", fill_cycles, TILE * TILE);
    put_cycles_per_pixel("  blend: ", blend_cycles, TILE * TILE);
    put_cycles_per_pixel("  line:  ", line_cycles, (uint32_t)touched);
    put_cycles_per_pixel("  copy:  ", copy_cycles, PANEL_W * PANEL_H);

    /*
     * Frame model, 320x160 = 51,200 pixels, every pixel redrawn (worst case:
     * a full-screen animation; most frames change far less):
     *   background fill over all pixels, 40% of pixels blended once
     *   (dials, glyphs, icons), a 320-point anti-aliased waveform (two
     *   pixels per column), and the tiles copied out by the CPU.
     */
    uint32_t pixels = PANEL_W * PANEL_H;
    uint32_t frame_cycles = fill_cycles * (pixels / (TILE * TILE))
                            + blend_cycles * (pixels * 2 / 5) / (TILE * TILE)
                            + line_cycles * (2 * PANEL_W) / (uint32_t)touched
                            + copy_cycles;
    jim_sim_puts("  full redraw model: ");
    jim_sim_put_u32(frame_cycles);
    jim_sim_puts(" cycles/frame; at 30 fps ");
    jim_sim_put_u32((uint32_t)((uint64_t)frame_cycles * 30u * 1000u / 400000000u));
    jim_sim_puts(" per mille of the CPU, at 60 fps ");
    jim_sim_put_u32((uint32_t)((uint64_t)frame_cycles * 60u * 1000u / 400000000u));
    jim_sim_puts("\n");
    return failures;
}
