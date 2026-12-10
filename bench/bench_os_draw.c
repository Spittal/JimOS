/*
 * What drawing a screen costs, in the Blackfin simulator (E151): the shell's frame drawn as the unit draws it, in
 * strips of 20 rows of 320 (hal_op1.c's present_rows: jim_os_draw once a strip, each strip a canvas), so whatever a
 * scene does outside its strip's rows is paid once a strip. The unit measured 19-22 ms a frame on a moving screen
 * (E150); this says where. Run it with --profile-pc for the functions (docs/experiments E151).
 *
 * Simulator cycles are an instruction-level estimate with no cache, SDRAM or stall model (docs/architecture.md).
 */
#include "jim/engines/gears.h"
#include "jim/gfx.h"
#include "jim/hal.h"
#include "jim/input.h"
#include "jim/os.h"
#include "jim/platform/sim.h"

#define W 320
#define H 160
#define STRIP 20
#define FRAMES 4u

static jim_rgb565 strip[W * STRIP] __attribute__((aligned(4)));
static uint32_t strip_cycles[H / STRIP], frame_cycles, frames_drawn;

static uint32_t draw_frame(void)
{
    const uint32_t f0 = jim_cycles();
    for (int s = 0; s < H / STRIP; s++) {
        const jim_canvas c = { strip, W, STRIP, W, 0, s * STRIP, 0 };
        const uint32_t t0 = jim_cycles();
        jim_os_draw(&c);
        strip_cycles[s] += jim_cycles() - t0;
    }
    frame_cycles += jim_cycles() - f0;
    frames_drawn++;
    return 0;
}

/* ---- the HAL, as little as the core needs ---- */

uint32_t jim_hal_present(void)
{
    return draw_frame();
}

uint32_t jim_hal_refreshes(uint32_t *period_us)
{
    *period_us = 0; /* no refresh to lock to (E179): the core's own frame clock */
    return 0;
}

uint32_t jim_hal_cycles(void)
{
    return jim_cycles(); /* as the unit: the CPU meters read the core's counter */
}

uint32_t jim_hal_cycles_hz(void)
{
    return 400000000u;
}

void jim_hal_clear(void *p, uint32_t bytes)
{
    uint8_t *b = p;
    for (uint32_t i = 0; i < bytes; i++) {
        b[i] = 0;
    }
}

int jim_hal_sound_in_select(jim_sound_in source)
{
    (void)source;
    return -1;
}

int jim_hal_usb_out(jim_usb_out what)
{
    (void)what;
    return -1;
}

int jim_hal_battery_low(void)
{
    return 0;
}

/* M7: no accelerometer here */
int jim_hal_radio_tune(uint16_t freq)
{
    (void)freq;
    return -1;
}

int jim_hal_radio_seek(int up)
{
    (void)up;
    return -1;
}

int jim_hal_usb_power(void)
{
    return -1;
}

int jim_hal_clock_set(const jim_hal_datetime *to)
{
    (void)to;
    return JIM_CLOCK_SET_FAILED;
}

int jim_hal_clock(jim_hal_datetime *out)
{
    (void)out;
    return -1;
}

int jim_hal_volume(void)
{
    return -1;
}

int jim_hal_radio_status(uint16_t *freq, uint8_t *rssi, uint8_t *snr, uint8_t *busy)
{
    (void)freq;
    (void)rssi;
    (void)snr;
    (void)busy;
    return -1;
}

int jim_hal_motion(int16_t mg[3])
{
    (void)mg;
    return -1;
}

int jim_hal_jacks(void)
{
    return -1;
}

int jim_hal_speaker(int on)
{
    (void)on;
    return -1;
}

int jim_hal_battery_charging(void)
{
    return -1;
}

int jim_hal_battery_percent(void)
{
    return -1;
}

void jim_hal_log(jim_log_level level, const char *module, const char *text)
{
    (void)level;
    (void)module;
    (void)text; /* quiet: the figures are the output */
}


int jim_hal_input_gain(int32_t half_db)
{
    return half_db;
}

static void key(const char *name, int down)
{
    const jim_input e = { down ? JIM_INPUT_KEY_DOWN : JIM_INPUT_KEY_UP, (uint8_t)jim_key_from_name(name), 0 };
    jim_os_input(&e, 0);
}

static void report(const char *label)
{
    jim_sim_puts("os draw | ");
    jim_sim_puts(label);
    jim_sim_puts(" | frame mean cycles ");
    jim_sim_put_u32(frames_drawn ? frame_cycles / frames_drawn : 0u);
    jim_sim_puts(" | us at 400 MHz ");
    jim_sim_put_u32(frames_drawn ? frame_cycles / frames_drawn / 400u : 0u);
    jim_sim_puts(" | strips");
    for (int s = 0; s < H / STRIP; s++) {
        jim_sim_puts(" ");
        jim_sim_put_u32(frames_drawn ? strip_cycles[s] / frames_drawn : 0u);
        strip_cycles[s] = 0;
    }
    jim_sim_puts("\n");
    frame_cycles = frames_drawn = 0;
}

/* FRAMES frames of whatever is on screen, the clock moving a frame each. */
static void frames(uint32_t *now)
{
    frame_cycles = frames_drawn = 0;
    for (uint32_t f = 0; f < FRAMES; f++) {
        *now += 40u;
        jim_os_tick(*now);
        if (!frames_drawn) { /* nothing moved: draw anyway, as a full redraw */
            jim_hal_present();
        }
    }
}

int main(void)
{
    static uint64_t fast[16384 / 8], slow[(4u << 20) / 8];
    jim_os_memory(fast, sizeof fast, slow, sizeof slow);
    jim_os_instrument_add(JIM_UNIT_SYNTH, &jim_engine_gears);
    jim_os_set_source(JIM_UNIT_SYNTH, &jim_engine_gears, 0, 0, 0, 0, 0);
    jim_os_start(W, H, (jim_rect){ 0, 0, 317, 147 }, 0);
    uint32_t now = 0;
    static q31 l[128], r[128];
    for (int i = 0; i < 8; i++) {
        jim_os_audio(l, r, 128);
        now += 40u;
        jim_os_tick(now);
    }
    frames(&now);
    report("synth page, at rest");
    static const char *const keys[] = { "c4", "d4", "e4", "f4#", "g4", "a4", "b4", "c5" };
    for (unsigned k = 0; k < 8; k++) {
        key(keys[k], 1);
    }
    jim_os_audio(l, r, 128);
    frames(&now);
    report("synth page, eight keys held");
    return 0;
}
