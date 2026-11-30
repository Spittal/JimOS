/*
 * The first JimOS shell (developer-experience.md, step 1): the four mode
 * keys choose a mode, the four encoders each move a value per mode, and
 * holding help shows what the controls do. No modules or sound yet; it is
 * the frame the module platform (M4) fills in. Drawn only with the UI kit.
 */
#include "jim/hal.h"
#include "jim/os.h"
#include "jim/ui.h"
#include "safe_finder.h"

enum { MODE_SYNTH, MODE_DRUM, MODE_MULTITRACK, MODE_MASTER, MODE_COUNT };

static const char *const mode_names[MODE_COUNT] = { "synth", "drum", "multitrack", "master" };

#define VALUE_MAX 100

static struct {
    int width, height;
    int mode;
    int values[MODE_COUNT][JIM_ENCODER_COUNT];
    int help;   /* the help key is held */
    int shift;  /* the shift key is held */
    int finder; /* the safe-area finder is open (shift + help, E42) */
    char status[JIM_UI_VALUE_MAX];
    int dirty;
    uint32_t frames;
} os;

void jim_os_draw(const jim_canvas *c)
{
    jim_ui_begin();
    if (os.finder) {
        jim_safe_finder_draw(c);
        return;
    }
    jim_fill(c, 0, 0, os.width, os.height, JIM_BLACK);
    jim_ui_header(c, "jimos", mode_names[os.mode]);
    const jim_rect a = jim_ui_safe();
    const int cell = (a.x1 - a.x0) / JIM_ENCODER_COUNT, top = a.y0 + JIM_UI_HEADER_H + 10;
    const int height = a.y1 - JIM_UI_STATUS_H - 4 - top;
    for (int e = 0; e < JIM_ENCODER_COUNT; e++) {
        jim_ui_encoder_bar(c, (jim_encoder)e, a.x0 + e * cell, top, cell, height, os.values[os.mode][e], VALUE_MAX);
    }
    jim_ui_status(c, os.status);
    if (os.help) {
        static const char *const lines[] = {
            "synth drum tape mixer: mode",
            "encoders: values of this mode",
            "hold help: this page",
        };
        jim_ui_help(c, "help", lines, 3);
    }
}

static void present(void)
{
    jim_hal_present();
    os.frames++;
    os.dirty = 0;
}

void jim_os_start(int width, int height, jim_rect safe, uint32_t now_ms)
{
    (void)now_ms;
    os.width = width;
    os.height = height;
    jim_ui_set_safe(safe);
    os.mode = MODE_SYNTH;
    for (int m = 0; m < MODE_COUNT; m++) {
        for (int e = 0; e < JIM_ENCODER_COUNT; e++) {
            os.values[m][e] = VALUE_MAX / 2;
        }
    }
    os.help = 0;
    os.shift = 0;
    os.finder = 0;
    os.frames = 0;
    jim_str_copy(os.status, JIM_UI_VALUE_MAX, "ready");
    jim_hal_log(JIM_LOG_INFO, "os", "JimOS " JIM_OS_VERSION " started");
    present();
}

void jim_os_input(const jim_input *event, uint32_t now_ms)
{
    (void)now_ms;
    if (os.finder && event->kind == JIM_INPUT_TURN) {
        os.dirty |= jim_safe_finder_turn(event);
        return;
    }
    if (event->kind == JIM_INPUT_TURN) {
        if (event->id >= JIM_ENCODER_COUNT) {
            return;
        }
        int *value = &os.values[os.mode][event->id];
        *value += event->delta;
        *value = *value < 0 ? 0 : *value > VALUE_MAX ? VALUE_MAX : *value;
        char number[12];
        jim_decimal(number, *value);
        jim_str_copy(os.status, JIM_UI_VALUE_MAX, jim_encoder_name((jim_encoder)event->id));
        jim_str_append(os.status, JIM_UI_VALUE_MAX, " ");
        jim_str_append(os.status, JIM_UI_VALUE_MAX, number);
        os.dirty = 1;
        return;
    }
    const jim_key key = (jim_key)event->id;
    const char *name = jim_key_name(key);
    if (!name[0]) {
        return;
    }
    const int down = event->kind == JIM_INPUT_KEY_DOWN;
    jim_str_copy(os.status, JIM_UI_VALUE_MAX, name);
    jim_str_append(os.status, JIM_UI_VALUE_MAX, down ? " down" : " up");
    jim_hal_log(JIM_LOG_DEBUG, "input", os.status);
    if (key == JIM_KEY_SHIFT) {
        os.shift = down;
    } else if (key == JIM_KEY_HELP && down && (os.shift || os.finder)) {
        /* shift + help: the safe-area finder (E42); help (with or without shift) closes it, applying its rect */
        if (os.finder) {
            jim_ui_set_safe(jim_safe_finder_rect());
            jim_hal_log(JIM_LOG_INFO, "safe", "finder closed; its rect is the safe area until restart");
        } else {
            jim_safe_finder_open(jim_ui_safe(), os.width, os.height);
        }
        os.finder = !os.finder;
        os.help = 0;
    } else if (os.finder) {
        /* other keys do nothing while the finder is open */
    } else if (key == JIM_KEY_HELP) {
        os.help = down;
    } else if (down && key >= JIM_KEY_SYNTH && key <= JIM_KEY_MIXER) {
        os.mode = key - JIM_KEY_SYNTH;
        char line[JIM_UI_VALUE_MAX];
        jim_str_copy(line, JIM_UI_VALUE_MAX, "mode ");
        jim_str_append(line, JIM_UI_VALUE_MAX, mode_names[os.mode]);
        jim_hal_log(JIM_LOG_INFO, "os", line);
    }
    os.dirty = 1;
}

void jim_os_tick(uint32_t now_ms)
{
    (void)now_ms;
    if (os.dirty) {
        present();
    }
}

uint32_t jim_os_frames(void)
{
    return os.frames;
}
