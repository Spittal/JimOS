/* The scene drawn tile by tile equals the scene drawn whole (jim_os_draw, E41): the device draws 32 x 32 tiles in
 * L1, the simulator the whole screen in one pass; the goldens hold only if both give the same pixels. */
#include "jim/hal.h"
#include "jim/os.h"
#include "support/test.h"

#define W 320
#define H 160

static jim_rgb565 whole[W * H], tiled[W * H], tile[40 * 40];

uint32_t jim_hal_present(void)
{
    return 0;
}

uint32_t jim_hal_refreshes(uint32_t *period_us)
{
    *period_us = 0; /* no refresh to lock to (E179): the core's own frame clock */
    return 0;
}

uint32_t jim_hal_cycles(void)
{
    return 0;
}

uint32_t jim_hal_cycles_hz(void)
{
    return 0;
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
    return -1; /* no battery here */
}

void jim_hal_log(jim_log_level level, const char *module, const char *text)
{
    (void)level;
    (void)module;
    (void)text;
}

static void draw_tiled(int tw, int th)
{
    for (int i = 0; i < W * H; i++) {
        tiled[i] = 0x1234; /* not a colour the scene uses: a pixel no tile draws shows up */
    }
    for (int y0 = 0; y0 < H; y0 += th) {
        for (int x0 = 0; x0 < W; x0 += tw) {
            const int w = W - x0 < tw ? W - x0 : tw, h = H - y0 < th ? H - y0 : th;
            const jim_canvas c = { tile, w, h, tw, x0, y0, 0 };
            jim_os_draw(&c);
            for (int y = 0; y < h; y++) {
                for (int x = 0; x < w; x++) {
                    tiled[(y0 + y) * W + x0 + x] = tile[y * tw + x];
                }
            }
        }
    }
}

static int differing(void)
{
    const jim_canvas c = { whole, W, H, W, 0, 0, 0 };
    jim_os_draw(&c);
    int n = 0;
    for (int i = 0; i < W * H; i++) {
        n += whole[i] != tiled[i];
    }
    return n;
}

static void check_tilings(void)
{
    static const int sizes[][2] = { { 32, 32 }, { 40, 40 }, { 7, 13 }, { 32, 5 } };
    for (unsigned s = 0; s < sizeof sizes / sizeof sizes[0]; s++) {
        draw_tiled(sizes[s][0], sizes[s][1]);
        CHECK_EQ_I(differing(), 0);
    }
}

static void test_tiles_equal_whole(void)
{
    const jim_rect safe = { 0, 0, 317, 147 };
    jim_os_start(W, H, safe, 0);
    check_tilings();
    const jim_input turn = { JIM_INPUT_TURN, JIM_ENCODER_1, 17 }, drum = { JIM_INPUT_KEY_DOWN, JIM_KEY_DRUM, 0 },
                    help = { JIM_INPUT_KEY_DOWN, JIM_KEY_HELP, 0 };
    jim_os_input(&turn, 10);
    jim_os_input(&drum, 20);
    check_tilings();
    jim_os_input(&help, 30); /* the help overlay, over everything */
    check_tilings();
}

int main(void)
{
    RUN(test_tiles_equal_whole);
    return test_summary();
}

/* M7: no input gain here */
int jim_hal_input_gain(int32_t half_db)
{
    return half_db;
}
