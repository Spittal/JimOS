/*
 * A frame drawn the unit's way, in 8 strips of 20 rows (hal_op1.c: jim_os_draw once a strip), against the same frame
 * drawn once into a whole-screen canvas (docs/plans/display.md, E160): what the strips' repeated walks of the scene
 * cost, a page at a time. The pages: Gears (its art already drawn once in idle()), the drum synth's, the mixer's, the
 * tape with a take, stopped and rolling. bench_os_draw.c is the strips alone, with the profile. Third (E164): the
 * scene drawn once into a list of its drawing calls (jim_list, jim/gfx.h), the list played into the 8 strips; the
 * list played whole is checked against the scene drawn whole, pixel for pixel.
 *
 * Simulator cycles are an instruction-level estimate with no cache, SDRAM or stall model (docs/architecture.md): the
 * whole-screen canvas would be in cached SDRAM on the unit, the strip is in L1.
 */
#include "jim/engines/drumsynth.h"
#include "jim/engines/fwfft.h"
#include "jim/engines/gears.h"
#include "jim/engines/mixer.h"
#include "jim/engines/tape.h"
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
static jim_rgb565 screen[W * H] __attribute__((aligned(4)));
static jim_rgb565 played[W * H] __attribute__((aligned(4)));
static uint16_t words[32768];
static jim_list list;
static uint32_t frame_cycles, frames_drawn, write_cycles, words_max, calls_max, differ;
/* 1: one canvas, the whole screen; 2: written down once, the list played into 8 strips; 3: as 2, the unit's way since
 * E199: two lists, and a list word for word the last one played isn't played again */
static int whole;
static uint16_t pair_words[2][32768];
static jim_list pair[2];
static int pair_at, pair_shown;
static uint32_t frames_same;

static uint32_t draw_frame(void)
{
    const uint32_t f0 = jim_cycles();
    if (whole == 3) {
        const jim_canvas rec = jim_list_canvas(&pair[pair_at], pair_words[pair_at], 32768u, W, H);
        jim_os_draw(&rec);
        const int same = pair_shown && jim_list_same(&pair[pair_at], &pair[pair_at ^ 1]);
        write_cycles += jim_cycles() - f0;
        frames_same += (uint32_t)same;
        if (!same) {
            for (int s = 0; s < H / STRIP; s++) {
                const jim_canvas c = { strip, W, STRIP, W, 0, s * STRIP, 0 };
                jim_list_play(&pair[pair_at], &c);
            }
            pair_shown = !pair[pair_at].overflow;
            pair_at ^= 1;
        }
        frame_cycles += jim_cycles() - f0;
        frames_drawn++;
        return 0;
    }
    if (whole == 1) {
        const jim_canvas c = { screen, W, H, W, 0, 0, 0 };
        jim_os_draw(&c);
    } else if (whole == 2) {
        const jim_canvas rec = jim_list_canvas(&list, words, sizeof words / sizeof words[0], W, H);
        jim_os_draw(&rec);
        write_cycles += jim_cycles() - f0;
        for (int s = 0; s < H / STRIP; s++) {
            const jim_canvas c = { strip, W, STRIP, W, 0, s * STRIP, 0 };
            jim_list_play(&list, &c);
        }
        const uint32_t f1 = jim_cycles();
        /* not timed: the list played whole is the frame drawn whole, pixel for pixel */
        const jim_canvas a = { played, W, H, W, 0, 0, 0 }, b = { screen, W, H, W, 0, 0, 0 };
        jim_list_play(&list, &a);
        jim_os_draw(&b);
        for (int i = 0; i < W * H; i++) {
            differ += played[i] != screen[i];
        }
        differ += (uint32_t)list.overflow;
        words_max = list.used > words_max ? list.used : words_max;
        calls_max = list.calls > calls_max ? list.calls : calls_max;
        frame_cycles += f1 - f0;
        frames_drawn++;
        return 0;
    } else {
        for (int s = 0; s < H / STRIP; s++) {
            const jim_canvas c = { strip, W, STRIP, W, 0, s * STRIP, 0 };
            jim_os_draw(&c);
        }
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

/* FRAMES frames of what is on screen, each a full redraw, time moving between: in strips, then whole. */
static void page(const char *label, uint32_t *now)
{
    uint32_t cycles[4], list_written = 0;
    words_max = calls_max = differ = frames_same = 0;
    pair_shown = 0;
    for (whole = 0; whole < 4; whole++) {
        if (whole == 3) { /* the list's figures, before the two lists' */
            list_written = write_cycles / frames_drawn;
        }
        frame_cycles = frames_drawn = write_cycles = 0;
        for (uint32_t f = 0; f < FRAMES; f++) {
            run(now, 1);
            jim_hal_present(); /* drawn, whether or not the shell thought it changed */
        }
        cycles[whole] = frame_cycles / frames_drawn;
    }
    whole = 0;
    jim_sim_puts("os frame | ");
    jim_sim_puts(label);
    jim_sim_puts(" | 8 strips ");
    jim_sim_put_u32(cycles[0]);
    jim_sim_puts(" | whole ");
    jim_sim_put_u32(cycles[1]);
    jim_sim_puts(" | list ");
    jim_sim_put_u32(cycles[2]);
    jim_sim_puts(" (written ");
    jim_sim_put_u32(list_written);
    jim_sim_puts(", calls ");
    jim_sim_put_u32(calls_max);
    jim_sim_puts(", bytes ");
    jim_sim_put_u32(words_max * 2u);
    jim_sim_puts(", pixels differing ");
    jim_sim_put_u32(differ);
    jim_sim_puts(") | list over strips, per cent ");
    jim_sim_put_u32(cycles[0] ? cycles[2] / (cycles[0] / 100u) : 0u);
    jim_sim_puts(" | E199 two lists ");
    jim_sim_put_u32(cycles[3]);
    jim_sim_puts(" (written and compared ");
    jim_sim_put_u32(write_cycles / frames_drawn);
    jim_sim_puts(", not played ");
    jim_sim_put_u32(frames_same);
    jim_sim_puts(" of ");
    jim_sim_put_u32(frames_drawn);
    jim_sim_puts(")\n");
}

int main(void)
{
    static uint64_t fast[16384 / 8], slow[(8u << 20) / 8];
    jim_os_memory(fast, sizeof fast, slow, sizeof slow);
    jim_os_instrument_add(JIM_UNIT_SYNTH, &jim_engine_gears);
    jim_os_instrument_add(JIM_UNIT_DRUM, &jim_engine_drumsynth);
    jim_os_catalogue_add(&jim_engine_tape);
    jim_os_catalogue_add(&jim_engine_fwfft); /* the only effect: the effects list's first */
    jim_os_set_source(JIM_UNIT_SYNTH, &jim_engine_gears, 0, 0, 0, 0, 0);
    jim_os_put(JIM_UNIT_TAPE, 0, &jim_engine_tape);
    jim_os_put(JIM_UNIT_MIXER, 0, &jim_engine_mixer);
    jim_os_set_source(JIM_UNIT_DRUM, &jim_engine_drumsynth, 0, 0, 0, 0, 0);
    jim_os_start(W, H, (jim_rect){ 0, 0, 317, 147 }, 0);
    uint32_t now = 0;
    run(&now, 8);
    page("gears, at rest", &now);
    static const char *const keys[] = { "c4", "d4", "e4", "f4#", "g4", "a4", "b4", "c5" };
    for (unsigned k = 0; k < 8; k++) {
        key(keys[k], 1);
    }
    run(&now, 2);
    page("gears, eight keys held (turning)", &now);
    /* a take on the tape: record + play with the keys held, two seconds, stop, back to the start */
    press("tape", &now);
    key("rec", 1);
    press("play", &now);
    key("rec", 0);
    run(&now, 50);
    press("stop", &now);
    for (unsigned k = 0; k < 8; k++) {
        key(keys[k], 0);
    }
    run(&now, 40);
    page("tape, a take, stopped", &now);
    key("stop", 1);
    press("left", &now);
    key("stop", 0);
    press("play", &now);
    page("tape, rolling", &now);
    press("stop", &now);
    run(&now, 40);
    press("mixer", &now);
    page("mixer", &now);
    press("drum", &now);
    key("c4", 1);
    key("e4", 1);
    run(&now, 1);
    page("drum synth, two keys held", &now);
    key("c4", 0);
    key("e4", 0);
    /* FWFFT on the synth, its page (tests/ui/fwfft.jss): a chord's spectrum moving back */
    press("synth", &now);
    key("shift", 1);
    press("t3", &now);
    key("shift", 0);
    press("enc4", &now); /* into the effects to add */
    press("enc4", &now); /* FWFFT */
    key("c4", 1);
    key("e4", 1);
    key("g4", 1);
    run(&now, 30);
    page("fwfft, a chord (moving)", &now);
    return 0;
}
