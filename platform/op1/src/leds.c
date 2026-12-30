/* The LED strip (leds.h, E85). */
#include "leds.h"

#include "jim/hal.h"
#include "jim/platform/op1_twi.h"

#define EXPANDER 0x27u
#define IODIR 0x00u
#define TICK_MS 30u /* the stock firmware's: about 29 ms (E84) */
/* The owner (2026-12-01): a dB scale of the digital level (dBFS, before the volume). One LED from -40 dBFS, then -30,
 * -20, -12 and -6 (Q15 magnitudes; the synth's single notes peak about -19 dBFS, heavy playing about -8, E59-E68). */
static const uint32_t steps[5] = { 328u, 1036u, 3277u, 8231u, 16423u };

/* n LEDs lit, 0..5: IODIR bits 0..n-1 cleared, bits 7-5 as TE-BOOT leaves them (0xC0 | GP5 an output). */
static const uint8_t iodir[6] = { 0xDF, 0xDE, 0xDC, 0xD8, 0xD0, 0xC0 };
static int shown = -1, failed; /* -1: unknown (a RAM run may inherit lit LEDs), so the first tick writes */
static uint32_t next_ms;

static void show(int n)
{
    if (n == shown || failed) {
        return; /* only on change, as the stock firmware */
    }
    if (jim_op1_twi_write(EXPANDER, IODIR, iodir[n]) != JIM_TWI_OK) {
        failed = 1; /* stop trying rather than hammer the bus */
        jim_hal_log(JIM_LOG_WARN, "leds", "write failed: the strip is off until restart");
        return;
    }
    if (shown < 0) {
        jim_hal_log(JIM_LOG_INFO, "leds", "the strip is a VU meter");
    }
    shown = n;
}

/* Meter ballistics (E85b: the owner saw a held note flicker, the peak crossing a threshold back and forth): up at
 * once; down only after HOLD_MS without reaching the LED again, then one LED every FALL_MS; and an LED only goes out
 * once the level is 2 dB under its threshold (x 0.79). */
#define HOLD_MS 300u
#define FALL_MS 100u
static uint32_t held_until, next_fall;

void jim_leds_vu(uint32_t now_ms, uint32_t heard)
{
    /* E104 (the owner: the LEDs dip out): the main loop calls this every pass, and each call takes the audio's peak
     * since the last pass and resets it. Only every TICK_MS's call was looked at, so the meter saw the last pass's
     * fraction of a millisecond, and a peak anywhere else in the 30 ms was lost. The loudest since the last tick: */
    static uint32_t loudest;
    loudest = heard > loudest ? heard : loudest;
    if ((int32_t)(now_ms - next_ms) < 0) {
        return;
    }
    next_ms = now_ms + TICK_MS;
    const uint32_t peak = loudest;
    loudest = 0;
    int n = 0;
    while (n < 5 && peak >= steps[n]) {
        n++;
    }
    const int lit = shown < 0 ? 0 : shown;
    if (n >= lit) {
        if (n > lit || shown < 0) {
            show(n);
        }
        held_until = now_ms + HOLD_MS; /* reached again: hold */
        return;
    }
    if (peak >= steps[lit - 1] * 79u / 100u) {
        held_until = now_ms + HOLD_MS; /* within 2 dB of the top LED's threshold: still lit */
        return;
    }
    if ((int32_t)(now_ms - held_until) >= 0 && (int32_t)(now_ms - next_fall) >= 0) {
        next_fall = now_ms + FALL_MS;
        show(lit - 1);
    }
}

void jim_leds_show(int lit)
{
    show(lit < 0 ? 0 : lit > 5 ? 5 : lit);
}

void jim_leds_off(void)
{
    show(0);
}
